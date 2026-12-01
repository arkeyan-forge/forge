#include <metal_stdlib>
using namespace metal;
#include "gx_tev.h"

struct GxConstants
{
    uint4 bp[64];
    int4 registers[4];
    int4 konst[4];
};
struct GxImages
{
    texture2d<float> t0 [[id(0)]];
    texture2d<float> t1 [[id(1)]];
    texture2d<float> t2 [[id(2)]];
    texture2d<float> t3 [[id(3)]];
    texture2d<float> t4 [[id(4)]];
    texture2d<float> t5 [[id(5)]];
    texture2d<float> t6 [[id(6)]];
    texture2d<float> t7 [[id(7)]];
    constant GxConstants* state [[id(8)]];
};
struct GxInputVertex
{
    float4 position [[attribute(0)]];
    float4 colour0 [[attribute(1)]];
    float4 colour1 [[attribute(2)]];
    float2 uv0 [[attribute(3)]];
    float2 uv1 [[attribute(4)]];
    float2 uv2 [[attribute(5)]];
    float2 uv3 [[attribute(6)]];
    float2 uv4 [[attribute(7)]];
    float2 uv5 [[attribute(8)]];
    float2 uv6 [[attribute(9)]];
    float2 uv7 [[attribute(10)]];
};
struct GxVarying
{
    float4 position [[position]];
    float4 colour0;
    float4 colour1;
    float2 uv0;
    float2 uv1;
    float2 uv2;
    float2 uv3;
    float2 uv4;
    float2 uv5;
    float2 uv6;
    float2 uv7;
};
vertex GxVarying GxVS(GxInputVertex v [[stage_in]])
{
    GxVarying o;
    o.position = v.position;
    o.colour0 = v.colour0;
    o.colour1 = v.colour1;
    o.uv0 = v.uv0;
    o.uv1 = v.uv1;
    o.uv2 = v.uv2;
    o.uv3 = v.uv3;
    o.uv4 = v.uv4;
    o.uv5 = v.uv5;
    o.uv6 = v.uv6;
    o.uv7 = v.uv7;
    return o;
}
int2 GxSize(uint map, constant GxImages& images)
{
    switch (map)
    {
    case 0: return int2(images.t0.get_width(), images.t0.get_height());
    case 1: return int2(images.t1.get_width(), images.t1.get_height());
    case 2: return int2(images.t2.get_width(), images.t2.get_height());
    case 3: return int2(images.t3.get_width(), images.t3.get_height());
    case 4: return int2(images.t4.get_width(), images.t4.get_height());
    case 5: return int2(images.t5.get_width(), images.t5.get_height());
    case 6: return int2(images.t6.get_width(), images.t6.get_height());
    case 7: return int2(images.t7.get_width(), images.t7.get_height());
    default: return int2(1);
    }
}
float4 GxLoad(uint map, int2 p, constant GxImages& images)
{
    switch (map)
    {
    case 0: return images.t0.read(uint2(p));
    case 1: return images.t1.read(uint2(p));
    case 2: return images.t2.read(uint2(p));
    case 3: return images.t3.read(uint2(p));
    case 4: return images.t4.read(uint2(p));
    case 5: return images.t5.read(uint2(p));
    case 6: return images.t6.read(uint2(p));
    case 7: return images.t7.read(uint2(p));
    default: return float4(1);
    }
}
#define BP(i) state.bp[(i) / 4][(i) % 4]
int4 GxSample(uint map, float2 uv, constant GxConstants& state, constant GxImages& images)
{

    uint group = map < 4 ? 0x80 + map : 0xA0 + map - 4;
    uint mode = BP(group);
    int2 size = GxSize(map, images);
    float2 at = uv * float2(size) - 0.5;
    int2 p = int2(floor(at));
    float2 f = at - floor(at);
    if ((mode & 16) == 0)
    {
        p = int2(floor(at + 0.5));
        f = float2(0, 0);
    }
    float4 sum = float4(0, 0, 0, 0);
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
        {
            int2 q = int2(GxWrap(p.x + x, size.x, mode & 3), GxWrap(p.y + y, size.y, (mode >> 2) & 3));
            sum += GxLoad(map, q, images) * (x == 0 ? 1 - f.x : f.x) * (y == 0 ? 1 - f.y : f.y);
        }
    return int4(floor(sum * 255.0 + 0.5));
}
fragment float4 GxPS(GxVarying input [[stage_in]], constant GxImages& images [[buffer(0)]])
{
    constant GxConstants& state = *images.state;

    float2 coords[8] = { input.uv0, input.uv1, input.uv2, input.uv3, input.uv4, input.uv5, input.uv6, input.uv7 };
    TevRegisters r, k;
    for (uint i = 0; i < 4; ++i)
    {
        r.value[i] = state.registers[i];
        k.value[i] = state.konst[i];
    }
    uint stages = ((BP(0) >> 10) & 15) + 1;
    for (uint s = 0; s < stages; ++s)
    {
        uint order = BP(0x28 + s / 2) >> ((s & 1) * 12);
        uint coord = (order >> 3) & 7, channel = (order >> 7) & 7;
        int4 ras = channel < 2 ? int4(channel == 0 ? input.colour0 : input.colour1) : GxSplat(0);
        int4 tex = GxSplat(255);
        if ((order & 64) != 0)
            tex = GxSample(order & 7, coords[coord], state, images);
        uint ce = BP(0xC0 + 2 * s), ae = BP(0xC1 + 2 * s);
        int4 originalRas = ras, originalTex = tex;
        uint rasSwap = ae & 3, texSwap = (ae >> 2) & 3;
        for (uint ch = 0; ch < 4; ++ch)
        {
            uint rb = BP(0xF6 + rasSwap * 2 + ch / 2), tb = BP(0xF6 + texSwap * 2 + ch / 2);
            ras[ch] = originalRas[(rb >> ((ch & 1) * 2)) & 3];
            tex[ch] = originalTex[(tb >> ((ch & 1) * 2)) & 3];
        }
        uint select = BP(0xF6 + s / 2) >> ((s & 1) * 10);
        int4 konst;
        for (int ch = 0; ch < 4; ++ch)
            konst[ch] = GxKonst((select >> (ch == 3 ? 9 : 4)) & 31, ch, ch == 3, k);
        int4 colour = GxCombine(ce, false, r, tex, ras, konst);
        int4 alpha = GxCombine(ae, true, r, tex, ras, konst);
        // Constant indices: Metal loses a store through a computed index when the alpha test discards.
        for (uint i = 0; i < 4; ++i)
        {
            if (i == ((ce >> 22) & 3) || (i == 0 && s + 1 == stages))
                r.value[i].rgb = colour.rgb;
            if (i == ((ae >> 22) & 3) || (i == 0 && s + 1 == stages))
                r.value[i].a = alpha.a;
        }
    }
    int4 result = clamp(r.value[0], GxSplat(0), GxSplat(255));
    uint test = BP(0xF3), logic = test >> 22;
    bool a = GxCompare((test >> 16) & 7, result.a, int(test & 255));
    bool b = GxCompare((test >> 19) & 7, result.a, int((test >> 8) & 255));
    bool pass = logic == 0 ? a && b : logic == 1 ? a || b : logic == 2 ? a != b : a == b;
    if (!pass)
        discard_fragment();
    return float4(result) / 255.0;
}
fragment float4 GxCopyPS(GxVarying input [[stage_in]], constant GxImages& images [[buffer(0)]])
{
    constant GxConstants& state = *images.state;

    if ((BP(0x52) & 0x4000) != 0)
    {
        int2 size = GxSize(0, images);
        uint sourceHeight = ((BP(0x4A) >> 10) & 1023) + 1;
        uint scale = BP(0x4E) & 511;
        uint height = (BP(0x52) & 0x400) != 0 && scale != 0 ? ((sourceHeight - 1) * 256) / scale + 1 : sourceHeight;
        uint row = min(uint(input.position.y) * sourceHeight / height, sourceHeight - 1);
        uint left = BP(0x49) & 1023, top = (BP(0x49) >> 10) & 1023;
        uint x = uint(input.position.x), sx = min(left + (x & ~1u), uint(size.x - 2));
        int2 p = int2(sx + (x & 1), min(top + row, uint(size.y - 1)));
        int2 q = int2(sx + ((x & 1) ^ 1), p.y);
        int4 a = int4(floor(GxLoad(0, p, images) * 255.0 + 0.5));
        int4 b = int4(floor(GxLoad(0, q, images) * 255.0 + 0.5));
        return float4(GxXfbPixel(GxYuv(a), GxYuv(b), (x & 1) != 0)) / 255.0;
    }
    uint raw = (BP(0x52) >> 3) & 15, format = ((raw >> 1) & 7) | ((raw & 1) << 3);
    uint divisor = (BP(0x52) & 512) != 0 ? 2 : 1;
    int2 left = int2(BP(0x49) & 1023, (BP(0x49) >> 10) & 1023);
    int2 size = GxSize(0, images);
    int2 extent = min(int2((BP(0x4A) & 1023) + 1, ((BP(0x4A) >> 10) & 1023) + 1), size - left);
    int2 at = left + int2(input.position.xy) * int(divisor);
    int4 sum = GxSplat(0);
    for (uint y = 0; y < divisor; ++y)
        for (uint x = 0; x < divisor; ++x)
            sum += int4(floor(GxLoad(0, min(at + int2(x, y), left + extent - 1), images) * 255.0 + 0.5));
    int4 colour = sum / int(divisor * divisor);
    return float4(GxCopyColour(colour, format, (BP(0x52) & 0x8000) != 0)) / 255.0;
}
