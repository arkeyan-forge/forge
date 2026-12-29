#include "font_glyphs.h"

namespace
{
    // The dialogues' "press A to go on".
    constexpr glyphs::Cell Next[] = { { glyphs::Glyph::B, 2, 12, 18, 29 } };

    constexpr wii::glyphs::Atlas Atlases[] = {
        font_glyphs::SmallPage,
        { .hash = 0x2AF194028B83BD25ull, .width = 32, .height = 32, .cells = Next, .flipped = true },
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);
}
