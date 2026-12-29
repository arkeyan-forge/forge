// The 3DS's GPU for the D3D12 (DXIL) and Vulkan (SPIR-V) backends (gpu/pica.cpp; keep in sync with pica.metal).
#if defined(PICA_SPIRV)
#define PICA_BINDING(index, set) [[vk::binding(index, set)]]
#define PICA_PUSH [[vk::push_constant]]
#else
#define PICA_BINDING(index, set)
#define PICA_PUSH
#endif
#define PICA_STATE
#define PICA_PASS
#define PICA_LUT(i) g_tables[g_draw.tables + (i)]

#include "pica_state.h"

struct PicaPush
{
    uint state;  // the draw's, in g_states
    uint tables; // the first entry of its tables, in g_tables
};
PICA_BINDING(0, 0) Texture2D<float4> g_textures[] : register(t0, space0);
PICA_BINDING(0, 1) SamplerState g_samplers[] : register(s0, space1);
PICA_BINDING(0, 2) StructuredBuffer<PicaConstants> g_states : register(t0, space2);
PICA_BINDING(1, 2) StructuredBuffer<uint> g_tables : register(t1, space2);
PICA_PUSH ConstantBuffer<PicaPush> g_draw : register(b0, space1);

#define state g_states[g_draw.state]
#include "pica_fragment.h"

struct PicaVertex
{
    float4 position : ATTRIBUTE0;
    float4 colour : ATTRIBUTE1;
    float4 quaternion : ATTRIBUTE2;
    float3 view : ATTRIBUTE3;
    float3 uv0 : ATTRIBUTE4;
    float4 uv12 : ATTRIBUTE5;
};
struct PicaVarying
{
    float4 position : SV_Position;
    float4 colour : COLOR0;
    float4 quaternion : TEXCOORD0;
    float3 view : TEXCOORD1;
    float3 uv0 : TEXCOORD2;
    float4 uv12 : TEXCOORD3;
    float depth : TEXCOORD4; // the w-buffer's, linear with the distance
};

PicaVarying PicaVS(PicaVertex v)
{
    PicaVarying o;
    float4 p = v.position;
    float depth = p.z * state.position.x + p.w * state.position.y;
    // The console clips by the program's depth, then clamps the one it maps it to.
    if (p.z <= 0.0 && p.z >= -p.w)
        depth = clamp(depth, 0.0, p.w);
    o.position = float4(p.x, p.y * state.position.z, depth, p.w);
    o.colour = v.colour;
    o.quaternion = v.quaternion;
    o.view = v.view;
    o.uv0 = v.uv0;
    o.uv12 = v.uv12;
    o.depth = o.position.z;
    return o;
}

float4 PicaBytes(float4 colour) { return round(saturate(colour) * 255.0); }
// Rows in memory go down where a texture's t goes up.
float2 PicaPlace(float2 uv, uint unit)
{
    return float2(uv.x, 1.0 - uv.y) * state.textureScale[unit].xy + state.textureScale[unit].zw;
}

float4 PicaTexel(float2 uv, uint unit)
{
    uint slots = state.textures[unit];
    return g_textures[slots & 0xffffu].Sample(g_samplers[slots >> 16], uv);
}

float2 PicaCoordinates(PicaVarying input, uint unit, uint mode)
{
    if (unit == 1u || (unit == 2u && (mode & PICA_UNIT2_SHARES) != 0u))
        return input.uv12.xy;
    if (unit == 2u)
        return input.uv12.zw;
    return (mode & PICA_PROJECT) != 0u ? input.uv0.xy / input.uv0.z : input.uv0.xy;
}

float4 PicaImage(PicaVarying input, uint unit)
{
    return PicaBytes(PicaTexel(PicaPlace(PicaCoordinates(input, unit, state.mode.x), unit), unit));
}

float4 PicaShade(PicaVarying input, float depth, bool lights, bool cut)
{
    float4 none = float4(0.0, 0.0, 0.0, 0.0);
    uint units = state.mode.x >> PICA_TEXTURES;
    PicaSources from;
    from.interpolated = PicaBytes(input.colour);
    from.texture0 = from.texture1 = from.texture2 = from.primary = from.secondary = none;
    if ((units & 1u) != 0u)
        from.texture0 = PicaImage(input, 0u);
    if ((units & 2u) != 0u)
        from.texture1 = PicaImage(input, 1u);
    if ((units & 4u) != 0u)
        from.texture2 = PicaImage(input, 2u);
    if (lights && (state.mode.x & PICA_LIT) != 0u)
    {
        uint unit = (state.lighting.x >> 22) & 3u, shadowUnit = (state.lighting.x >> 24) & 3u;
        float4 bump = unit == 0u ? from.texture0 : unit == 1u ? from.texture1 : from.texture2;
        float4 shadow = shadowUnit == 0u ? from.texture0 : shadowUnit == 1u ? from.texture1 : from.texture2;
        PicaLit lit = PicaLighting(input.quaternion, input.view, bump.rgb / 127.5 - 1.0, shadow.a / 255.0);
        from.primary = PicaBytes(lit.primary);
        from.secondary = PicaBytes(lit.secondary);
    }
    float4 colour = PicaCombiners(from);
    if (cut && PicaAlphaFails(int(colour.a)))
        discard;
    if ((state.mode.x & PICA_FOG) != 0u)
        colour = PicaFog(colour, depth);
    return colour / 255.0;
}

float4 PicaPlain(PicaVarying input, bool cut)
{
    uint images = state.stages[5].y;
    PicaPlainSources from;
    from.interpolated = PicaBytes(input.colour);
    from.image = from.second = float4(0.0, 0.0, 0.0, 0.0);
    if ((images & 3u) != 0u)
        from.image = PicaImage(input, (images >> 4) & 15u);
    if ((images & 2u) != 0u)
        from.second = PicaImage(input, (images >> 8) & 15u);
    float4 colour = PicaPlainColour(from);
    if (cut && PicaAlphaFails(int(colour.a)))
        discard;
    if ((state.mode.x & PICA_FOG) != 0u)
        colour = PicaFog(colour, input.position.z);
    return colour / 255.0;
}

// Programs apart, as a GPU keeps room for all one may do: without lights, on one simple stage, and each of them without
// the alpha test ("Solid"): a GPU draws what a solid pixel hides if its program may drop it.
float4 PicaPS(PicaVarying input) : SV_Target { return PicaShade(input, input.position.z, true, true); }
float4 PicaSolidPS(PicaVarying input) : SV_Target { return PicaShade(input, input.position.z, true, false); }
float4 PicaUnlitPS(PicaVarying input) : SV_Target { return PicaShade(input, input.position.z, false, true); }
float4 PicaUnlitSolidPS(PicaVarying input) : SV_Target { return PicaShade(input, input.position.z, false, false); }
float4 PicaPlainPS(PicaVarying input) : SV_Target { return PicaPlain(input, true); }
float4 PicaPlainSolidPS(PicaVarying input) : SV_Target { return PicaPlain(input, false); }

struct PicaWOutput
{
    float4 colour : SV_Target;
    float depth : SV_Depth;
};
PicaWOutput PicaWPS(PicaVarying input)
{
    PicaWOutput o;
    o.depth = saturate(input.depth);
    o.colour = PicaShade(input, o.depth, true, true);
    return o;
}

// Copies: one triangle over the viewport; position.xy and constants 0-1 place the source, turned a quarter or not.
struct PicaCopyVarying
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};
PicaCopyVarying PicaCopyVS(uint vertexId : SV_VertexID)
{
    float2 at = float2((vertexId << 1) & 2, vertexId & 2);
    PicaCopyVarying o;
    o.position = float4(at.x * 2.0 - 1.0, 1.0 - at.y * 2.0, 0.0, 1.0);
    // textureScale[0]: uv at the corner and along x; [1]: along y.
    o.uv = state.textureScale[0].xy + at.x * state.textureScale[0].zw + at.y * state.textureScale[1].xy;
    return o;
}
float4 PicaCopyPS(PicaCopyVarying input) : SV_Target
{
    float4 colour = PicaTexel(input.uv, 0);
    return (state.mode.x & 1u) != 0u ? float4(colour.rgb, 1.0) : colour;
}
