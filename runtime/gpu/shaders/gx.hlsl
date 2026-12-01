#include "gx_tev.h"
#if defined(GX_SPIRV)
#define GX_BINDING(index) [[vk::binding(index, 0)]]
#else
#define GX_BINDING(index)
#endif

struct GxConstants
{
    uint4 bp[64];
    int4 registers[4];
    int4 konst[4];
};
GX_BINDING(8) ConstantBuffer<GxConstants> state : register(b8);
GX_BINDING(0) Texture2D<float4> t0 : register(t0);
GX_BINDING(1) Texture2D<float4> t1 : register(t1);
GX_BINDING(2) Texture2D<float4> t2 : register(t2);
GX_BINDING(3) Texture2D<float4> t3 : register(t3);
GX_BINDING(4) Texture2D<float4> t4 : register(t4);
GX_BINDING(5) Texture2D<float4> t5 : register(t5);
GX_BINDING(6) Texture2D<float4> t6 : register(t6);
GX_BINDING(7) Texture2D<float4> t7 : register(t7);
struct GxVarying
{
    float4 position : SV_Position;
    float4 colour0 : COLOR0;
    float4 colour1 : COLOR1;
    float2 uv[8] : TEXCOORD0;
};
struct GxInputVertex
{
    float4 position : ATTRIBUTE0;
    float4 colour0 : ATTRIBUTE1;
    float4 colour1 : ATTRIBUTE2;
    float2 uv0 : ATTRIBUTE3;
    float2 uv1 : ATTRIBUTE4;
    float2 uv2 : ATTRIBUTE5;
    float2 uv3 : ATTRIBUTE6;
    float2 uv4 : ATTRIBUTE7;
    float2 uv5 : ATTRIBUTE8;
    float2 uv6 : ATTRIBUTE9;
    float2 uv7 : ATTRIBUTE10;
};
GxVarying GxVS(GxInputVertex v)
{
    GxVarying o;
    o.position = v.position;
    o.colour0 = v.colour0;
    o.colour1 = v.colour1;
    o.uv[0] = v.uv0;
    o.uv[1] = v.uv1;
    o.uv[2] = v.uv2;
    o.uv[3] = v.uv3;
    o.uv[4] = v.uv4;
    o.uv[5] = v.uv5;
    o.uv[6] = v.uv6;
    o.uv[7] = v.uv7;
    return o;
}
int2 GxSize(uint map, uint images)
{
    uint w = 1, h = 1;
    switch (map)
    {
    case 0: t0.GetDimensions(w, h); break;
    case 1: t1.GetDimensions(w, h); break;
    case 2: t2.GetDimensions(w, h); break;
    case 3: t3.GetDimensions(w, h); break;
    case 4: t4.GetDimensions(w, h); break;
    case 5: t5.GetDimensions(w, h); break;
    case 6: t6.GetDimensions(w, h); break;
    case 7: t7.GetDimensions(w, h); break;
    }
    return int2(w, h);
}
float4 GxLoad(uint map, int2 p, uint images)
{
    switch (map)
    {
    case 0: return t0.Load(int3(p, 0));
    case 1: return t1.Load(int3(p, 0));
    case 2: return t2.Load(int3(p, 0));
    case 3: return t3.Load(int3(p, 0));
    case 4: return t4.Load(int3(p, 0));
    case 5: return t5.Load(int3(p, 0));
    case 6: return t6.Load(int3(p, 0));
    case 7: return t7.Load(int3(p, 0));
    default: return float4(1, 1, 1, 1);
    }
}
#define BP(i) state.bp[(i) / 4][(i) % 4]
int4 GxSample(uint map, float2 uv, GxConstants state, uint images)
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
float4 GxPS(GxVarying input) : SV_Target
{
    uint images = 0;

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
            tex = GxSample(order & 7, input.uv[coord], state, images);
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
        discard;
    return float4(result) / 255.0;
}
float4 GxCopyPS(GxVarying input) : SV_Target
{
    uint images = 0;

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
