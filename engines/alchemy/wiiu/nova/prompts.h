#pragma once

// The pictures of the prompts that float in the levels (prompts.cpp): textures of ours, white as the prompts' buttons, whose
// cell glyphs.cpp has redrawn for the device in use.
#include "host/glyphs.h"
#include "host/atlas_glyphs.h"
#include <cstddef>
#include <cstdint>
#include <span>

namespace nova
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

    // The page of buttons of the small font (Info), which both games lay out alike.
    inline constexpr glyphs::Cell InfoButtons[] = {
        { glyphs::Glyph::A, 102, 50, 144, 92 },
        { glyphs::Glyph::B, 149, 50, 191, 92 },
        { glyphs::Glyph::Y, 200, 49, 242, 91 },
        { glyphs::Glyph::X, 2, 97, 44, 139 },
        { glyphs::Glyph::LeftBumper, 67, 253, 141, 287 },
        { glyphs::Glyph::RightBumper, 168, 253, 242, 287 },
        { glyphs::Glyph::LeftTrigger, 133, 368, 182, 414 },
        { glyphs::Glyph::RightTrigger, 10, 431, 59, 476 },
        { glyphs::Glyph::LeftStickIcon, 3, 309, 47, 349 },
        { glyphs::Glyph::RightStickIcon, 54, 309, 99, 349 },
        // The Pro Controller's.
        { glyphs::Glyph::LeftBumper, 11, 53, 86, 85 },
        { glyphs::Glyph::RightBumper, 122, 7, 197, 39 },
        { glyphs::Glyph::LeftTrigger, 136, 426, 177, 490 },
        { glyphs::Glyph::RightTrigger, 185, 426, 226, 490 },
        { glyphs::Glyph::Back, 203, 146, 244, 188 },
    };

    // A game's own atlases (its fonts), with the pictures the two games share.
    void RegisterGlyphs(std::span<const wii::glyphs::Atlas> fonts);
}
