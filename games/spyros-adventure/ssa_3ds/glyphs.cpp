#include "3ds/font_glyphs.h"

namespace
{
    constexpr wii::glyphs::Atlas Atlases[] = {
        { .hash = 0x0985C0F1A303E64Dull, .width = 256, .height = 128, .cells = font_glyphs::Small, .flipped = true },
        font_glyphs::NextButton,
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);
}
