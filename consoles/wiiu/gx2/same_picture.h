#pragma once

// Whether the GamePad shows the television's picture again. A game may draw it a second time, in a target of its own, so
// the targets do not tell: both are drawn small, side by side, and read back (display.cpp).
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace wiiu::gx2
{
    class SamePicture
    {
    public:
        static constexpr uint32_t Width = 32, Height = 18; // each picture's, the television's on the left
        static constexpr size_t Pixels = size_t(Width) * 2 * Height;

        // RGBA8 pixels; anything else than such a pair is left out. A change counts once it lasted: a fade or a cut
        // reaches the two screens a few frames apart.
        void Read(std::span<const uint32_t> pixels)
        {
            if (pixels.size() != Pixels)
                return;
            uint64_t total = 0;
            for (size_t y = 0; y < Height; y++)
                for (size_t x = 0; x < Width; x++)
                {
                    const uint32_t tv = pixels[y * Width * 2 + x], pad = pixels[y * Width * 2 + Width + x];
                    for (uint32_t shift = 0; shift < 24; shift += 8)
                        total += uint64_t(std::abs(int((tv >> shift) & 0xFF) - int((pad >> shift) & 0xFF)));
                }
            const bool same = total < uint64_t(Limit) * Width * Height * 3;
            m_changed = same != m_same ? m_changed + 1 : 0;
            if (m_changed >= Lasting)
            {
                m_same = same;
                m_changed = 0;
            }
        }
        bool Same() const { return m_same; }

    private:
        // The mean difference of a channel, out of 255: under 5 for one picture at two sizes, over 100 for a page.
        static constexpr uint32_t Limit = 16, Lasting = 8;
        bool m_same = true;
        uint32_t m_changed = 0;
    };
}
