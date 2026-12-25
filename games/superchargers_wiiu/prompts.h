#pragma once

// The pictures of the prompts that float in the levels (prompts.cpp): textures of ours, white as the prompts' buttons, whose
// cell glyphs.cpp has redrawn for the device in use.
#include "host/glyphs.h"
#include <cstddef>
#include <cstdint>

namespace superchargers
{
    // The size is one no texture of the game has: the cache looks closer at each texture of a listed size. A multiple of 64
    // wide: rows without padding.
    struct PromptPicture
    {
        glyphs::Cell cell;
        uint16_t width, height;
    };
    // The pad button at the same place: the console's A is the right one, B the bottom one, X the top one, Y the left one.
    inline constexpr PromptPicture PromptPictures[] = {
        { { glyphs::Glyph::B, 20, 20, 171, 171 }, 192, 192 },
        { { glyphs::Glyph::A, 20, 20, 171, 171 }, 192, 192 },
        { { glyphs::Glyph::Y, 20, 20, 171, 171 }, 192, 192 },
        { { glyphs::Glyph::X, 20, 20, 171, 171 }, 192, 192 },
        { { glyphs::Glyph::RightBumper, 6, 12, 85, 91 }, 256, 104 }, // R
        { { glyphs::Glyph::RightBumper, 24, 10, 105, 91 }, 256, 100 },  // the Pro Controller's
        { { glyphs::Glyph::LeftTrigger, 40, 24, 151, 135 }, 192, 160 }, // ZL
        { { glyphs::Glyph::LeftTrigger, 10, 80, 117, 187 }, 128, 236 }, // the Pro Controller's
    };

    // The texel (R, G, B, A bytes) every picture holds in guest memory: white but for a trace of blue that tells them apart.
    constexpr uint32_t PromptTexel(size_t picture) { return 0xFFFFFFFFu - (uint32_t(picture + 1) << 16); }
}
