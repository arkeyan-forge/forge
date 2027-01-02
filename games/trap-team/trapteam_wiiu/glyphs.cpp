// The pictures of buttons, redrawn for the device in use (runtime/host/atlas_glyphs.h). Each cell is the box of a picture and
// names the pad button at the same place: the console's B is the bottom button, A the right one, Y the left one, X the top
// one. The font's pictures have their colours in a page of their own, and their coverage under the letters. The title and
// the prompts over a level's objects have pictures of their own, stored upside down. The Wii Remote's and the Classic
// Controller's pictures stay the game's: neither is ever plugged in.
#include "host/atlas_glyphs.h"
#include "wiiu/guest.h"
#include <array>
#include <span>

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

    // The title's "press A" is the menus' accept (menu_buttons.cpp): the bottom button here.
    constexpr Cell Start[] = { { Glyph::A, 6, 5, 58, 57 } };
    // A prompt is 14 pictures: a ring grows around the button, which stays in its box.
    constexpr uint32_t PromptSide = 85;
    constexpr Cell PromptA[] = { { Glyph::A, 15, 14, 70, 70 } };
    constexpr Cell PromptY[] = { { Glyph::X, 15, 14, 70, 70 } };
    constexpr Cell PromptTrigger[] = { { Glyph::RightTrigger, 16, 19, 65, 66 } };
    constexpr Cell PromptProTrigger[] = { { Glyph::RightTrigger, 25, 13, 63, 71 } };
    constexpr Cell PromptClassicTrigger[] = { { Glyph::RightTrigger, 16, 22, 65, 65 } };

    // The card over a chest or a cannon, with the letters of its trigger.
    constexpr Cell Card[] = { { Glyph::RightTrigger, 40, 66, 89, 115 } };

    constexpr wii::glyphs::Atlas Prompt(uint64_t hash, std::span<const Cell> cell)
    {
        return { hash, PromptSide, PromptSide, cell, false, true };
    }

    constexpr wii::glyphs::Atlas Atlases[] = {
        { 0x254524F7EA757073ull, 1024, 252, Colours },
        { 0x5B262E4788BD06AEull, 1024, 862, Coverage, true, false, false, 0, 0x000000FF },
        { 0x109210FE96E9C38Bull, 64, 64, Start, false, true },
        { .hash = 0x6407C701FB087F40ull, .width = 128, .height = 128, .cells = Card, .over = true, .card = true },
        Prompt(0x69131411DF22FBC6ull, PromptA),
        Prompt(0x32362C23B2460FD5ull, PromptA),
        Prompt(0xE5AC3A9A748C4E62ull, PromptA),
        Prompt(0x315CB828409F325Cull, PromptA),
        Prompt(0x16704E86421B74A1ull, PromptA),
        Prompt(0x1DB8906D17F36F2Full, PromptA),
        Prompt(0xE8750789273F99A4ull, PromptA),
        Prompt(0x0CBF5E0BF6458777ull, PromptA),
        Prompt(0xE9A77FCD710C54B0ull, PromptA),
        Prompt(0x6C50CD84927887C6ull, PromptA),
        Prompt(0xD71CF6B1EC91E31Eull, PromptA),
        Prompt(0x4576A15697182FEEull, PromptA),
        Prompt(0x10C8F446E9C0BE6Aull, PromptA),
        Prompt(0xCE07414699C52CC7ull, PromptA),
        Prompt(0x512E05B9E41706B6ull, PromptY),
        Prompt(0xFD9E2EEEC2CD21EBull, PromptY),
        Prompt(0x2C0B4CDB08DA4875ull, PromptY),
        Prompt(0x35FF30F9017976CDull, PromptY),
        Prompt(0x1411D2805AE3F308ull, PromptY),
        Prompt(0xB07E784BF9DB4A94ull, PromptY),
        Prompt(0xE157194F574FFA94ull, PromptY),
        Prompt(0xABBD2B91987BEAE7ull, PromptY),
        Prompt(0x836605A913F86E14ull, PromptY),
        Prompt(0x967CC96E4BD40A11ull, PromptY),
        Prompt(0xEDE62CA7170E191Eull, PromptY),
        Prompt(0x38A634EE3CC84806ull, PromptY),
        Prompt(0xC2BA67676962A46Bull, PromptY),
        Prompt(0x61C90192BA8B21E5ull, PromptY),
        Prompt(0x450DDA60D3D9577Dull, PromptTrigger),
        Prompt(0xC25720CCE200DAEBull, PromptTrigger),
        Prompt(0x3E32981DEBF09142ull, PromptTrigger),
        Prompt(0x5210821343750634ull, PromptTrigger),
        Prompt(0xE1ADD5F323132150ull, PromptTrigger),
        Prompt(0xC736C02E3D699016ull, PromptTrigger),
        Prompt(0x9794D78390A469AAull, PromptTrigger),
        Prompt(0xF2DA4E7F0AB88866ull, PromptTrigger),
        Prompt(0x1BF1E473E5FB35F9ull, PromptTrigger),
        Prompt(0x67149C569280045Full, PromptTrigger),
        Prompt(0xD61C58C7F67D2012ull, PromptTrigger),
        Prompt(0xEAB13A3EEE0143D0ull, PromptTrigger),
        Prompt(0xDB350534418A4824ull, PromptTrigger),
        Prompt(0xDD43BC66DCB055F4ull, PromptTrigger),
        Prompt(0xC00A43448E2C1611ull, PromptProTrigger),
        Prompt(0x2713ED6C66D7C8CCull, PromptProTrigger),
        Prompt(0xC21C0A4C8B2E7C8Full, PromptProTrigger),
        Prompt(0xEAA6D8D98AE72436ull, PromptProTrigger),
        Prompt(0x41CF06DC55EFD702ull, PromptProTrigger),
        Prompt(0xE5AFB32BAFB48265ull, PromptProTrigger),
        Prompt(0xF4339B5D3198C3A9ull, PromptProTrigger),
        Prompt(0x8A3E207FB8F6E34Aull, PromptProTrigger),
        Prompt(0x3E6FAE4B41298EE6ull, PromptProTrigger),
        Prompt(0x6ECFC601B3D6DBCBull, PromptProTrigger),
        Prompt(0x129F45DF4A36122Cull, PromptProTrigger),
        Prompt(0x25BEA7AA867AFB73ull, PromptProTrigger),
        Prompt(0x696C3BE446293CE5ull, PromptProTrigger),
        Prompt(0x718A9B2060C82EEDull, PromptProTrigger),
        Prompt(0xA16E2D25DFC49DADull, PromptClassicTrigger),
        Prompt(0xAE3843A56F97B932ull, PromptClassicTrigger),
        Prompt(0x3DF23F30CEE85055ull, PromptClassicTrigger),
        Prompt(0x76C2373702B10543ull, PromptClassicTrigger),
        Prompt(0x6A42E8B77E963C4Bull, PromptClassicTrigger),
        Prompt(0x80BCEA8AA8B8910Full, PromptClassicTrigger),
        Prompt(0x2C032C365A40A0CDull, PromptClassicTrigger),
        Prompt(0xDFAAC9D921B8EC19ull, PromptClassicTrigger),
        Prompt(0x95AE9E564B1C8E32ull, PromptClassicTrigger),
        Prompt(0xF8005B0FAA887505ull, PromptClassicTrigger),
        Prompt(0xEB24A13734001083ull, PromptClassicTrigger),
        Prompt(0xE9DC6F4BC4C040CBull, PromptClassicTrigger),
        Prompt(0x475081CB459D49A3ull, PromptClassicTrigger),
        Prompt(0x703A7FA49BA11453ull, PromptClassicTrigger),
    };

    const bool g_registered = (wii::glyphs::Register(Atlases), true);

    // Where a pad's table has the characters of its pictures (u16 each): the texts' own, [ ] { } < > ` & and \, in that order.
    constexpr uint32_t Accept = 8, Back = 10;
}

// (sprite) -> the table of the pad in use, 0 for the GamePad and for none, whose texts stay as written. Here the Pro
// Controller's for all: the texts as written too. Its "accept" is the picture of A and its "back" that of B; the menus take
// the opposite (menu_buttons.cpp): the two change places.
WIIU_HOOK(
    __getConvertButtons__9tfbSpriteFPCQ2_9tfbSprite13tfbSpriteInfo_static_in_CworktfbenginemaintempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf)
{
    static const uint32_t table = [] {
        const uint32_t pro =
            wiiu::SymbolAddress("__cafeConvertWiiUPro__9tfbSprite_static_in_"
                                "CworktfbenginemaintempcafeghsfingoldtfbSpriteImpltfbSpriteImplMetaSourcecpp0_inf");
        const auto accept = g_memory.Read<uint16_t>(pro + Accept);
        g_memory.Write<uint16_t>(pro + Accept, g_memory.Read<uint16_t>(pro + Back));
        g_memory.Write<uint16_t>(pro + Back, accept);
        return pro;
    }();
    ctx.r3.u64 = table;
}
