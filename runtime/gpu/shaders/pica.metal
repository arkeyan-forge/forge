// The 3DS's GPU for the Metal backend (gpu/pica.cpp; keep in sync with pica.hlsl).
#include <metal_stdlib>
using namespace metal;
#define PICA_STATE , constant PicaConstants& state, constant uint* tables
#define PICA_PASS , state, tables
#define PICA_LUT(i) tables[i]

#include "pica_state.h"
#include "pica_fragment.h"

struct PicaPush
{
    uint state;  // the draw's, in PicaBuffers::states
    uint tables; // the first entry of its tables, in PicaBuffers::tables
};
struct PicaTexture
{
    texture2d<float> image;
};
struct PicaSampler
{
    sampler filter;
};
struct PicaBuffers
{
    constant PicaConstants* states [[id(0)]];
    constant uint* tables [[id(1)]];
};
struct PicaHeaps
{
    constant PicaTexture* textures;
    constant PicaSampler* samplers;
};

struct PicaVertex
{
    float4 position [[attribute(0)]];
    float4 colour [[attribute(1)]];
    float4 quaternion [[attribute(2)]];
    float3 view [[attribute(3)]];
    float3 uv0 [[attribute(4)]];
    float4 uv12 [[attribute(5)]];
};
struct PicaVarying
{
    float4 position [[position]];
    float4 colour;
    float4 quaternion;
    float3 view;
    float3 uv0;
    float4 uv12;
    float depth; // the w-buffer's, linear with the distance
};

vertex PicaVarying PicaVS(PicaVertex v [[stage_in]], constant PicaBuffers& buffers [[buffer(2)]],
    constant PicaPush& draw [[buffer(8)]])
{
    constant PicaConstants& state = buffers.states[draw.state];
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
float2 PicaPlace(float2 uv, float4 scale) { return float2(uv.x, 1.0 - uv.y) * scale.xy + scale.zw; }
float4 PicaTexel(float2 uv, uint slots, PicaHeaps heaps)
{
    return heaps.textures[slots & 0xffffu].image.sample(heaps.samplers[slots >> 16].filter, uv);
}

float2 PicaCoordinates(PicaVarying input, uint unit, uint mode)
{
    if (unit == 1u || (unit == 2u && (mode & PICA_UNIT2_SHARES) != 0u))
        return input.uv12.xy;
    if (unit == 2u)
        return input.uv12.zw;
    return (mode & PICA_PROJECT) != 0u ? input.uv0.xy / input.uv0.z : input.uv0.xy;
}

float4 PicaImage(PicaVarying input, uint unit, PicaHeaps heaps PICA_STATE)
{
    float2 uv = PicaPlace(PicaCoordinates(input, unit, state.mode.x), state.textureScale[unit]);
    return PicaBytes(PicaTexel(uv, state.textures[unit], heaps));
}

float4 PicaShade(PicaVarying input, float depth, bool lights, bool cut, PicaHeaps heaps PICA_STATE)
{
    float4 none = float4(0.0, 0.0, 0.0, 0.0);
    uint units = state.mode.x >> PICA_TEXTURES;
    PicaSources from;
    from.interpolated = PicaBytes(input.colour);
    from.texture0 = (units & 1u) != 0u ? PicaImage(input, 0u, heaps PICA_PASS) : none;
    from.texture1 = (units & 2u) != 0u ? PicaImage(input, 1u, heaps PICA_PASS) : none;
    from.texture2 = (units & 4u) != 0u ? PicaImage(input, 2u, heaps PICA_PASS) : none;
    from.primary = none;
    from.secondary = none;
    if (lights && (state.mode.x & PICA_LIT) != 0u)
    {
        uint unit = (state.lighting.x >> 22) & 3u, shadowUnit = (state.lighting.x >> 24) & 3u;
        float4 bump = unit == 0u ? from.texture0 : unit == 1u ? from.texture1 : from.texture2;
        float4 shadow = shadowUnit == 0u ? from.texture0 : shadowUnit == 1u ? from.texture1 : from.texture2;
        PicaLit lit = PicaLighting(input.quaternion, input.view, bump.rgb / 127.5 - 1.0, shadow.a / 255.0 PICA_PASS);
        from.primary = PicaBytes(lit.primary);
        from.secondary = PicaBytes(lit.secondary);
    }
    float4 colour = PicaCombiners(from PICA_PASS);
    if (cut && PicaAlphaFails(int(colour.a) PICA_PASS))
        discard_fragment();
    if ((state.mode.x & PICA_FOG) != 0u)
        colour = PicaFog(colour, depth PICA_PASS);
    return colour / 255.0;
}

float4 PicaPlain(PicaVarying input, bool cut, PicaHeaps heaps PICA_STATE)
{
    uint images = state.stages[5].y;
    PicaPlainSources from;
    from.interpolated = PicaBytes(input.colour);
    from.image = (images & 3u) != 0u ? PicaImage(input, (images >> 4) & 15u, heaps PICA_PASS) : float4(0.0, 0.0, 0.0, 0.0);
    from.second = (images & 2u) != 0u ? PicaImage(input, (images >> 8) & 15u, heaps PICA_PASS) : float4(0.0, 0.0, 0.0, 0.0);
    float4 colour = PicaPlainColour(from PICA_PASS);
    if (cut && PicaAlphaFails(int(colour.a) PICA_PASS))
        discard_fragment();
    if ((state.mode.x & PICA_FOG) != 0u)
        colour = PicaFog(colour, input.position.z PICA_PASS);
    return colour / 255.0;
}

// Programs apart, as a GPU keeps room for all one may do: without lights, on one simple stage, and each of them without
// the alpha test ("Solid"): a GPU draws what a solid pixel hides if its program may drop it.
#define PICA_PIXELS(name, colour) \
    fragment float4 name(PicaVarying input [[stage_in]], constant PicaTexture* textures [[buffer(0)]], \
        constant PicaSampler* samplers [[buffer(1)]], constant PicaBuffers& buffers [[buffer(2)]], \
        constant PicaPush& draw [[buffer(8)]]) \
    { \
        PicaHeaps heaps = { textures, samplers }; \
        constant PicaConstants& state = buffers.states[draw.state]; \
        constant uint* tables = buffers.tables + draw.tables; \
        return colour; \
    }
PICA_PIXELS(PicaPS, PicaShade(input, input.position.z, true, true, heaps PICA_PASS))
PICA_PIXELS(PicaSolidPS, PicaShade(input, input.position.z, true, false, heaps PICA_PASS))
PICA_PIXELS(PicaUnlitPS, PicaShade(input, input.position.z, false, true, heaps PICA_PASS))
PICA_PIXELS(PicaUnlitSolidPS, PicaShade(input, input.position.z, false, false, heaps PICA_PASS))
PICA_PIXELS(PicaPlainPS, PicaPlain(input, true, heaps PICA_PASS))
PICA_PIXELS(PicaPlainSolidPS, PicaPlain(input, false, heaps PICA_PASS))

struct PicaWOutput
{
    float4 colour [[color(0)]];
    float depth [[depth(any)]];
};
fragment PicaWOutput PicaWPS(PicaVarying input [[stage_in]], constant PicaTexture* textures [[buffer(0)]],
    constant PicaSampler* samplers [[buffer(1)]], constant PicaBuffers& buffers [[buffer(2)]],
    constant PicaPush& draw [[buffer(8)]])
{
    PicaWOutput o;
    o.depth = saturate(input.depth);
    o.colour = PicaShade(input, o.depth, true, true, { textures, samplers }, buffers.states[draw.state],
        buffers.tables + draw.tables);
    return o;
}

// Copies: one triangle over the viewport; position.xy and constants 0-1 place the source, turned a quarter or not.
struct PicaCopyVarying
{
    float4 position [[position]];
    float2 uv;
};
vertex PicaCopyVarying PicaCopyVS(uint vertexId [[vertex_id]], constant PicaBuffers& buffers [[buffer(2)]],
    constant PicaPush& draw [[buffer(8)]])
{
    constant PicaConstants& state = buffers.states[draw.state];
    float2 at = float2((vertexId << 1) & 2, vertexId & 2);
    PicaCopyVarying o;
    o.position = float4(at.x * 2.0 - 1.0, 1.0 - at.y * 2.0, 0.0, 1.0);
    // textureScale[0]: uv at the corner and along x; [1]: along y.
    o.uv = state.textureScale[0].xy + at.x * state.textureScale[0].zw + at.y * state.textureScale[1].xy;
    return o;
}
fragment float4 PicaCopyPS(PicaCopyVarying input [[stage_in]], constant PicaTexture* textures [[buffer(0)]],
    constant PicaSampler* samplers [[buffer(1)]], constant PicaBuffers& buffers [[buffer(2)]],
    constant PicaPush& draw [[buffer(8)]])
{
    constant PicaConstants& state = buffers.states[draw.state];
    float4 colour = PicaTexel(input.uv, state.textures.x, { textures, samplers });
    return (state.mode.x & 1u) != 0u ? float4(colour.rgb, 1.0) : colour;
}
