#pragma once

// The buttons in the two pages of the font Giants and Swap Force share (runtime/wii/glyphs.h), stored upside down. Each
// cell names the pad button at the same place: the console's A is the right one, B the bottom one, X the top one, Y the
// left one.
#include "wii/glyphs.h"

namespace font_glyphs
{
    using glyphs::Cell;
    using glyphs::Glyph;

    inline constexpr Cell Small[] = {
        { Glyph::Y, 1, 27, 11, 37 },
        { Glyph::X, 16, 27, 26, 37 },
        { Glyph::B, 31, 27, 41, 37 },
        { Glyph::A, 46, 27, 56, 37 },
        { Glyph::LeftBumper, 61, 26, 76, 37 },
        { Glyph::RightBumper, 79, 26, 94, 37 },
    };
    inline constexpr wii::glyphs::Atlas SmallPage = {
        .hash = 0x7BD2ADD44D230D46ull, .width = 256, .height = 128, .cells = Small, .flipped = true
    };
}
