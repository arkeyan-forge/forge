// The pictures of buttons, redrawn for the device in use (runtime/host/atlas_glyphs.h). Each cell is the box of a picture and
// names the pad button at the same place: the console's B is the bottom button, A the right one, Y the left one, X the top
// one. The font holds the GamePad's row; the title and the prompts over a level's objects have a picture of their own,
// stored upside down. The Wii Remote's and the Classic Controller's pictures stay the game's: neither is ever plugged in.
#include "host/atlas_glyphs.h"
#include "wiiu/guest.h"

namespace
{
    using glyphs::Cell;
    using glyphs::Glyph;

    constexpr Cell Font[] = {
        { Glyph::Y, 7, 835, 75, 902 },
        { Glyph::X, 82, 835, 148, 902 },
        { Glyph::A, 154, 835, 221, 902 },
        { Glyph::LeftStickIcon, 226, 835, 298, 902 },
        { Glyph::RightStickIcon, 302, 835, 374, 902 },
        { Glyph::B, 380, 838, 447, 905 },
    };
    // The title's "press A" is the menus' accept (menu_buttons.cpp): the bottom button here.
    constexpr Cell Start[] = { { Glyph::A, 2, 1, 126, 125 } };
    constexpr Cell Use[] = { { Glyph::Y, 5, 5, 122, 121 } };
    constexpr Cell Talk[] = { { Glyph::Y, 0, 0, 127, 127 } }; // on a disc of the level: opaque

    // The settings' page of the buttons: the GamePad's column and the Classic Controller's, whose letters are the same.
    constexpr Cell Page[] = {
        { Glyph::Back, 679, 106, 707, 133 },
        { Glyph::Start, 679, 155, 707, 182 },
        { Glyph::X, 635, 203, 663, 231 },
        { Glyph::X, 679, 203, 707, 231 },
        { Glyph::Y, 635, 253, 663, 281 },
        { Glyph::Y, 679, 253, 707, 281 },
        { Glyph::A, 635, 301, 663, 329 },
        { Glyph::A, 679, 301, 707, 329 },
        { Glyph::B, 635, 351, 663, 378 },
        { Glyph::B, 679, 351, 707, 378 },
        { Glyph::LeftStickIcon, 633, 402, 664, 434 },
        { Glyph::LeftStickIcon, 678, 402, 710, 434 },
    };

    constexpr wii::glyphs::Atlas Atlases[] = {
        // Its rows: an added language has other letters around the same buttons (docs/tools/disc_languages.md).
        { 0x5B5B98A1769DF954ull, 1024, 1024, Font, false, false, false, 0xDBEAC521E386AD2Full },
        { 0xD136EFDF7E2C5582ull, 128, 128, Start, false, true },
        { 0xB131CD94810C98ADull, 128, 128, Use, false, true },
        { 0x0FC5D2624863014Bull, 128, 128, Talk, false, true, true },
        { 0xA0B652A4D6BE0B85ull, 1081, 600, Page, false, true, true },
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);

    // Where a pad's table has the characters of its pictures (u16 each): the texts' own, [ ] { } < > ` & and \, in that order.
    constexpr uint32_t Accept = 8, Back = 10;
}

// (sprite) -> the table of the pad in use, 0 for the Wii Remote. Its "accept" is the picture of A and its "back" that of B; the
// menus take the opposite here (menu_buttons.cpp): the two change places.
WIIU_ORIGINAL(
    __getConvertButtons__9tfbSpriteFPCQ2_9tfbSprite13tfbSpriteInfo_static_in_CWorkProjectstfbenginebranchesjapanesetempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf);
WIIU_HOOK(
    __getConvertButtons__9tfbSpriteFPCQ2_9tfbSprite13tfbSpriteInfo_static_in_CWorkProjectstfbenginebranchesjapanesetempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf)
{
    WIIU_CALL_ORIGINAL(
        __getConvertButtons__9tfbSpriteFPCQ2_9tfbSprite13tfbSpriteInfo_static_in_CWorkProjectstfbenginebranchesjapanesetempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf);
    const uint32_t table = ctx.r3.u32;
    if (table == 0)
        return;
    const auto accept = g_memory.Read<uint16_t>(table + Accept), back = g_memory.Read<uint16_t>(table + Back);
    if (accept > back) // as the game has them: A's character comes after B's in both tables
    {
        g_memory.Write<uint16_t>(table + Accept, back);
        g_memory.Write<uint16_t>(table + Back, accept);
    }
}
