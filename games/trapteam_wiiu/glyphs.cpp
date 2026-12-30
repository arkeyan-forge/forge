// The pictures of buttons, redrawn for the device in use (runtime/wii/glyphs.h). Each cell is the box of a picture and
// names the pad button at the same place: the console's B is the bottom button, A the right one, Y the left one, X the top
// one. The font's pictures have their colours in a page of their own, and
// their coverage under the letters, in red (green is the letters' outline, blue their shadow). The Wii
// Remote's and the Classic Controller's pictures stay the game's: neither is ever plugged in.
#include "wii/glyphs.h"
#include "wiiu/guest.h"
#include <algorithm>
#include <array>

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr auto Colours = std::to_array<Cell>({
        { Glyph::A, 2, 1, 79, 78 },
        { Glyph::X, 88, 2, 166, 79 },
        { Glyph::B, 176, 1, 254, 79 },
        { Glyph::Y, 263, 2, 341, 79 },
        { Glyph::LeftStickIcon, 669, 1, 747, 79 },
        { Glyph::RightStickIcon, 759, 1, 837, 79 },
        { Glyph::Start, 850, 1, 927, 79 },
        { Glyph::RightTrigger, 1, 85, 87, 160 },
        { Glyph::LeftTrigger, 95, 85, 182, 160 },
        { Glyph::Back, 190, 85, 267, 162 },
        { Glyph::RightBumper, 591, 108, 677, 147 },
        { Glyph::LeftBumper, 683, 109, 769, 148 },
        { Glyph::RightBumper, 84, 188, 170, 229 },
        { Glyph::LeftBumper, 174, 189, 260, 229 },
        { Glyph::RightTrigger, 264, 170, 319, 246 },
        { Glyph::LeftTrigger, 324, 170, 379, 246 },
        { Glyph::RightTrigger, 384, 174, 461, 241 },
        { Glyph::LeftTrigger, 468, 174, 545, 241 },
        { Glyph::RightBumper, 550, 190, 634, 230 },
        { Glyph::LeftBumper, 640, 191, 724, 231 },
    });
    constexpr uint16_t CoverageRow = 610; // the pictures' coverage, in the letters' page
    constexpr auto Coverage = [] {
        auto cells = Colours;
        for (Cell& cell : cells)
            cell.y0 += CoverageRow, cell.y1 += CoverageRow;
        return cells;
    }();

    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x254524F7EA757073ull, 1024, 252, Colours },
        { 0x5B262E4788BD06AEull, 1024, 862, Coverage, true, false, false, 0, 0x000000FF },
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);

    // Where a pad's table has the characters of its pictures (u16 each): the texts' own, [ ] { } < > ` & and \, in that order.
    constexpr uint32_t Accept = 8, Back = 10;
}

// (sprite) -> the table of the pad in use, 0 for the Wii Remote. Its "accept" is the picture of A and its "back" that of
// B; the menus take the opposite here (menu_buttons.cpp): the two change places, once in each table.
WIIU_ORIGINAL(
    __getConvertButtons__9tfbSpriteFPCQ2_9tfbSprite13tfbSpriteInfo_static_in_CworktfbenginemaintempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf);
WIIU_HOOK(
    __getConvertButtons__9tfbSpriteFPCQ2_9tfbSprite13tfbSpriteInfo_static_in_CworktfbenginemaintempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf)
{
    static std::array<uint32_t, 3> swapped{};
    WIIU_CALL_ORIGINAL(
        __getConvertButtons__9tfbSpriteFPCQ2_9tfbSprite13tfbSpriteInfo_static_in_CworktfbenginemaintempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf);
    const uint32_t table = ctx.r3.u32;
    const auto slot = std::ranges::find(swapped, 0u);
    if (table == 0 || slot == swapped.end() || std::ranges::count(swapped, table) != 0)
        return;
    *slot = table;
    const auto accept = g_memory.Read<uint16_t>(table + Accept);
    g_memory.Write<uint16_t>(table + Accept, g_memory.Read<uint16_t>(table + Back));
    g_memory.Write<uint16_t>(table + Back, accept);
}
