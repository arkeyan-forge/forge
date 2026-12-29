#include "gpu.h"
#include <algorithm>
#include <bit>
#include <cmath>

namespace ctr::pica
{
    float Float24(uint32_t value)
    {
        const uint32_t sign = (value & 0x800000) << 8, exponent = (value >> 16) & 127, mantissa = value & 65535;
        if (exponent == 127)
            return std::bit_cast<float>(sign | 0x7f800000 | (mantissa << 7));
        const float result =
            std::ldexp(float(exponent ? mantissa + 65536 : mantissa), int(exponent ? exponent : 1) - 79);
        return sign ? -result : result;
    }
    uint32_t Morton(unsigned x, unsigned y, unsigned width)
    {
        unsigned index = ((y / 8) * ((width + 7) / 8) + x / 8) * 64;
        for (unsigned bit = 0; bit < 3; ++bit)
            index |= ((x >> bit) & 1) << (bit * 2) | ((y >> bit) & 1) << (bit * 2 + 1);
        return index;
    }
    unsigned PixelBytes(uint32_t format) { return format == 0 ? 4 : format == 1 ? 3 : format < 5 ? 2 : 0; }
    namespace
    {
        uint8_t Expand(unsigned value, unsigned bits)
        {
            return uint8_t(bits == 4   ? value * 17
                           : bits == 5 ? (value << 3) | (value >> 2)
                                       : (value << 2) | (value >> 4));
        }
    }
    Colour DecodeColour(const uint8_t* p, uint32_t format)
    {
        if (format == 0)
            return { p[3], p[2], p[1], p[0] };
        if (format == 1)
            return { p[2], p[1], p[0], 255 };
        const unsigned v = p[0] | unsigned(p[1]) << 8;
        if (format == 2)
            return { Expand(v >> 11, 5), Expand((v >> 5) & 63, 6), Expand(v & 31, 5), 255 };
        if (format == 3)
            return { Expand(v >> 11, 5), Expand((v >> 6) & 31, 5), Expand((v >> 1) & 31, 5), uint8_t((v & 1) * 255) };
        if (format == 4)
            return { Expand(v >> 12, 4), Expand((v >> 8) & 15, 4), Expand((v >> 4) & 15, 4), Expand(v & 15, 4) };
        return {};
    }
    void EncodeColour(uint8_t* p, uint32_t format, Colour c)
    {
        if (format == 0)
        {
            p[0] = c[3];
            p[1] = c[2];
            p[2] = c[1];
            p[3] = c[0];
            return;
        }
        if (format == 1)
        {
            p[0] = c[2];
            p[1] = c[1];
            p[2] = c[0];
            return;
        }
        unsigned v = 0;
        if (format == 2)
            v = (c[0] >> 3) << 11 | (c[1] >> 2) << 5 | (c[2] >> 3);
        if (format == 3)
            v = (c[0] >> 3) << 11 | (c[1] >> 3) << 6 | (c[2] >> 3) << 1 | (c[3] >> 7);
        if (format == 4)
            v = (c[0] >> 4) << 12 | (c[1] >> 4) << 8 | (c[2] >> 4) << 4 | (c[3] >> 4);
        p[0] = uint8_t(v);
        p[1] = uint8_t(v >> 8);
    }
    namespace
    {
        constexpr unsigned TextureBits[] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 };

        // Texel `index` of a tile (or of a whole texture) in Morton order, any format but the two compressed ones.
        Colour PlainTexel(const uint8_t* data, uint32_t format, uint64_t index)
        {
            const uint8_t* p = data + index * TextureBits[format] / 8;
            switch (format)
            {
            case 0:
            case 1:
            case 4: return DecodeColour(p, format);
            case 2: return DecodeColour(p, 3);
            case 3: return DecodeColour(p, 2);
            case 5: return { p[1], p[1], p[1], p[0] };
            case 6: return { p[1], p[0], 0, 255 };
            case 7: return { p[0], p[0], p[0], 255 };
            case 8: return { 255, 255, 255, p[0] };
            case 9:
            {
                const uint8_t grey = uint8_t((p[0] >> 4) * 17);
                return { grey, grey, grey, uint8_t((p[0] & 15) * 17) };
            }
            default:
            {
                const uint8_t n = uint8_t(((p[0] >> ((index & 1) * 4)) & 15) * 17);
                return format == 10 ? Colour{ n, n, n, 255 } : Colour{ 255, 255, 255, n };
            }
            }
        }

        // One compressed block of 4 x 4 texels, row by row; `alpha`: 4 bits a texel, column by column, or null.
        void CompressedBlock(const uint8_t* data, const uint8_t* alpha, std::array<Colour, 16>& out)
        {
            uint64_t word = 0;
            for (unsigned i = 0; i < 8; ++i)
                word |= uint64_t(data[i]) << (8 * i);
            const bool flip = (word >> 32) & 1, differential = (word >> 33) & 1;
            static constexpr int Modifiers[8][4] = { { 2, 8, -2, -8 }, { 5, 17, -5, -17 }, { 9, 29, -9, -29 },
                { 13, 42, -13, -42 }, { 18, 60, -18, -60 }, { 24, 80, -24, -80 }, { 33, 106, -33, -106 },
                { 47, 183, -47, -183 } };
            int base[2][3];
            for (unsigned c = 0; c < 3; ++c)
            {
                const unsigned shift = 56 - c * 8;
                if (differential)
                {
                    const int first = int((word >> (shift + 3)) & 31);
                    int delta = int((word >> shift) & 7);
                    if (delta & 4)
                        delta -= 8;
                    base[0][c] = Expand(unsigned(first), 5);
                    base[1][c] = Expand(unsigned(std::clamp(first + delta, 0, 31)), 5);
                }
                else
                {
                    base[0][c] = Expand(unsigned(word >> (shift + 4)) & 15, 4);
                    base[1][c] = Expand(unsigned(word >> shift) & 15, 4);
                }
            }
            for (unsigned pixel = 0; pixel < 16; ++pixel)
            {
                const unsigned x = pixel / 4, y = pixel & 3, half = (flip ? y : x) / 2;
                const unsigned table = unsigned(word >> (half ? 34 : 37)) & 7;
                const unsigned selector = unsigned((word >> pixel) & 1) | unsigned((word >> (pixel + 16)) & 1) * 2;
                Colour& colour = out[y * 4 + x];
                for (unsigned c = 0; c < 3; ++c)
                    colour[c] = uint8_t(std::clamp(base[half][c] + Modifiers[table][selector], 0, 255));
                colour[3] = alpha ? uint8_t(((alpha[pixel / 2] >> ((pixel & 1) * 4)) & 15) * 17) : 255;
            }
        }
    }
    uint64_t TextureSize(unsigned width, unsigned height, uint32_t format)
    {
        return format > 13 ? 0 : uint64_t((width + 7) / 8) * ((height + 7) / 8) * 8 * TextureBits[format];
    }
    void DecodeTexture(const uint8_t* data, unsigned width, unsigned height, uint32_t format, Colour* out)
    {
        static constexpr auto Order = [] {
            std::array<uint8_t, 64> order{}; // a texel's place in a tile, y * 8 + x, by its Morton number
            for (unsigned i = 0; i < 64; ++i)
                order[i] = uint8_t(
                    (i & 1) | (i >> 1 & 2) | (i >> 2 & 4) | (i >> 1 & 1) << 3 | (i >> 3 & 1) << 4 | (i >> 5 & 1) << 5);
            return order;
        }();
        const unsigned tileBytes = 8 * TextureBits[format];
        std::array<Colour, 64> tile;
        for (unsigned ty = 0; ty < height; ty += 8)
            for (unsigned tx = 0; tx < width; tx += 8, data += tileBytes)
            {
                if (format >= 12)
                {
                    const unsigned blockBytes = tileBytes / 4;
                    for (unsigned block = 0; block < 4; ++block)
                    {
                        const uint8_t* p = data + block * blockBytes;
                        std::array<Colour, 16> texels;
                        CompressedBlock(format == 13 ? p + 8 : p, format == 13 ? p : nullptr, texels);
                        for (unsigned y = 0; y < 4; ++y)
                            std::copy_n(&texels[y * 4], 4, &tile[(block / 2 * 4 + y) * 8 + block % 2 * 4]);
                    }
                }
                else
                    for (unsigned i = 0; i < 64; ++i)
                        tile[Order[i]] = PlainTexel(data, format, i);
                for (unsigned y = 0; y < 8 && ty + y < height; ++y)
                    std::copy_n(&tile[y * 8], std::min(8u, width - tx), out + size_t(ty + y) * width + tx);
            }
    }
    bool DecodeTexel(const uint8_t* data, size_t size, unsigned width, unsigned height, uint32_t format, unsigned x,
        unsigned y, Colour& colour)
    {
        if (!data || x >= width || y >= height || format > 13)
            return false;
        const uint64_t index = Morton(x, y, width);
        if (format < 12)
        {
            if (index * TextureBits[format] / 8 + (TextureBits[format] + 7) / 8 > size)
                return false;
            colour = PlainTexel(data, format, index);
            return true;
        }
        const unsigned blockBytes = format == 13 ? 16 : 8;
        const uint64_t block = (index / 64 * 4 + ((x & 7) / 4) + ((y & 7) / 4) * 2) * blockBytes;
        if (block + blockBytes > size)
            return false;
        std::array<Colour, 16> texels;
        CompressedBlock(data + block + (format == 13 ? 8 : 0), format == 13 ? data + block : nullptr, texels);
        colour = texels[(y & 3) * 4 + (x & 3)];
        return true;
    }
}
