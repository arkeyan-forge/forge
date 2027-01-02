// The buttons in the two fonts' pages (runtime/host/atlas_glyphs.h), stored upside down, the round ones on their side. Each cell
// names the pad button at the same place: the console's A is the right one, B the bottom one, X the top one, Y the left
// one.
#include "host/atlas_glyphs.h"

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr Cell Text[] = {
        { Glyph::Y, 0, 440, 29, 469, true },
        { Glyph::X, 0, 409, 29, 438, true },
        { Glyph::A, 55, 442, 84, 471, true },
        { Glyph::B, 87, 443, 116, 472, true },
        { Glyph::LeftStickIcon, 119, 461, 149, 491 },
        { Glyph::LeftBumper, 0, 471, 52, 491 },
        { Glyph::RightBumper, 207, 492, 260, 511 },
        { Glyph::Start, 145, 493, 205, 511 },
        { Glyph::Back, 81, 493, 143, 511 },
    };
    constexpr Cell Titles[] = {
        { Glyph::Y, 133, 462, 162, 491, true },
        { Glyph::X, 164, 462, 193, 491, true },
        { Glyph::A, 0, 427, 29, 456, true },
        { Glyph::B, 208, 460, 237, 489, true },
        { Glyph::LeftStickIcon, 316, 482, 346, 511 },
        { Glyph::LeftBumper, 262, 492, 314, 511 },
        { Glyph::RightBumper, 207, 492, 260, 511 },
        { Glyph::Start, 145, 493, 205, 511 },
        { Glyph::Back, 81, 493, 143, 511 },
    };

    constexpr wii::glyphs::Atlas Atlases[] = {
        { .hash = 0xE650E83981C89567ull, .width = 512, .height = 512, .cells = Text, .flipped = true },
        { .hash = 0xDD1AD129D37EFA00ull, .width = 512, .height = 512, .cells = Titles, .flipped = true },
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);
}
