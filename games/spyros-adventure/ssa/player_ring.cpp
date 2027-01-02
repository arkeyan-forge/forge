#include "player_ring.h"

#include <algorithm>
#include <cmath>

namespace ssarings
{
    namespace
    {
        struct Color
        {
            float r, g, b, a; // 0 to 1
        };

        Color Unpack(uint32_t c)
        {
            return { float(c & 0xFF) / 255.0f, float((c >> 8) & 0xFF) / 255.0f, float((c >> 16) & 0xFF) / 255.0f,
                float(c >> 24) / 255.0f };
        }

        uint32_t Pack(const Color& c)
        {
            auto byte = [](float v) { return uint32_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); };
            return byte(c.r) | byte(c.g) << 8 | byte(c.b) << 16 | byte(c.a) << 24;
        }

        float Whiteness(uint32_t c)
        {
            const Color k = Unpack(c);
            return std::min({ k.r, k.g, k.b }) * k.a;
        }

        // A coloured pixel's hue turned, its saturation and brightness kept; grey, white and black left alone.
        uint32_t Turn(uint32_t pixel, float hue)
        {
            const Color c = Unpack(pixel);
            const float high = std::max({ c.r, c.g, c.b }), low = std::min({ c.r, c.g, c.b });
            const float saturation = high > 0.0f ? (high - low) / high : 0.0f;
            if (saturation < 0.15f || high < 0.08f)
                return pixel;
            const float h = std::fmod(hue, 360.0f) / 60.0f, f = h - std::floor(h);
            const float p = high * (1.0f - saturation), q = high * (1.0f - saturation * f),
                        t = high * (1.0f - saturation * (1.0f - f));
            Color out{ 0, 0, 0, c.a };
            switch (int(h) % 6)
            {
            case 0: out.r = high, out.g = t, out.b = p; break;
            case 1: out.r = q, out.g = high, out.b = p; break;
            case 2: out.r = p, out.g = high, out.b = t; break;
            case 3: out.r = p, out.g = q, out.b = high; break;
            case 4: out.r = t, out.g = p, out.b = high; break;
            default: out.r = high, out.g = p, out.b = q; break;
            }
            return Pack(out);
        }

        Color Over(const Color& under, const Color& over, float coverage)
        {
            return { under.r + (over.r - under.r) * coverage, under.g + (over.g - under.g) * coverage,
                under.b + (over.b - under.b) * coverage, std::max(under.a, coverage) };
        }

        uint16_t To565(const Color& c)
        {
            return uint16_t(std::lround(c.r * 31.0f) << 11 | std::lround(c.g * 63.0f) << 5 | std::lround(c.b * 31.0f));
        }

        Color From565(uint16_t v)
        {
            return { float(v >> 11) / 31.0f, float((v >> 5) & 63) / 63.0f, float(v & 31) / 31.0f, 1.0f };
        }

        void AlphaPalette(uint8_t a0, uint8_t a1, uint8_t palette[8])
        {
            palette[0] = a0, palette[1] = a1;
            if (a0 > a1)
                for (int i = 1; i < 7; i++)
                    palette[i + 1] = uint8_t(((7 - i) * a0 + i * a1) / 7);
            else
            {
                for (int i = 1; i < 5; i++)
                    palette[i + 1] = uint8_t(((5 - i) * a0 + i * a1) / 5);
                palette[6] = 0, palette[7] = 255;
            }
        }

        void ColorPalette(uint16_t c0, uint16_t c1, Color palette[4])
        {
            palette[0] = From565(c0), palette[1] = From565(c1);
            for (int i = 0; i < 3; i++)
            {
                const float a = (&palette[0].r)[i], b = (&palette[1].r)[i];
                (&palette[2].r)[i] = (2.0f * a + b) / 3.0f;
                (&palette[3].r)[i] = (a + 2.0f * b) / 3.0f;
            }
        }
    }

    Box NumberBox(const Picture& player1, const Picture& player2)
    {
        if (player1.width != player2.width || player1.height != player2.height)
            return {};
        uint32_t x0 = player1.width, y0 = player1.height, x1 = 0, y1 = 0;
        for (uint32_t y = 0; y < player1.height; y++)
            for (uint32_t x = 0; x < player1.width; x++)
            {
                const size_t i = size_t(y) * player1.width + x;
                if (std::fabs(Whiteness(player1.rgba[i]) - Whiteness(player2.rgba[i])) > 0.25f)
                {
                    x0 = std::min(x0, x), y0 = std::min(y0, y);
                    x1 = std::max(x1, x), y1 = std::max(y1, y);
                }
            }
        if (x1 < x0)
            return {};
        x0 = x0 > 0 ? x0 - 1 : 0, y0 = y0 > 0 ? y0 - 1 : 0;
        x1 = std::min(x1 + 1, player1.width - 1), y1 = std::min(y1 + 1, player1.height - 1);
        return { x0, y0, x1 - x0 + 1, y1 - y0 + 1 };
    }

    Picture PlayerRing(const Picture& player1, const Picture& player2, float hue, const Box& box,
        const std::vector<float>& digit, float outline)
    {
        Picture out = player1;
        for (uint32_t& pixel : out.rgba)
            pixel = Turn(pixel, hue);
        if (box.width == 0 || digit.size() != size_t(box.width) * box.height || player2.rgba.size() != out.rgba.size())
            return out;
        // The pictures' colours for a number: the whitest, and the darkest opaque one.
        Color white{ 1, 1, 1, 1 }, dark{ 0, 0, 0, 1 };
        float whitest = -1.0f, darkest = 2.0f;
        for (uint32_t y = box.y; y < box.y + box.height; y++)
            for (uint32_t x = box.x; x < box.x + box.width; x++)
                for (const Picture* p : { &player1, &player2 })
                {
                    const uint32_t pixel = p->rgba[size_t(y) * out.width + x];
                    const Color c = Unpack(pixel);
                    if (c.a < 0.5f)
                        continue;
                    if (Whiteness(pixel) > whitest)
                        whitest = Whiteness(pixel), white = c;
                    const float high = std::max({ c.r, c.g, c.b });
                    if (high < darkest)
                        darkest = high, dark = Turn(pixel, hue) == pixel ? c : Unpack(Turn(pixel, hue));
                }
        // The coverage of the number's edge: the number grown by `outline` pixels.
        std::vector<float> edge(digit.size(), 0.0f);
        const int reach = int(std::ceil(outline));
        for (int y = 0; y < int(box.height); y++)
            for (int x = 0; x < int(box.width); x++)
            {
                float best = 0.0f;
                for (int dy = -reach; dy <= reach; dy++)
                    for (int dx = -reach; dx <= reach; dx++)
                    {
                        const int sx = x + dx, sy = y + dy;
                        if (sx < 0 || sy < 0 || sx >= int(box.width) || sy >= int(box.height))
                            continue;
                        const float distance = std::sqrt(float(dx * dx + dy * dy));
                        const float weight = std::clamp(outline + 0.5f - distance, 0.0f, 1.0f);
                        best = std::max(best, digit[size_t(sy) * box.width + sx] * weight);
                    }
                edge[size_t(y) * box.width + x] = best;
            }
        for (uint32_t y = 0; y < box.height; y++)
            for (uint32_t x = 0; x < box.width; x++)
            {
                const size_t i = size_t(box.y + y) * out.width + box.x + x, j = size_t(y) * box.width + x;
                const uint32_t one = Turn(player1.rgba[i], hue), two = Turn(player2.rgba[i], hue);
                Color c = Unpack(Whiteness(one) <= Whiteness(two) ? one : two);
                c = Over(c, dark, edge[j]);
                c = Over(c, white, digit[j]);
                out.rgba[i] = Pack(c);
            }
        return out;
    }

    std::vector<uint8_t> EncodeDxt5(const Picture& picture)
    {
        const uint32_t blocksX = picture.width / 4, blocksY = picture.height / 4;
        std::vector<uint8_t> out(size_t(blocksX) * blocksY * 16, 0);
        for (uint32_t by = 0; by < blocksY; by++)
            for (uint32_t bx = 0; bx < blocksX; bx++)
            {
                Color texel[16];
                for (uint32_t i = 0; i < 16; i++)
                    texel[i] = Unpack(picture.rgba[size_t(by * 4 + i / 4) * picture.width + bx * 4 + i % 4]);
                uint8_t* block = &out[(size_t(by) * blocksX + bx) * 16];
                // Alpha: the block's range in eight steps.
                uint8_t high = 0, low = 255;
                for (const Color& t : texel)
                {
                    const uint8_t a = uint8_t(std::lround(t.a * 255.0f));
                    high = std::max(high, a), low = std::min(low, a);
                }
                uint8_t palette[8];
                AlphaPalette(high, low, palette);
                uint64_t alphaBits = 0;
                for (int i = 0; i < 16; i++)
                {
                    const int a = int(std::lround(texel[i].a * 255.0f));
                    int best = 0;
                    for (int k = 1; k < 8; k++)
                        if (std::abs(palette[k] - a) < std::abs(palette[best] - a))
                            best = k;
                    alphaBits |= uint64_t(best) << (3 * i);
                }
                block[0] = high, block[1] = low;
                for (int i = 0; i < 6; i++)
                    block[2 + i] = uint8_t(alphaBits >> (8 * i));
                // Colour: the corners of the block's colour box, over its visible texels.
                Color top{ 0, 0, 0, 1 }, bottom{ 1, 1, 1, 1 };
                bool any = false;
                for (const Color& t : texel)
                    if (t.a > 0.0f)
                    {
                        any = true;
                        top = { std::max(top.r, t.r), std::max(top.g, t.g), std::max(top.b, t.b), 1 };
                        bottom = { std::min(bottom.r, t.r), std::min(bottom.g, t.g), std::min(bottom.b, t.b), 1 };
                    }
                if (!any)
                    top = bottom = { 0, 0, 0, 1 };
                // The box's diagonal that follows the colours: green and blue falling as red rises swap ends.
                Color mean{ 0, 0, 0, 0 };
                float count = 0.0f;
                for (const Color& t : texel)
                    if (t.a > 0.0f)
                        mean = { mean.r + t.r, mean.g + t.g, mean.b + t.b, 0 }, count += 1.0f;
                if (count > 0.0f)
                {
                    mean = { mean.r / count, mean.g / count, mean.b / count, 0 };
                    float rg = 0.0f, rb = 0.0f;
                    for (const Color& t : texel)
                        if (t.a > 0.0f)
                            rg += (t.r - mean.r) * (t.g - mean.g), rb += (t.r - mean.r) * (t.b - mean.b);
                    if (rg < 0.0f)
                        std::swap(top.g, bottom.g);
                    if (rb < 0.0f)
                        std::swap(top.b, bottom.b);
                }
                uint16_t c0 = To565(top), c1 = To565(bottom);
                if (c0 < c1)
                    std::swap(c0, c1);
                Color colors[4];
                ColorPalette(c0, c1, colors);
                uint32_t colorBits = 0;
                for (int i = 0; i < 16; i++)
                {
                    int best = 0;
                    float bestDistance = 1e9f;
                    for (int k = 0; k < 4; k++)
                    {
                        const float dr = colors[k].r - texel[i].r, dg = colors[k].g - texel[i].g,
                                    db = colors[k].b - texel[i].b, distance = dr * dr + dg * dg + db * db;
                        if (distance < bestDistance)
                            bestDistance = distance, best = k;
                    }
                    colorBits |= uint32_t(c0 == c1 ? 0 : best) << (2 * i);
                }
                block[8] = uint8_t(c0), block[9] = uint8_t(c0 >> 8), block[10] = uint8_t(c1),
                block[11] = uint8_t(c1 >> 8);
                for (int i = 0; i < 4; i++)
                    block[12 + i] = uint8_t(colorBits >> (8 * i));
            }
        return out;
    }

    Picture DecodeDxt5(const uint8_t* blocks, uint32_t width, uint32_t height)
    {
        Picture out{ width, height, std::vector<uint32_t>(size_t(width) * height, 0) };
        const uint32_t blocksX = width / 4;
        for (uint32_t by = 0; by < height / 4; by++)
            for (uint32_t bx = 0; bx < blocksX; bx++)
            {
                const uint8_t* block = blocks + (size_t(by) * blocksX + bx) * 16;
                uint8_t alphas[8];
                AlphaPalette(block[0], block[1], alphas);
                uint64_t alphaBits = 0;
                for (int i = 0; i < 6; i++)
                    alphaBits |= uint64_t(block[2 + i]) << (8 * i);
                Color colors[4];
                ColorPalette(uint16_t(block[8] | block[9] << 8), uint16_t(block[10] | block[11] << 8), colors);
                const uint32_t colorBits =
                    uint32_t(block[12] | block[13] << 8 | block[14] << 16 | uint32_t(block[15]) << 24);
                for (uint32_t i = 0; i < 16; i++)
                {
                    Color c = colors[(colorBits >> (2 * i)) & 3];
                    c.a = float(alphas[(alphaBits >> (3 * i)) & 7]) / 255.0f;
                    out.rgba[size_t(by * 4 + i / 4) * width + bx * 4 + i % 4] = Pack(c);
                }
            }
        return out;
    }
}
