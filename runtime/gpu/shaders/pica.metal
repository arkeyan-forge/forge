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

int4 PicaBytes(float4 colour) { return int4(round(saturate(colour) * 255.0)); }
// Rows in memory go down where a texture's t goes up.
float2 PicaPlace(float2 uv, float4 scale) { return float2(uv.x, 1.0 - uv.y) * scale.xy + scale.zw; }
float4 PicaTexel(float2 uv, uint slots, PicaHeaps heaps)
{
    return heaps.textures[slots & 0xffffu].image.sample(heaps.samplers[slots >> 16].filter, uv);
}

int4 PicaShade(PicaVarying input, float depth, PicaHeaps heaps PICA_STATE)
{
    float2 uv0 = (state.mode.x & PICA_PROJECT) != 0u ? input.uv0.xy / input.uv0.z : input.uv0.xy;
    float2 uv2 = (state.mode.x & PICA_UNIT2_SHARES) != 0u ? input.uv12.xy : input.uv12.zw;
    PicaSources from;
    from.interpolated = PicaBytes(input.colour);
    from.texture0 = PicaBytes(PicaTexel(PicaPlace(uv0, state.textureScale[0]), state.textures.x, heaps));
    from.texture1 = PicaBytes(PicaTexel(PicaPlace(input.uv12.xy, state.textureScale[1]), state.textures.y, heaps));
    from.texture2 = PicaBytes(PicaTexel(PicaPlace(uv2, state.textureScale[2]), state.textures.z, heaps));
    from.texture3 = int4(0, 0, 0, 0);
    from.primary = int4(0, 0, 0, 0);
    from.secondary = int4(0, 0, 0, 0);
    if ((state.mode.x & PICA_LIT) != 0u)
    {
        uint unit = (state.lighting.x >> 22) & 3u, shadowUnit = (state.lighting.x >> 24) & 3u;
        int4 bump = unit == 0u ? from.texture0 : unit == 1u ? from.texture1 : from.texture2;
        int4 shadow = shadowUnit == 0u ? from.texture0 : shadowUnit == 1u ? from.texture1 : from.texture2;
        PicaLit lit = PicaLighting(
            input.quaternion, input.view, float3(bump.rgb) / 127.5 - 1.0, float(shadow.a) / 255.0 PICA_PASS);
        from.primary = PicaBytes(lit.primary);
        from.secondary = PicaBytes(lit.secondary);
    }
    int4 colour = PicaCombiners(from PICA_PASS);
    if (PicaAlphaFails(colour.a PICA_PASS))
        discard_fragment();
    if ((state.mode.x & PICA_FOG) != 0u)
        colour = PicaFog(colour, depth PICA_PASS);
    return colour;
}

fragment float4 PicaPS(PicaVarying input [[stage_in]], constant PicaTexture* textures [[buffer(0)]],
    constant PicaSampler* samplers [[buffer(1)]], constant PicaBuffers& buffers [[buffer(2)]],
    constant PicaPush& draw [[buffer(8)]])
{
    return float4(PicaShade(input, input.position.z, { textures, samplers }, buffers.states[draw.state],
               buffers.tables + draw.tables)) /
           255.0;
}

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
    o.colour = float4(PicaShade(input, o.depth, { textures, samplers }, buffers.states[draw.state],
                   buffers.tables + draw.tables)) /
               255.0;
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
