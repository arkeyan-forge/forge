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
    bool DecodeTexel(const uint8_t* data, size_t size, unsigned width, unsigned height, uint32_t format, unsigned x,
        unsigned y, Colour& colour)
    {
        if (!data || x >= width || y >= height || format > 13)
            return false;
        const uint64_t index = Morton(x, y, width);
        static constexpr unsigned bits[] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 };
        if (format >= 12)
        {
            const unsigned blockBytes = format == 13 ? 16 : 8;
            const uint64_t block = (index / 64 * 4 + ((x & 7) / 4) + ((y & 7) / 4) * 2) * blockBytes;
            if (block + blockBytes > size)
                return false;
            const uint8_t* p = data + block + (format == 13 ? 8 : 0);
            uint64_t word = 0;
            for (unsigned i = 0; i < 8; ++i)
                word |= uint64_t(p[i]) << (8 * i);
            const unsigned localX = x & 3, localY = y & 3, pixel = localX * 4 + localY;
            const bool flip = (word >> 32) & 1, differential = (word >> 33) & 1;
            const unsigned half = (flip ? localY : localX) / 2;
            static constexpr int modifiers[8][4] = { { 2, 8, -2, -8 }, { 5, 17, -5, -17 }, { 9, 29, -9, -29 },
                { 13, 42, -13, -42 }, { 18, 60, -18, -60 }, { 24, 80, -24, -80 }, { 33, 106, -33, -106 },
                { 47, 183, -47, -183 } };
            const unsigned table = unsigned(word >> (half ? 34 : 37)) & 7;
            const unsigned selector = unsigned((word >> pixel) & 1) | unsigned((word >> (pixel + 16)) & 1) * 2;
            for (unsigned c = 0; c < 3; ++c)
            {
                const unsigned shift = 56 - c * 8;
                int base;
                if (differential)
                {
                    const int first = int((word >> (shift + 3)) & 31);
                    int delta = int((word >> shift) & 7);
                    if (delta & 4)
                        delta -= 8;
                    base = Expand(unsigned(std::clamp(first + (half ? delta : 0), 0, 31)), 5);
                }
                else
                    base = Expand(unsigned(word >> (shift + (half ? 0 : 4))) & 15, 4);
                colour[c] = uint8_t(std::clamp(base + modifiers[table][selector], 0, 255));
            }
            colour[3] = 255;
            if (format == 13)
                colour[3] = uint8_t(((data[block + pixel / 2] >> ((pixel & 1) * 4)) & 15) * 17);
            return true;
        }
        const uint64_t offset = index * bits[format] / 8;
        if (offset + (bits[format] + 7) / 8 > size)
            return false;
        const uint8_t* p = data + offset;
        if (format < 5)
            colour = DecodeColour(p, format == 2 ? 3 : format == 3 ? 2 : format);
        else if (format == 5)
            colour = { p[1], p[1], p[1], p[0] };
        else if (format == 6)
            colour = { p[1], p[0], 0, 255 };
        else if (format == 7)
            colour = { p[0], p[0], p[0], 255 };
        else if (format == 8)
            colour = { 255, 255, 255, p[0] };
        else if (format == 9)
            colour = { uint8_t((p[0] >> 4) * 17), uint8_t((p[0] >> 4) * 17), uint8_t((p[0] >> 4) * 17),
                uint8_t((p[0] & 15) * 17) };
        else
        {
            const uint8_t n = uint8_t(((p[0] >> ((index & 1) * 4)) & 15) * 17);
            colour = format == 10 ? Colour{ n, n, n, 255 } : Colour{ 255, 255, 255, n };
        }
        return true;
    }
}
