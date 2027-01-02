// SuperChargers Racing's pictures of the Classic Controller's buttons (docs/runtime/wii/remotes.md, "Button glyphs"):
// two font pages of 1024x1024, each a colour texture (CMPR) and its coverage (I8) with the same layout. Each cell names
// the pad button that presses that Classic button (consoles/wii/remote.h): a South, b East, x North (Y), y West (X), L
// and R the triggers, ZL and ZR the shoulders, + Start, - Back. The remote's and the Nunchuk's buttons stay the game's.
// `true`: the page holds that picture on its side.
#include "host/atlas_glyphs.h"

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr Cell Large[] = {
        { Glyph::LeftTrigger, 35, 0, 84, 104, true },
        { Glyph::RightTrigger, 88, 0, 137, 104, true },
        { Glyph::LeftBumper, 142, 0, 191, 58, true },
        { Glyph::RightBumper, 196, 0, 245, 58, true },
        { Glyph::LeftTrigger, 0, 256, 49, 360, true },
        { Glyph::Back, 118, 256, 176, 315 },
        { Glyph::LeftBumper, 180, 256, 229, 312, true },
        { Glyph::LeftTrigger, 53, 321, 113, 382, true },
        { Glyph::Start, 117, 321, 175, 380 },
        { Glyph::RightTrigger, 0, 364, 49, 468, true },
        { Glyph::RightBumper, 179, 381, 228, 437, true },
        { Glyph::A, 117, 384, 175, 443 },
        { Glyph::RightTrigger, 53, 386, 113, 447, true },
        { Glyph::B, 133, 472, 191, 531 },
        { Glyph::Y, 146, 555, 204, 614 },
        { Glyph::X, 186, 618, 245, 676, true },
    };
    constexpr Cell Small[] = {
        { Glyph::LeftTrigger, 35, 0, 84, 104, true },
        { Glyph::RightBumper, 263, 0, 312, 58, true },
        { Glyph::LeftBumper, 226, 63, 275, 121, true },
        { Glyph::B, 163, 65, 221, 124 },
        { Glyph::RightTrigger, 98, 66, 159, 125 },
        { Glyph::Y, 186, 128, 244, 187 },
        { Glyph::Back, 124, 129, 182, 188 },
        { Glyph::LeftTrigger, 59, 133, 120, 192 },
        { Glyph::X, 227, 191, 285, 250 },
        { Glyph::LeftBumper, 59, 196, 108, 252, true },
        { Glyph::RightBumper, 112, 196, 161, 252, true },
        { Glyph::A, 170, 255, 228, 314 },
        { Glyph::RightTrigger, 0, 256, 49, 360, true },
        { Glyph::Start, 154, 337, 212, 396 },
        { Glyph::LeftTrigger, 0, 364, 49, 468, true },
        { Glyph::RightTrigger, 0, 472, 49, 576, true },
    };

    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x9A45DE84145E2705ull, 1024, 1024, Large, false },
        { 0x95EB71849FE32957ull, 1024, 1024, Large, true },
        { 0x9B172EAE9A8D1B0Aull, 1024, 1024, Small, false },
        { 0xDD66145FC090C770ull, 1024, 1024, Small, true },
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);
}
