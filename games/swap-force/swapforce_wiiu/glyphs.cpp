// The pictures of buttons in the game's two fonts, redrawn for the device in use (runtime/host/atlas_glyphs.h). Each cell is the
// box of a picture and names the pad button at the same place: the console's B is the bottom button, A the right one, Y the
// left one, X the top one. The Wii Remote's and the Classic Controller's round buttons stay the game's.
#include "alchemy/wiiu/nova/prompts.h"

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr Cell Body[] = {
        { Glyph::A, 89, 89, 128, 127 },
        { Glyph::B, 131, 89, 170, 127 },
        { Glyph::X, 1, 133, 40, 171 },
        { Glyph::Y, 174, 89, 213, 127 },
        { Glyph::LeftStickIcon, 46, 133, 87, 170 },
        { Glyph::RightStickIcon, 92, 133, 133, 170 },
        { Glyph::LeftBumper, 147, 136, 215, 168 },
        { Glyph::RightBumper, 10, 181, 78, 212 },
        { Glyph::LeftTrigger, 173, 275, 219, 318 },
        { Glyph::RightTrigger, 8, 333, 53, 376 },
        // The Pro Controller's.
        { Glyph::LeftBumper, 100, 182, 167, 212 },
        { Glyph::RightBumper, 11, 227, 78, 257 },
        { Glyph::LeftTrigger, 64, 329, 101, 387 },
    };
    constexpr Cell Info[] = {
        { Glyph::A, 312, 2, 357, 46 },
        { Glyph::B, 359, 2, 405, 46 },
        { Glyph::X, 456, 1, 501, 46 },
        { Glyph::Y, 410, 1, 454, 46 },
        { Glyph::LeftStickIcon, 362, 56, 410, 100 },
        { Glyph::RightStickIcon, 413, 56, 461, 100 },
        { Glyph::LeftBumper, 170, 56, 247, 92 },
        { Glyph::RightBumper, 271, 57, 348, 93 },
        { Glyph::LeftTrigger, 726, 56, 778, 104 },
        { Glyph::RightTrigger, 796, 56, 849, 105 },
        // The Pro Controller's.
        { Glyph::LeftBumper, 517, 6, 594, 41 },
        { Glyph::RightBumper, 617, 6, 695, 41 },
        { Glyph::LeftTrigger, 923, 51, 966, 118 },
        { Glyph::RightTrigger, 971, 51, 1015, 118 },
    };

    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x1957512F2BFC71BDull, 256, 390, Body },
        { 0xC7D0540714E4314Full, 1024, 120, Info },
    };

    const bool g_registered = (nova::RegisterGlyphs(Atlases), true);
}
