// The pictures of buttons in the game's two fonts, redrawn for the device in use (runtime/wii/glyphs.h). Each cell is the
// box of a picture and names the pad button at the same place: the console's B is the bottom button, A the right one, Y the
// left one, X the top one. The game's own character map (_guiSystemData of CGuiManager) says which character is which button.
// The menus' books and the vehicles' display have a picture of their own per button, stored upside down. The prompts of the
// levels get textures of ours (prompts.cpp).
// The Wii Remote's and the Classic Controller's pictures stay the game's.
#include "prompts.h"
#include "wii/glyphs.h"
#include <algorithm>
#include <array>
#include <vector>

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
    constexpr Cell Info[] = {
        { Glyph::A, 102, 50, 144, 92 },
        { Glyph::B, 149, 50, 191, 92 },
        { Glyph::Y, 200, 49, 242, 91 },
        { Glyph::X, 2, 97, 44, 139 },
        { Glyph::LeftBumper, 67, 253, 141, 287 },
        { Glyph::RightBumper, 168, 253, 242, 287 },
        { Glyph::LeftTrigger, 133, 368, 182, 414 },
        { Glyph::RightTrigger, 10, 431, 59, 476 },
        { Glyph::LeftStickIcon, 3, 309, 47, 349 },
        { Glyph::RightStickIcon, 54, 309, 99, 349 },
        // The Pro Controller's.
        { Glyph::LeftBumper, 11, 53, 86, 85 },
        { Glyph::RightBumper, 122, 7, 197, 39 },
        { Glyph::LeftTrigger, 136, 426, 177, 490 },
        { Glyph::RightTrigger, 185, 426, 226, 490 },
    };

    // The menus accept with the bottom button (menu_buttons.cpp): A is that one here.
    constexpr Cell Accept[] = { { Glyph::A, 5, 6, 83, 84 } };
    constexpr Cell Left[] = { { Glyph::X, 5, 6, 83, 84 } };
    constexpr Cell Top[] = { { Glyph::Y, 5, 6, 83, 84 } };

    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x2ACAA89C3519CBB1ull, 512, 205, Body },
        { 0x05B7518E1D292437ull, 256, 494, Info },
        { 0x3D2B39F7646005BBull, 88, 88, Accept, false, true }, // Turbo_A1
        { 0xA009C0C054CAB1ABull, 88, 88, Left, false, true }, // Turbo_Y1
        { 0xBDE1694BE4119658ull, 88, 88, Top, false, true }, // Turbo_X1
    };

    const bool g_registered = [] {
        using superchargers::PromptPictures;
        static std::array<wii::glyphs::Atlas, std::size(Atlases) + std::size(PromptPictures)> all;
        std::ranges::copy(Atlases, all.begin());
        for (size_t i = 0; i < std::size(PromptPictures); i++)
        {
            const superchargers::PromptPicture& picture = PromptPictures[i];
            const std::vector<uint32_t> texels(size_t(picture.width) * picture.height, superchargers::PromptTexel(i));
            all[std::size(Atlases) + i] = {
                .hash = wii::glyphs::Hash(reinterpret_cast<const uint8_t*>(texels.data()), texels.size() * 4),
                .width = picture.width,
                .height = picture.height,
                .cells = { &picture.cell, 1 },
                .over = true,
            };
        }
        wii::glyphs::Register(all);
        return true;
    }();
}
