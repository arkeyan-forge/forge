// The 3DS GPU's fragment pipeline (PICA200): the lights, the six texture combiners, the fog and the alpha test, read
// from its registers. Shared by pica.hlsl and pica.metal, which define PICA_STATE (what a function takes besides its
// arguments), PICA_PASS (the same at a call) and PICA_LUT(i). No name here may be one of Metal's own words.
// The combiners work on whole bytes, as the console's do.

#define PICA_FOG 16u
#define PICA_FOG_FLIP 32u
#define PICA_LIT 64u
#define PICA_PROJECT 128u
#define PICA_UNIT2_SHARES 256u
#define PICA_FOG_TABLE 6144u

int4 PicaColour(uint value)
{
    return int4(int(value & 255u), int((value >> 8) & 255u), int((value >> 16) & 255u), int(value >> 24));
}
float3 PicaLightColour(uint value)
{
    return float3(float((value >> 20) & 255u), float((value >> 10) & 255u), float(value & 255u)) / 255.0;
}

// ---- Lights ----------------------------------------------------------------------------------------------------------

// A light table's value: ctr::pica::LightEntry, 12 bits then the signed difference to the next entry in 13.
float PicaTable(uint table, float input, bool absolute PICA_STATE)
{
    float at = absolute ? min(input * 256.0, 255.999) : clamp(input * 128.0, -128.0, 127.999);
    float base = floor(at);
    uint entry = PICA_LUT(table * 256u + (uint(int(base)) & 255u));
    int step = int(entry << 7) >> 19;
    return (float(entry & 4095u) + float(step) * (at - base)) / 4095.0;
}

struct PicaAngles
{
    float nh, vh, nv, ln, spot, phi;
};

float PicaFactor(uint table, uint shift, PicaAngles angles, bool twoSided PICA_STATE)
{
    uint select = (state.lutInput.y >> shift) & 7u;
    float input = select == 0u   ? angles.nh
                  : select == 1u ? angles.vh
                  : select == 2u ? angles.nv
                  : select == 3u ? angles.ln
                  : select == 4u ? angles.spot
                                 : angles.phi;
    bool absolute = ((state.lutInput.x >> (shift + 1u)) & 1u) == 0u;
    if (absolute)
        input = twoSided ? abs(input) : max(input, 0.0);
    uint scale = (state.lutInput.z >> shift) & 7u;
    float by = scale < 4u ? float(1u << scale) : scale == 6u ? 0.25 : 0.5;
    return PicaTable(table, input, absolute PICA_PASS) * by;
}

float3 PicaRotate(float4 q, float3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }

struct PicaLit
{
    float4 primary, secondary;
};

PicaLit PicaLighting(float4 quaternion, float3 view, float3 bump, float shadow PICA_STATE)
{
    uint config0 = state.lighting.x, config1 = state.lighting.y, layout = (config0 >> 4) & 15u;
    // Which tables each layout has.
    bool hasD0 = layout != 1u && (config1 & (1u << 16)) == 0u;
    bool hasD1 = layout != 0u && layout != 1u && layout != 5u && (config1 & (1u << 17)) == 0u;
    bool hasFresnel = layout != 0u && layout != 2u && layout != 4u && (config1 & (1u << 19)) == 0u;
    bool hasRed = layout != 3u && (config1 & (1u << 22)) == 0u;
    bool hasGreen = (layout == 4u || layout == 5u || layout >= 7u) && (config1 & (1u << 21)) == 0u;
    bool hasBlue = (layout == 4u || layout == 5u || layout >= 7u) && (config1 & (1u << 20)) == 0u;
    bool hasSpot = layout != 2u && layout != 3u;

    float4 turn = normalize(quaternion);
    uint bumpMode = (config0 >> 28) & 3u;
    float3 normal = float3(0.0, 0.0, 1.0), tangent = float3(1.0, 0.0, 0.0);
    if (bumpMode == 1u)
    {
        normal = bump;
        if ((config0 & (1u << 30)) == 0u)
            normal.z = sqrt(max(1.0 - dot(bump.xy, bump.xy), 0.0));
    }
    else if (bumpMode == 2u)
        tangent = bump;
    normal = PicaRotate(turn, normal);
    tangent = PicaRotate(turn, tangent);
    float3 eye = normalize(view);

    float3 diffuse = PicaLightColour(state.lighting.z), specular = float3(0.0, 0.0, 0.0);
    float fresnel = 1.0;
    uint count = state.mode.w;
    for (uint i = 0u; i < count; ++i)
    {
        PicaLight light = state.lights[i];
        uint config = light.config.x, index = light.config.y;
        bool twoSided = (config & 2u) != 0u;
        float3 towards = light.position.w > 0.5 ? light.position.xyz : light.position.xyz + view;
        float reach = length(towards);
        towards = towards / max(reach, 1e-6);
        float3 bisector = eye + towards;
        float3 halfway = bisector / max(length(bisector), 1e-6);

        PicaAngles angles;
        angles.nh = dot(normal, halfway);
        angles.vh = dot(eye, halfway);
        angles.nv = dot(normal, eye);
        angles.ln = dot(towards, normal);
        angles.spot = dot(towards, light.spot.xyz);
        angles.phi = dot(halfway - normal * dot(normal, halfway), tangent);

        float facing = twoSided ? abs(angles.ln) : max(angles.ln, 0.0);
        float strength = 1.0;
        if (hasSpot && (config1 & (256u << index)) == 0u)
            strength *= PicaFactor(8u + index, 8u, angles, twoSided PICA_PASS);
        if ((config1 & (0x1000000u << index)) == 0u)
            strength *= PicaTable(
                16u + index, clamp(reach * light.attenuation.y + light.attenuation.x, 0.0, 1.0), true PICA_PASS);
        bool shadowed = (config0 & 1u) != 0u && (config1 & (1u << index)) == 0u;

        float geometric = 1.0;
        if ((config & 12u) != 0u)
            geometric = min(facing / max(dot(bisector, bisector), 1e-6), 1.0);
        float3 first = PicaLightColour(light.colours.x);
        if (hasD0)
            first *= PicaFactor(0u, 0u, angles, twoSided PICA_PASS);
        if ((config & 4u) != 0u)
            first *= geometric;
        float3 reflection = float3(1.0, 1.0, 1.0);
        if (hasRed)
            reflection.r = PicaFactor(6u, 24u, angles, twoSided PICA_PASS);
        reflection.g = hasGreen ? PicaFactor(5u, 20u, angles, twoSided PICA_PASS) : reflection.r;
        reflection.b = hasBlue ? PicaFactor(4u, 16u, angles, twoSided PICA_PASS) : reflection.r;
        float3 second = PicaLightColour(light.colours.y) * reflection;
        if (hasD1)
            second *= PicaFactor(1u, 4u, angles, twoSided PICA_PASS);
        if ((config & 8u) != 0u)
            second *= geometric;
        if (hasFresnel && i + 1u == count)
            fresnel = PicaFactor(3u, 12u, angles, twoSided PICA_PASS);

        float highlight = (config0 & (1u << 27)) != 0u && angles.ln <= 0.0 ? 0.0 : 1.0;
        float3 lit = PicaLightColour(light.colours.z) * facing + PicaLightColour(light.colours.w);
        diffuse += lit * strength * (shadowed && (config0 & (1u << 16)) != 0u ? shadow : 1.0);
        specular += (first + second) * strength * highlight * (shadowed && (config0 & (1u << 17)) != 0u ? shadow : 1.0);
    }
    PicaLit result;
    result.primary = float4(clamp(diffuse, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0)), 1.0);
    result.secondary = float4(clamp(specular, float3(0.0, 0.0, 0.0), float3(1.0, 1.0, 1.0)), 1.0);
    if (hasFresnel && (config0 & 4u) != 0u)
        result.primary.a = clamp(fresnel, 0.0, 1.0);
    if (hasFresnel && (config0 & 8u) != 0u)
        result.secondary.a = clamp(fresnel, 0.0, 1.0);
    return result;
}

// ---- Combiners -------------------------------------------------------------------------------------------------------

struct PicaSources
{
    int4 interpolated, primary, secondary, texture0, texture1, texture2, texture3;
};

int4 PicaSource(uint id, PicaSources from, int4 buffer, int4 fixedColour, int4 previous)
{
    switch (id)
    {
    case 0u: return from.interpolated;
    case 1u: return from.primary;
    case 2u: return from.secondary;
    case 3u: return from.texture0;
    case 4u: return from.texture1;
    case 5u: return from.texture2;
    case 6u: return from.texture3;
    case 13u: return buffer;
    case 14u: return fixedColour;
    case 15u: return previous;
    default: return int4(0, 0, 0, 0);
    }
}

int3 PicaOperand(uint operand, int4 c)
{
    int3 value = c.rgb;
    uint channel = operand >> 1;
    if (channel == 1u)
        value = int3(c.a, c.a, c.a);
    else if (channel == 2u)
        value = int3(c.r, c.r, c.r);
    else if (channel == 4u)
        value = int3(c.g, c.g, c.g);
    else if (channel == 6u)
        value = int3(c.b, c.b, c.b);
    return (operand & 1u) != 0u ? int3(255, 255, 255) - value : value;
}

int PicaAlphaOperand(uint operand, int4 c)
{
    uint channel = operand >> 1;
    int value = channel == 0u ? c.a : channel == 1u ? c.r : channel == 2u ? c.g : c.b;
    return (operand & 1u) != 0u ? 255 - value : value;
}

int PicaDot(int3 a, int3 b)
{
    int3 x = a * 2 - int3(255, 255, 255), y = b * 2 - int3(255, 255, 255);
    return (x.r * y.r + x.g * y.g + x.b * y.b) / 255;
}

int3 PicaCombine(uint function, int3 a, int3 b, int3 c)
{
    switch (function)
    {
    case 0u: return a;
    case 1u: return a * b / 255;
    case 2u: return a + b;
    case 3u: return a + b - int3(128, 128, 128);
    case 4u: return (a * c + b * (int3(255, 255, 255) - c)) / 255;
    case 5u: return a - b;
    case 8u: return a * b / 255 + c;
    case 9u: return min(a + b, int3(255, 255, 255)) * c / 255;
    default: return int3(0, 0, 0);
    }
}

int4 PicaCombiners(PicaSources from PICA_STATE)
{
    int4 previous = int4(0, 0, 0, 0), buffer = PicaColour(state.constants[1].z);
    uint count = state.mode.x & 15u;
    for (uint s = 0u; s < count; ++s)
    {
        uint4 stage = state.stages[s];
        int4 fixedColour = PicaColour(state.constants[s >> 2][s & 3u]), before = previous;
        int3 a = PicaOperand(stage.y & 15u, PicaSource(stage.x & 15u, from, buffer, fixedColour, previous));
        int3 b =
            PicaOperand((stage.y >> 4) & 15u, PicaSource((stage.x >> 4) & 15u, from, buffer, fixedColour, previous));
        int3 c =
            PicaOperand((stage.y >> 8) & 15u, PicaSource((stage.x >> 8) & 15u, from, buffer, fixedColour, previous));
        int d = PicaAlphaOperand(
            (stage.y >> 12) & 7u, PicaSource((stage.x >> 16) & 15u, from, buffer, fixedColour, previous));
        int e = PicaAlphaOperand(
            (stage.y >> 16) & 7u, PicaSource((stage.x >> 20) & 15u, from, buffer, fixedColour, previous));
        int f = PicaAlphaOperand(
            (stage.y >> 20) & 7u, PicaSource((stage.x >> 24) & 15u, from, buffer, fixedColour, previous));
        uint function = stage.z & 15u, alphaFunction = (stage.z >> 16) & 15u;
        int3 colour;
        int alpha;
        if (function == 6u || function == 7u)
        {
            int value = PicaDot(a, b);
            colour = int3(value, value, value);
        }
        else
            colour = PicaCombine(function, a, b, c);
        colour = clamp(colour * int(1u << min(stage.w & 3u, 2u)), int3(0, 0, 0), int3(255, 255, 255));
        if (function == 7u)
            alpha = colour.r;
        else
        {
            alpha = alphaFunction == 6u || alphaFunction == 7u
                        ? PicaDot(a, b)
                        : PicaCombine(alphaFunction, int3(d, d, d), int3(e, e, e), int3(f, f, f)).r;
            alpha = clamp(alpha * int(1u << min((stage.w >> 16) & 3u, 2u)), 0, 255);
        }
        // What the next stage reads as the buffer: this one's, or the output of the stage before.
        if ((state.mode.z & (1u << (7u + s))) != 0u && s >= 1u && s <= 4u)
            buffer.rgb = before.rgb;
        if ((state.mode.z & (1u << (11u + s))) != 0u && s >= 1u && s <= 4u)
            buffer.a = before.a;
        previous = int4(colour, alpha);
    }
    return previous;
}

bool PicaAlphaFails(int alpha PICA_STATE)
{
    uint test = state.mode.y;
    if ((test & 1u) == 0u)
        return false;
    int reference = int((test >> 8) & 255u);
    switch ((test >> 4) & 7u)
    {
    case 0u: return true;
    case 1u: return false;
    case 2u: return alpha != reference;
    case 3u: return alpha == reference;
    case 4u: return alpha >= reference;
    case 5u: return alpha > reference;
    case 6u: return alpha <= reference;
    default: return alpha < reference;
    }
}

int4 PicaFog(int4 colour, float depth PICA_STATE)
{
    float at = clamp((state.mode.x & PICA_FOG_FLIP) != 0u ? 1.0 - depth : depth, 0.0, 1.0) * 128.0;
    float base = min(floor(at), 127.0);
    uint entry = PICA_LUT(PICA_FOG_TABLE + uint(base));
    int step = int(entry << 19) >> 19;
    float amount = clamp((float((entry >> 13) & 2047u) + float(step) * (at - base)) / 2047.0, 0.0, 1.0);
    float3 mixed = float3(PicaColour(state.fog.x).rgb) * (1.0 - amount) + float3(colour.rgb) * amount;
    return int4(int3(mixed), colour.a);
}
