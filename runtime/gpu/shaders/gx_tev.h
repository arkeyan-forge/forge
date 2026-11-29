// Integer arithmetic keeps TEV's signed registers and byte inputs independent of target precision.
int4 GxSplat(int value) { return int4(value, value, value, value); }

struct TevRegisters
{
    int4 value[4];
};

bool GxCompare(uint function, int a, int b)
{
    switch (function)
    {
    case 0: return false;
    case 1: return a < b;
    case 2: return a == b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a != b;
    case 6: return a >= b;
    default: return true;
    }
}

int GxKonst(uint select, int channel, bool alpha, TevRegisters k)
{
    if (select < 8)
        return (8 - int(select)) * 255 / 8;
    if (!alpha && select >= 12 && select < 16)
        return k.value[select - 12][channel];
    if (select >= 16)
        return k.value[(select - 16) % 4][(select - 16) / 4];
    return 0;
}

int4 GxInput(uint which, bool alpha, TevRegisters r, int4 tex, int4 ras, int4 k)
{
    if (alpha)
    {
        if (which < 4)
            return GxSplat(r.value[which].a);
        if (which == 4)
            return GxSplat(tex.a);
        if (which == 5)
            return GxSplat(ras.a);
        if (which == 6)
            return GxSplat(k.a);
        return GxSplat(0);
    }
    if (which < 8)
        return (which & 1) != 0 ? GxSplat(r.value[which / 2].a) : r.value[which / 2];
    switch (which)
    {
    case 8: return tex;
    case 9: return GxSplat(tex.a);
    case 10: return ras;
    case 11: return GxSplat(ras.a);
    case 12: return GxSplat(255);
    case 13: return GxSplat(128);
    case 14: return k;
    default: return GxSplat(0);
    }
}

int4 GxCombine(uint env, bool alpha, TevRegisters r, int4 tex, int4 ras, int4 k)
{
    uint width = alpha ? 3 : 4, shift = alpha ? 4 : 0, mask = (1u << width) - 1;
    int4 a = GxInput((env >> (shift + width * 3)) & mask, alpha, r, tex, ras, k) & 255;
    int4 b = GxInput((env >> (shift + width * 2)) & mask, alpha, r, tex, ras, k) & 255;
    int4 c = GxInput((env >> (shift + width)) & mask, alpha, r, tex, ras, k) & 255;
    int4 d = GxInput((env >> shift) & mask, alpha, r, tex, ras, k);
    uint bias = (env >> 16) & 3, op = (env >> 18) & 1, scale = (env >> 20) & 3;
    int4 result;
    if (bias == 3)
    {
        int4 av = a, bv = b;
        if (!alpha && scale < 3)
        {
            int pa = a.r, pb = b.r;
            if (scale >= 1)
            {
                pa |= a.g << 8;
                pb |= b.g << 8;
            }
            if (scale >= 2)
            {
                pa |= a.b << 16;
                pb |= b.b << 16;
            }
            av = GxSplat(pa);
            bv = GxSplat(pb);
        }
        for (int ch = 0; ch < 4; ++ch)
            result[ch] = d[ch] + ((op != 0 ? av[ch] == bv[ch] : av[ch] > bv[ch]) ? c[ch] : 0);
    }
    else
    {
        int4 t = (a * (256 - (c + (c >> 7))) + b * (c + (c >> 7))) >> 8;
        result = d + (op != 0 ? -t : t) + (bias == 1 ? 128 : bias == 2 ? -128 : 0);
        if (scale == 1)
            result *= 2;
        if (scale == 2)
            result *= 4;
        if (scale == 3)
            result /= 2;
    }
    return (env & (1u << 19)) != 0 ? clamp(result, GxSplat(0), GxSplat(255))
                                   : clamp(result, GxSplat(-1024), GxSplat(1023));
}

int GxWrap(int i, int size, uint mode)
{
    if (mode == 1)
        return ((i % size) + size) % size;
    if (mode == 2)
    {
        int m = ((i % (2 * size)) + 2 * size) % (2 * size);
        return m < size ? m : 2 * size - 1 - m;
    }
    return clamp(i, 0, size - 1);
}

int GxExpand(int v, uint bits)
{
    return bits == 3   ? (v << 5) | (v << 2) | (v >> 1)
           : bits == 4 ? v * 17
           : bits == 5 ? (v << 3) | (v >> 2)
                       : (v << 2) | (v >> 4);
}
int4 GxCopyColour(int4 p, uint format, bool intensity)
{
    int i = intensity ? 16 + ((66 * p.r + 129 * p.g + 25 * p.b + 128) >> 8) : p.r;
    if (format == 0)
        return GxSplat((i >> 4) * 17);
    if (format == 1)
        return GxSplat(i);
    if (format == 2)
        return int4((i >> 4) * 17, (i >> 4) * 17, (i >> 4) * 17, (p.a >> 4) * 17);
    if (format == 3)
        return int4(i, i, i, p.a);
    if (format == 4)
        return int4(GxExpand(p.r >> 3, 5), GxExpand(p.g >> 2, 6), GxExpand(p.b >> 3, 5), 255);
    if (format == 5)
    {
        uint bits = p.a >= 224 ? 5 : 4;
        return int4(GxExpand(p.r >> (8 - bits), bits), GxExpand(p.g >> (8 - bits), bits),
            GxExpand(p.b >> (8 - bits), bits), p.a >= 224 ? 255 : GxExpand(p.a >> 5, 3));
    }
    return p;
}

int3 GxYuv(int4 p)
{
    return int3(16 + ((66 * p.r + 129 * p.g + 25 * p.b + 128) >> 8),
        128 + ((-38 * p.r - 74 * p.g + 112 * p.b + 128) >> 8), 128 + ((112 * p.r - 94 * p.g - 18 * p.b + 128) >> 8));
}
int4 GxXfbPixel(int3 p, int3 other, bool odd)
{
    int u = clamp((p.g + other.g + 1) / 2, 0, 255) - 128;
    int v = clamp((p.b + other.b + 1) / 2, 0, 255) - 128;
    int y = 298 * (clamp(p.r, 0, 255) - 16);
    return clamp(int4((y + 409 * v + 128) >> 8, (y - 100 * u - 208 * v + 128) >> 8, (y + 516 * u + 128) >> 8, 255),
        GxSplat(0), GxSplat(255));
}
