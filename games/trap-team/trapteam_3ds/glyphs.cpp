// The buttons in the font's two pages (runtime/host/atlas_glyphs.h), stored upside down. Each cell names the pad button at the
// same place: the console's A is the right one, B the bottom one, X the top one, Y the left one.
#include "host/atlas_glyphs.h"

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr Cell Small[] = {
        { Glyph::Y, 1, 27, 11, 37 },
        { Glyph::X, 16, 27, 26, 37 },
        { Glyph::B, 31, 27, 41, 37 },
        { Glyph::A, 46, 27, 56, 37 },
        { Glyph::RightBumper, 15, 11, 47, 22 },
        { Glyph::LeftBumper, 52, 11, 84, 22 },
    };
    constexpr Cell Large[] = {
        { Glyph::Y, 169, 8, 186, 25 },
        { Glyph::X, 190, 8, 207, 25 },
        { Glyph::B, 211, 8, 228, 25 },
        { Glyph::A, 232, 8, 249, 25 },
    };

    constexpr wii::glyphs::Atlas Atlases[] = {
        { .hash = 0x78CEBF3DDD010C00ull, .width = 256, .height = 128, .cells = Small, .flipped = true },
        { .hash = 0x22C3CAEE3D81BDC6ull, .width = 256, .height = 256, .cells = Large, .flipped = true },
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);
}
