// Giants' 100% save (games/giants/giants/complete_save.h): the bit order of the save's words, each chapter's "completed" flag,
// the layout check, and which of the game's save opens are a slot's.
#include "complete_save.h"
#include <cstdio>

namespace
{
    int g_checks, g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    using giants::SaveOpen;
    using giants::SaveParam;

    // A field of bits read from words as the game reads them (giants::SaveWord, SaveMask).
    uint32_t Field(const uint32_t* words, uint32_t bit, uint32_t bits)
    {
        uint32_t value = 0;
        for (uint32_t k = 0; k < bits; k++)
            value |= ((words[giants::SaveWord(bit + k)] & giants::SaveMask(bit + k)) != 0 ? 1u : 0u) << k;
        return value;
    }
}

int main()
{
    // A new game's header (Save_Header.xsg's first words): 'header - options sound vols' at bit 12, 8 bits, 3 fields,
    // each 100; 'header - slot complete pct' at bit 122, 8 bits: slot 1 at 0, slots 2 to 4 at -1 (no game).
    const uint32_t header[] = { 0x46464000, 0x38004746, 0, 0x00000000, 0x03FFFFFC };
    for (uint32_t i = 0; i < 3; i++)
        CHECK(Field(header, 12 + 8 * i, 8) == 100);
    CHECK(Field(header, 122, 8) == 0);
    for (uint32_t i = 1; i < 4; i++)
        CHECK(Field(header, 122 + 8 * i, 8) == 0xFF);
    // A story not beaten: 'header - options flags' (bit 36) field 3 clear.
    CHECK(Field(header, 36 + giants::StoryBeatenFlag, 1) == 0);

    // 'level flags' as this disc has it: 20 adventures of 12 bits from bit 3273; the first chapter's flag, then the
    // sixteenth's.
    const SaveParam flags{ 3273, 12, 20 };
    CHECK(giants::LevelCompletedBit(flags, 0) == 3273);
    CHECK(giants::SaveWord(3273) == 102 && giants::SaveMask(3273) == 1u << 9);
    CHECK(giants::LevelCompletedBit(flags, 15) == 3453);
    uint32_t slot[178] = {};
    for (uint32_t a = 0; a < giants::StoryChapters; a++)
        slot[giants::SaveWord(giants::LevelCompletedBit(flags, a))] |=
            giants::SaveMask(giants::LevelCompletedBit(flags, a));
    for (uint32_t a = 0; a < flags.fields; a++)
        CHECK(Field(slot, flags.bit + flags.bits * a, flags.bits) == (a < giants::StoryChapters ? 1u : 0u));

    // The layout check: this disc's, then fields, words or flags that do not fit.
    const SaveParam options{ 36, 1, 4 };
    CHECK(giants::SaveLayoutKnown(flags, 20, 178, options, 9));
    CHECK(!giants::SaveLayoutKnown(flags, 19, 178, options, 9));
    CHECK(!giants::SaveLayoutKnown(flags, 20, 108, options, 9));
    CHECK(!giants::SaveLayoutKnown({ 3273, 0, 20 }, 20, 178, options, 9));
    CHECK(!giants::SaveLayoutKnown(flags, 20, 178, { 36, 1, 3 }, 9));
    CHECK(!giants::SaveLayoutKnown(flags, 20, 178, { 36, 8, 4 }, 9));
    CHECK(!giants::SaveLayoutKnown(flags, 20, 178, { 300, 1, 4 }, 9));

    // A chapter's three stars ('Save - Get Adventure Stars'): its first eleven flags, the twelfth left alone.
    uint32_t stars[178] = {};
    giants::SetFieldBits(stars, giants::FieldBit(flags, 4), giants::ChapterStarFlags);
    CHECK(Field(stars, giants::FieldBit(flags, 4), flags.bits) == 0x7FF);
    CHECK(Field(stars, giants::FieldBit(flags, 3), flags.bits) == 0 &&
          Field(stars, giants::FieldBit(flags, 5), flags.bits) == 0);
    // A field across two words: 'level flags - areas' (30 bits from bit 3593), adventure 1 from bit 3623.
    uint32_t areas[178] = {};
    giants::SetFieldBits(areas, giants::FieldBit({ 3593, 30, 20 }, 1), 30);
    CHECK(Field(areas, 3623, 30) == giants::AllBits(30) && Field(areas, 3593, 30) == 0 && Field(areas, 3653, 30) == 0);
    CHECK(giants::AllBits(1) == 1 && giants::AllBits(2) == 3 && giants::AllBits(32) == 0xFFFFFFFFu);

    // A field the action writes must be inside the save's words, 1 to 32 bits wide.
    CHECK(giants::FieldFits({ 3593, 30, 20 }, 178));
    CHECK(giants::FieldFits({ 5225, 1, 462 }, 178));
    CHECK(!giants::FieldFits({ 5225, 1, 472 }, 178) && giants::FieldFits({ 5225, 1, 471 }, 178));
    CHECK(!giants::FieldFits({ 242, 0, 93 }, 178));
    CHECK(!giants::FieldFits({ 242, 33, 1 }, 178));
    CHECK(!giants::FieldFits({ 242, 1, 0 }, 178));

    // The hats the action gives: every id but those with no name on the disc; an Upgrade-o-Tron slot is given
    // collected and installed.
    CHECK(giants::HatGiven(0) && giants::HatGiven(45) && giants::HatGiven(92));
    CHECK(!giants::HatGiven(46) && !giants::HatGiven(53) && !giants::HatGiven(75));
    CHECK(giants::SlotInstalled == 3);

    // An arena's three challenges written as its field's low bits: 7, the done value; the next field untouched.
    {
        uint32_t words[2] = {};
        giants::SetFieldBits(words, giants::FieldBit({ 10, 4, 8 }, 2), giants::ArenaChallenges);
        CHECK(words[0] == (7u << 18));
    }

    // A figure's field: its character's save offset plus its variant (Gnarly Tree Rex: 336 + 5); the placeholder
    // character of the lists is no figure.
    CHECK(giants::FigureField(336, 5) == 341 && giants::FigureField(0, 0) == 0);
    // The shared collection: a figure's variant word to its subtype (Series 2, LightCore Jet-Vac, Polar Whirlwind).
    // As the game marked them (2026-12-30).
    const giants::FigureToy plain{}, repose{ false, true }, lightcore{ true }, giant{ false, false, true };
    CHECK(giants::FigureSubtype(0x0000, plain) == "normal" && giants::FigureSubtype(0x1000, plain) == "normal");
    CHECK(giants::FigureSubtype(0x1801, repose) == "series 2");
    CHECK(giants::FigureSubtype(0x1206, lightcore) == "light core");
    CHECK(giants::FigureSubtype(0x1206, giant) == "normal"); // a Giant with no LightCore (Thumpback)
    CHECK(giants::FigureSubtype(0x2206, plain) == "special edition"); // a later LightCore
    CHECK(giants::FigureSubtype(0x2C02, repose) == "special edition"); // Springtime Trigger Happy
    CHECK(giants::FigureSubtype(0x1C02, giant) == "special edition");
    CHECK(
        giants::FigureSubtype(0x1C02, giants::FigureToy{ false, true, false, true }) == "legendary"); // Polar Whirlwind
    CHECK(giants::FigureSubtype(0x0402, plain) == "special edition"); // Dark Spyro
    for (const uint16_t variant : { 0x1403, 0x2403, 0x3405, 0x3008, 0x0C03, 0x3810 })
        CHECK(giants::FigureSubtype(variant, plain) == "special edition");
    CHECK(giants::IsFigure(114) && giants::IsFigure(0) && giants::IsFigure(404) && !giants::IsFigure(999));

    // The save opens: a slot read and written; the header and other modes are not a slot's.
    CHECK(giants::ClassifySaveOpen(0x02000100, "\\Save_Slot_1") == SaveOpen::SlotRead);
    CHECK(giants::ClassifySaveOpen(0x02000200, "\\Save_Slot_4") == SaveOpen::SlotWrite);
    CHECK(giants::ClassifySaveOpen(0x02000200, "\\Save_Header") == SaveOpen::Other);
    CHECK(giants::ClassifySaveOpen(0x02000300, "\\Save_Slot_2") == SaveOpen::Other);
    CHECK(giants::ClassifySaveOpen(0x02000100, "") == SaveOpen::Other);

    CHECK(giants::IsHub("level_hub_2_stage_1") && giants::IsHub("level_hub_2_stage_4"));
    CHECK(!giants::IsHub("level_213_tutotial") && !giants::IsHub("title") && !giants::IsHub("level_hub_sounds_bank"));
    CHECK(giants::InLevel("level_213_tutotial") && giants::InLevel("level_hub_2_stage_1"));
    CHECK(!giants::InLevel("title") && !giants::InLevel(""));

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
