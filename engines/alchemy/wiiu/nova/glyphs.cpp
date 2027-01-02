// The button pictures both games have beside their fonts' (games/*/<id>/glyphs.cpp), redrawn for the device in use
// (runtime/host/atlas_glyphs.h): the pictures of their own that some screens use, stored upside down, and the prompts of the levels,
// which get textures of ours (prompts.cpp).
#include "alchemy/wiiu/nova/prompts.h"
#include <vector>

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    // The menus accept with the bottom button (menu_buttons.cpp): A is that one here.
    constexpr Cell Accept[] = { { Glyph::A, 5, 6, 83, 84 } };
    constexpr Cell Left[] = { { Glyph::X, 5, 6, 83, 84 } };
    constexpr Cell Top[] = { { Glyph::Y, 5, 6, 83, 84 } };

    constexpr wii::glyphs::Atlas Turbo[] = {
        { 0x3D2B39F7646005BBull, 88, 88, Accept, false, true }, // Turbo_A1
        { 0xA009C0C054CAB1ABull, 88, 88, Left, false, true }, // Turbo_Y1
        { 0xBDE1694BE4119658ull, 88, 88, Top, false, true }, // Turbo_X1
    };
}

void nova::RegisterGlyphs(std::span<const wii::glyphs::Atlas> fonts)
{
    static std::vector<wii::glyphs::Atlas> all;
    all.assign(fonts.begin(), fonts.end());
    all.insert(all.end(), std::begin(Turbo), std::end(Turbo));
    for (size_t i = 0; i < std::size(PromptPictures); i++)
    {
        const PromptPicture& picture = PromptPictures[i];
        const std::vector<uint32_t> texels(size_t(picture.width) * picture.height, PromptTexel(i));
        all.push_back({
            .hash = wii::glyphs::Hash(reinterpret_cast<const uint8_t*>(texels.data()), texels.size() * 4),
            .width = picture.width,
            .height = picture.height,
            .cells = { &picture.cell, 1 },
            .over = true,
        });
    }
    wii::glyphs::Register(all);
}
