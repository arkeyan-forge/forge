#pragma once

// xenos::Tiled2D for 32-bit texels a tile at a time (d3d/render.cpp, WriteBackDepth): the offset (in texels) of each
// texel of a 32x32 tile, and whether, for this pitch, Tiled2D(x, y) is the tile's 4 KB (tiles in row order) plus the
// offset of (x % 32, y % 32). The offsets come from Tiled2D and the split is checked against it over the whole image;
// without it the write-back calls Tiled2D per texel, which was a third of SSA's GPU thread
// (docs/runtime/gpu/renderer_threads.md). And the depth's conversion.
#include "d3d/xenos.h"
#include <array>
#include <bit>
#include <cstdint>

namespace d3d
{
    // Xenos 20e4 depth (D24FS8): 4-bit exponent with bias 15, 20-bit mantissa, values in [0, 2). No branch, so that a loop
    // over it is vectorized.
    inline uint32_t Float32To20e4(float value)
    {
        const uint32_t bits = std::bit_cast<uint32_t>(value);
        const uint32_t rebased = bits - (112u << 23); // exponent bias 127 -> 15
        const uint32_t normal = (rebased + 3 + ((rebased >> 3) & 1)) >> 3; // to 20 mantissa bits, nearest even
        // Below 2^-14, denormal: * 2^34, to nearest, halves up.
        const bool small = bits < 0x38800000;
        const float scaled = (small ? value : 0.0f) * 17179869184.0f;
        const int32_t whole = int32_t(scaled);
        const uint32_t denormal = uint32_t(whole + int32_t(scaled - float(whole) >= 0.5f));
        const uint32_t inRange = small ? denormal : normal;
        // From 0x3FFFFFF8 on it rounds to 2 or more (or is infinite); negative or not a number: 0.
        const uint32_t clamped = bits >= 0x3FFFFFF8 ? 0xFFFFFFu : inRange;
        return value > 0.0f ? clamped : 0u;
    }

    // `count` host depths (the bits of floats) as the 360 stores them: 20e4 in bits 31-8, stencil 0, big-endian.
    // `guest` may be `host`.
    inline void GuestDepth(const uint32_t* host, uint32_t* guest, uint32_t count)
    {
        for (uint32_t i = 0; i < count; i++)
            guest[i] = __builtin_bswap32(Float32To20e4(std::bit_cast<float>(host[i])) << 8);
    }

    struct TiledDepthLayout
    {
        uint32_t pitch = 0, rows = 0;
        bool split = false;
        std::array<uint16_t, 32 * 32> inTile{};

        uint32_t Offset(uint32_t x, uint32_t y) const
        {
            return (((y >> 5) * (pitch >> 5) + (x >> 5)) << 10) + inTile[(y & 31) * 32 + (x & 31)];
        }
    };

    inline TiledDepthLayout MakeTiledDepthLayout(uint32_t pitch, uint32_t rows)
    {
        TiledDepthLayout layout;
        layout.pitch = pitch;
        layout.rows = rows;
        for (uint32_t y = 0; y < 32; y++)
            for (uint32_t x = 0; x < 32; x++)
                layout.inTile[y * 32 + x] = uint16_t(xenos::Tiled2D(x, y, pitch, 2) / 4);
        layout.split = true;
        for (uint32_t y = 0; y < rows && layout.split; y++)
            for (uint32_t x = 0; x < pitch && layout.split; x++)
                layout.split = xenos::Tiled2D(x, y, pitch, 2) / 4 == layout.Offset(x, y);
        return layout;
    }
}
