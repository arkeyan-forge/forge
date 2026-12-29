#include "../giants_3ds/font_glyphs.h"

namespace
{
    constexpr wii::glyphs::Atlas Atlases[] = { font_glyphs::SmallPage };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);
}
