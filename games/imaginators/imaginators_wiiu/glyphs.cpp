// The pictures of buttons in the game's two fonts, redrawn for the device in use (runtime/host/atlas_glyphs.h). Each cell is the
// box of a picture and names the pad button at the same place: the console's B is the bottom button, A the right one, Y the
// left one, X the top one. The Wii Remote's and the Classic Controller's pictures stay the game's.
#include "alchemy/wiiu/nova/prompts.h"

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr Cell Body[] = {
        { Glyph::A, 402, 47, 439, 83 },
        { Glyph::B, 178, 47, 215, 83 },
        { Glyph::Y, 221, 47, 258, 83 },
        { Glyph::X, 263, 47, 300, 83 },
        { Glyph::LeftBumper, 323, 94, 389, 124 },
        { Glyph::RightBumper, 234, 94, 300, 123 },
        { Glyph::LeftTrigger, 301, 143, 345, 184 },
        { Glyph::RightTrigger, 241, 143, 284, 184 },
        { Glyph::LeftStickIcon, 308, 47, 347, 82 },
        { Glyph::RightStickIcon, 354, 47, 393, 82 },
        // The Pro Controller's.
        { Glyph::LeftBumper, 55, 95, 120, 123 },
        { Glyph::RightBumper, 145, 95, 210, 123 },
        { Glyph::LeftTrigger, 362, 151, 389, 193 },
        { Glyph::RightTrigger, 407, 151, 434, 193 },
        { Glyph::Back, 91, 45, 128, 82 },
        { Glyph::Back, 134, 45, 171, 82 },
    };

    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x9F183ED162159F9Eull, 512, 199, Body },
        { 0x0A087029231233A4ull, 256, 494, nova::InfoButtons },
    };

    const bool g_registered = (nova::RegisterGlyphs(Atlases), true);
}
