// The pictures of buttons in the game's two fonts, redrawn for the device in use (runtime/host/atlas_glyphs.h). Each cell is the
// box of a picture and names the pad button at the same place: the console's B is the bottom button, A the right one, Y the
// left one, X the top one. The game's own character map (_guiSystemData of CGuiManager) says which character is which button.
// The Wii Remote's and the Classic Controller's pictures stay the game's.
#include "alchemy/wiiu/nova/prompts.h"

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr Cell Body[] = {
        { Glyph::A, 359, 46, 396, 83 },
        { Glyph::B, 134, 46, 171, 83 },
        { Glyph::Y, 177, 46, 214, 83 },
        { Glyph::X, 220, 46, 257, 83 },
        { Glyph::LeftBumper, 190, 95, 255, 124 },
        { Glyph::RightBumper, 101, 95, 166, 124 },
        { Glyph::LeftTrigger, 258, 149, 301, 189 },
        { Glyph::RightTrigger, 198, 149, 241, 189 },
        { Glyph::LeftStickIcon, 264, 47, 303, 81 },
        { Glyph::RightStickIcon, 311, 47, 349, 81 },
        // The Pro Controller's.
        { Glyph::LeftBumper, 409, 51, 475, 79 },
        { Glyph::RightBumper, 12, 96, 77, 123 },
        { Glyph::LeftTrigger, 314, 144, 349, 201 },
        { Glyph::RightTrigger, 360, 144, 395, 201 },
    };

    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x2ACAA89C3519CBB1ull, 512, 205, Body },
        { 0x05B7518E1D292437ull, 256, 494, nova::InfoButtons },
    };

    const bool g_registered = (nova::RegisterGlyphs(Atlases), true);
}
