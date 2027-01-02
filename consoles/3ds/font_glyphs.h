#pragma once

// The buttons in the font Spyro's Adventure, Giants and Swap Force share (runtime/host/atlas_glyphs.h), stored upside down.
// Each cell names the pad button at the same place: the console's A is the right one, B the bottom one, X the top one, Y
// the left one.
#include "host/atlas_glyphs.h"

namespace font_glyphs
{
    using glyphs::Cell;
    using glyphs::Glyph;

    // The font's small page, 256x128, one of its own in each game.
    inline constexpr Cell Small[] = {
        { Glyph::Y, 1, 27, 11, 37 },
        { Glyph::X, 16, 27, 26, 37 },
        { Glyph::B, 31, 27, 41, 37 },
        { Glyph::A, 46, 27, 56, 37 },
        { Glyph::LeftBumper, 61, 26, 76, 37 },
        { Glyph::RightBumper, 79, 26, 94, 37 },
    };
    // The dialogues' "press A to go on".
    inline constexpr Cell Next[] = { { Glyph::B, 2, 12, 18, 29 } };
    inline constexpr wii::glyphs::Atlas NextButton = {
        .hash = 0x2AF194028B83BD25ull, .width = 32, .height = 32, .cells = Next, .flipped = true
    };
}
