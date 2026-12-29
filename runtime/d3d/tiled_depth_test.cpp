// Checks that the depth write-back's tile-by-tile offsets (d3d/tiled_depth.h) are xenos::Tiled2D's for the pitches a
// 32-bit tiled target has, and the depth's conversion to the 360's 20e4. usage: ArkeyanTiledDepthTest
#include "d3d/tiled_depth.h"
#include <bit>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

namespace
{
    // A 20e4 depth's value: 4-bit exponent with bias 15 (0: denormal), 20-bit mantissa.
    float Value(uint32_t depth)
    {
        const uint32_t exponent = depth >> 20, mantissa = depth & 0xFFFFF;
        return exponent == 0 ? std::ldexp(float(mantissa), -34)
                             : std::ldexp(float(0x100000 | mantissa), int(exponent) - 15 - 20);
    }

    int CheckConversion()
    {
        int failures = 0;
        const auto check = [&](float value, uint32_t expected) {
            const uint32_t got = d3d::Float32To20e4(value);
            if (got != expected && failures++ < 10)
                fprintf(stderr, "FAIL %a: %06X, not %06X\n", double(value), got, expected);
        };
        for (uint32_t depth = 0; depth <= 0xFFFFFF; depth++)
            check(Value(depth), depth);
        // Between two depths: the nearest; halfway, the even one, or the upper one of two denormals.
        for (uint32_t depth = 0; depth < 0xFFFFFF; depth += 997)
        {
            const float low = Value(depth), high = Value(depth + 1), middle = low + (high - low) / 2;
            check(low + (high - low) / 4, depth);
            check(high - (high - low) / 4, depth + 1);
            check(middle, depth < 0x100000 || (depth & 1) != 0 ? depth + 1 : depth);
        }
        check(-0.0f, 0);
        check(-1.0f, 0);
        check(std::numeric_limits<float>::quiet_NaN(), 0);
        check(2.0f, 0xFFFFFF);
        check(std::numeric_limits<float>::infinity(), 0xFFFFFF);

        // A row: big-endian, the stencil byte 0, in place too, whatever its length.
        std::vector<uint32_t> row(37), converted(37);
        for (uint32_t i = 0; i < row.size(); i++)
            row[i] = std::bit_cast<uint32_t>(Value(0x012345 * i));
        d3d::GuestDepth(row.data(), converted.data(), uint32_t(row.size()));
        d3d::GuestDepth(row.data(), row.data(), uint32_t(row.size()));
        for (uint32_t i = 0; i < row.size(); i++)
            if ((converted[i] != __builtin_bswap32((0x012345 * i) << 8) || row[i] != converted[i]) && failures++ < 10)
                fprintf(stderr, "FAIL row, texel %u: %08X, in place %08X\n", i, converted[i], row[i]);
        return failures;
    }
}

int main()
{
    int failures = CheckConversion();
    for (uint32_t pitch : { 32u, 64u, 640u, 1024u, 1280u, 1312u, 2560u })
    {
        const uint32_t rows = 736;
        const d3d::TiledDepthLayout layout = d3d::MakeTiledDepthLayout(pitch, rows);
        if (!layout.split)
        {
            fprintf(stderr, "FAIL pitch %u: not tile by tile\n", pitch);
            failures++;
        }
        for (uint32_t y = 0; y < rows; y += 7)
            for (uint32_t x = 0; x < pitch; x += 3)
                if (layout.Offset(x, y) != d3d::xenos::Tiled2D(x, y, pitch, 2) / 4 && failures++ < 10)
                    fprintf(stderr, "FAIL pitch %u (%u, %u)\n", pitch, x, y);
    }
    if (failures == 0)
        printf("tiled depth test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
