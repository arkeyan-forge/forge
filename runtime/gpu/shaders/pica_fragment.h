// The 3DS GPU's fragment pipeline (PICA200): the lights, the six texture combiners, the fog and the alpha test, read
// from its registers. Shared by pica.hlsl and pica.metal, which define PICA_STATE (what a function takes besides its
// arguments), PICA_PASS (the same at a call) and PICA_LUT(i). No name here may be one of Metal's own words.
// The combiners work on whole bytes, as the console's do, held by floats: a host's GPU is slow at whole numbers.

#define PICA_FOG 16u
#define PICA_FOG_FLIP 32u
#define PICA_LIT 64u
#define PICA_PROJECT 128u
#define PICA_UNIT2_SHARES 256u
#define PICA_TEXTURES 16u // the shift of the units in use, a bit each
#define PICA_FOG_TABLE 6144u

float4 PicaColour(uint value)
{
    return float4(float(value & 255u), float((value >> 8) & 255u), float((value >> 16) & 255u), float(value >> 24));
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
    float4 interpolated, primary, secondary, texture0, texture1, texture2;
};

float4 PicaSource(uint id, PicaSources from, float4 buffer, float4 fixedColour, float4 previous)
{
    if (id >= 13u)
        return id == 15u ? previous : id == 14u ? fixedColour : buffer;
    if (id >= 3u)
        return id == 3u   ? from.texture0
               : id == 4u ? from.texture1
               : id == 5u ? from.texture2
                          : float4(0.0, 0.0, 0.0, 0.0);
    return id == 0u ? from.interpolated : id == 1u ? from.primary : from.secondary;
}

float3 PicaOperand(uint operand, float4 c)
{
    if (operand == 0u)
        return c.rgb;
    uint channel = operand >> 1;
    float3 value = c.rgb;
    if (channel != 0u)
    {
        float one = channel == 1u ? c.a : channel == 2u ? c.r : channel == 4u ? c.g : c.b;
        value = float3(one, one, one);
    }
    return (operand & 1u) != 0u ? 255.0 - value : value;
}

float PicaAlphaOperand(uint operand, float4 c)
{
    uint channel = operand >> 1;
    float value = channel == 0u ? c.a : channel == 1u ? c.r : channel == 2u ? c.g : c.b;
    return (operand & 1u) != 0u ? 255.0 - value : value;
}

// A whole number divided by 255 and rounded down, as whole numbers are: the half keeps the float off the edge.
float3 PicaShare(float3 value) { return floor((value + 0.5) / 255.0); }

float3 PicaCombine(uint function, float3 a, float3 b, float3 c)
{
    if (function == 0u)
        return a;
    if (function == 1u)
        return PicaShare(a * b);
    if (function == 2u)
        return a + b;
    if (function == 3u)
        return a + b - 128.0;
    if (function == 4u)
        return PicaShare(a * c + b * (255.0 - c));
    if (function == 5u)
        return a - b;
    if (function == 6u || function == 7u)
    {
        float value = dot(a * 2.0 - 255.0, b * 2.0 - 255.0);
        return PicaShare(float3(value, value, value));
    }
    if (function == 8u)
        return PicaShare(a * b) + c;
    if (function == 9u)
        return PicaShare(min(a + b, 255.0) * c);
    return float3(0.0, 0.0, 0.0);
}

float PicaScale(uint scale) { return float(1u << min(scale & 3u, 2u)); }

float4 PicaCombiners(PicaSources from PICA_STATE)
{
    float4 previous = float4(0.0, 0.0, 0.0, 0.0), buffer = PicaColour(state.constants[1].z);
    uint count = state.mode.x & 15u;
    for (uint s = 0u; s < count; ++s)
    {
        uint4 stage = state.stages[s];
        float4 fixedColour = PicaColour(state.constants[s >> 2][s & 3u]), before = previous;
        uint function = stage.z & 15u, alphaFunction = (stage.z >> 16) & 15u;
        bool dots = alphaFunction == 6u || alphaFunction == 7u;
        // The sources, once when the alpha has the colour's; the second and third only where the function reads them.
        bool same = ((stage.x >> 16) & 4095u) == (stage.x & 4095u);
        float4 source = PicaSource(stage.x & 15u, from, buffer, fixedColour, previous);
        float3 a = PicaOperand(stage.y & 15u, source), b = a, c = a;
        if (!same)
            source = PicaSource((stage.x >> 16) & 15u, from, buffer, fixedColour, previous);
        float3 alphas = float3(PicaAlphaOperand((stage.y >> 12) & 7u, source), 0.0, 0.0);
        if (function != 0u || alphaFunction != 0u)
        {
            source = PicaSource((stage.x >> 4) & 15u, from, buffer, fixedColour, previous);
            b = PicaOperand((stage.y >> 4) & 15u, source);
            if (!same)
                source = PicaSource((stage.x >> 20) & 15u, from, buffer, fixedColour, previous);
            alphas.y = PicaAlphaOperand((stage.y >> 16) & 7u, source);
        }
        if (function == 4u || function >= 8u || alphaFunction == 4u || alphaFunction >= 8u)
        {
            source = PicaSource((stage.x >> 8) & 15u, from, buffer, fixedColour, previous);
            c = PicaOperand((stage.y >> 8) & 15u, source);
            if (!same)
                source = PicaSource((stage.x >> 24) & 15u, from, buffer, fixedColour, previous);
            alphas.z = PicaAlphaOperand((stage.y >> 20) & 7u, source);
        }
        float3 colour = clamp(PicaCombine(function, a, b, c) * PicaScale(stage.w), 0.0, 255.0);
        float alpha = colour.r;
        if (function != 7u)
        {
            alpha =
                dots ? PicaCombine(6u, a, b, c).r : PicaCombine(alphaFunction, alphas.xxx, alphas.yyy, alphas.zzz).r;
            alpha = clamp(alpha * PicaScale(stage.w >> 16), 0.0, 255.0);
        }
        // What the next stage reads as the buffer: this one's, or the output of the stage before.
        if (s >= 1u && s <= 4u)
        {
            if ((state.mode.z & (1u << (7u + s))) != 0u)
                buffer.rgb = before.rgb;
            if ((state.mode.z & (1u << (11u + s))) != 0u)
                buffer.a = before.a;
        }
        previous = float4(colour, alpha);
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

float4 PicaFog(float4 colour, float depth PICA_STATE)
{
    float at = clamp((state.mode.x & PICA_FOG_FLIP) != 0u ? 1.0 - depth : depth, 0.0, 1.0) * 128.0;
    float base = min(floor(at), 127.0);
    uint entry = PICA_LUT(PICA_FOG_TABLE + uint(base));
    int step = int(entry << 19) >> 19;
    float amount = clamp((float((entry >> 13) & 2047u) + float(step) * (at - base)) / 2047.0, 0.0, 1.0);
    return float4(floor(PicaColour(state.fog.x).rgb * (1.0 - amount) + colour.rgb * amount), colour.a);
}

// ---- The plain draws ---------------------------------------------------------------------------------------------------

// A stage on two textures at most, without lights, then up to three products: most of the pixels of a menu, a sky, an
// effect or a scenery, at a fraction of the others' cost. ctr::pica::Plain finds them and says in stages[5] what each
// operand takes, 4 bits each: x the first stage's, the colour's three then the alpha's; y how many textures and their
// units; z what the products multiply by, the colour's then the alpha's; w how many products.
struct PicaPlainSources
{
    float4 interpolated, image, second;
};
float4 PicaPlainSource(uint colour, uint alpha, PicaPlainSources from, float4 fixedColour)
{
    float4 value = colour == 0u   ? from.interpolated
                   : colour == 1u ? from.image
                   : colour == 2u ? fixedColour
                   : colour == 3u ? float4(0.0, 0.0, 0.0, 0.0)
                   : colour == 4u ? float4(255.0, 255.0, 255.0, 255.0)
                                  : from.second;
    value.a = alpha == 0u   ? from.interpolated.a
              : alpha == 1u ? from.image.a
              : alpha == 2u ? fixedColour.a
              : alpha == 3u ? 0.0
              : alpha == 4u ? 255.0
                            : from.second.a;
    return value;
}
float4 PicaPlainScale(float4 colour, uint scales)
{
    float scale = PicaScale(scales);
    return clamp(colour * float4(scale, scale, scale, PicaScale(scales >> 16)), 0.0, 255.0);
}
float4 PicaPlainColour(PicaPlainSources from PICA_STATE)
{
    float4 fixedColour = PicaColour(state.constants[0].x);
    uint operands = state.stages[5].x, functions = state.stages[0].z;
    float4 a = PicaPlainSource(operands & 15u, (operands >> 12) & 15u, from, fixedColour), b = a, c = a;
    uint function = functions & 15u, alphaFunction = (functions >> 16) & 15u;
    if ((functions & 0xf000fu) != 0u)
        b = PicaPlainSource((operands >> 4) & 15u, (operands >> 16) & 15u, from, fixedColour);
    if ((functions & 0xc000cu) != 0u)
        c = PicaPlainSource((operands >> 8) & 15u, (operands >> 20) & 15u, from, fixedColour);
    float4 colour = float4(PicaCombine(function, a.rgb, b.rgb, c.rgb), 0.0);
    colour.a = PicaCombine(alphaFunction, a.aaa, b.aaa, c.aaa).r;
    colour = PicaPlainScale(colour, state.stages[0].w);
    uint count = state.stages[5].w;
    for (uint i = 0u; i < count; ++i)
    {
        uint by = state.stages[5].z >> (i * 8u);
        float4 factor =
            PicaPlainSource(by & 15u, (by >> 4) & 15u, from, PicaColour(state.constants[(i + 1u) >> 2][(i + 1u) & 3u]));
        colour = PicaPlainScale(floor((colour * factor + 0.5) / 255.0), state.stages[i + 1u].w);
    }
    return colour;
}
