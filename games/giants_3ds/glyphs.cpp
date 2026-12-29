#include "../ssa_3ds/font_glyphs.h"

namespace
{
    constexpr wii::glyphs::Atlas Atlases[] = {
        { .hash = 0x7BD2ADD44D230D46ull, .width = 256, .height = 128, .cells = font_glyphs::Small, .flipped = true },
        font_glyphs::NextButton,
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);
}
