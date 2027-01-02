// Checks Trap Team's 100% save: how a param's fields land in the slot's list (games/trap-team/trapteam/complete_save.h). The
// layout numbers are the ones the game's own save params give in play (docs/complete_save.md). No game data.
// usage: TTCompleteSaveTest
#include "complete_save.h"
#include "alchemy/shared_toys.h"
#include <iterator>
#include <vector>
#include <cstdio>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int main()
{
    using namespace trapteam::completesave;

    // Bit 0 of the stream is bit 0 of the first number: a new game's 'option - difficulty' 1 at bit 2643 is number 82's
    // 0x00080000, its 'portalmaster - rank' 1 at bit 4623 number 144's 0x00008000.
    CHECK(PlaceOf(0).word == 0 && PlaceOf(0).mask == 1);
    CHECK(PlaceOf(2643).word == 82 && PlaceOf(2643).mask == 0x00080000);
    CHECK(PlaceOf(4623).word == 144 && PlaceOf(4623).mask == 0x00008000);
    CHECK(PlaceOf(31).mask == 0x80000000 && PlaceOf(32).word == 1 && PlaceOf(32).mask == 1);

    // 'level flags' at 3175, 20 bits for each of 22 adventures: all set, the neighbours untouched; each chapter's
    // 'completed' flag is bit 0 of its field.
    std::vector<uint32_t> words(250, 0);
    const Layout flags{ 3175, 20, 22 };
    CHECK(FillParam(words, flags, Full) == 22);
    CHECK(Field(words, flags, 0) == 0xFFFFF && Field(words, flags, 21) == 0xFFFFF);
    for (uint32_t chapter = 0; chapter < StoryChapters; chapter++)
    {
        const Place completed = PlaceOf(3175 + chapter * 20 + CompletedFlag);
        CHECK((words[completed.word] & completed.mask) != 0);
    }
    CHECK((words[PlaceOf(3174).word] & PlaceOf(3174).mask) == 0);
    CHECK((words[PlaceOf(3175 + 22 * 20).word] & PlaceOf(3175 + 22 * 20).mask) == 0);

    // A value is cut to the field's width and replaces it: the rank (6 bits at 4623, a new game's 1) becomes 40.
    const Layout rank{ 4623, 6, 1 };
    SetField(words, rank, 0, 1);
    CHECK(words[144] == 0x00008000);
    CHECK(FillParam(words, rank, 40) == 1 && Field(words, rank, 0) == 40);
    CHECK(FillParam(words, { 4623, 4, 1 }, 0xFF) == 1 && Field(words, { 4623, 4, 1 }, 0) == 15);

    // Past the list's end nothing is written.
    std::vector<uint32_t> small(2, 0);
    CHECK(FillParam(small, { 60, 1, 8 }, Full) == 4);
    CHECK(small[1] == 0xF0000000);

    // Rewards: two bits a rank, rank 0 has none; an earned one stays earned, a received one received.
    std::vector<uint32_t> rewards(4, 0);
    const Layout r{ 0, 2, 40 };
    SetField(rewards, r, 3, 2);
    EarnRewards(rewards, r);
    CHECK(Field(rewards, r, 0) == 0 && Field(rewards, r, 1) == RewardEarned && Field(rewards, r, 39) == RewardEarned);
    CHECK(Field(rewards, r, 3) == 2);

    // Each param of the fill is named once.
    for (size_t i = 0; i < std::size(Fills); i++)
        for (size_t j = i + 1; j < std::size(Fills); j++)
            CHECK(Fills[i].param != Fills[j].param);
    // The toy collection is the header's (shared by the slots, 'Save Init - Calc Size of Toy Collection Field ...'), the
    // rest the slot's.
    for (const Fill& fill : Fills)
        CHECK(fill.header == fill.param.starts_with("collection - toys"));

    // The shared collection: a toy's variant word to its 'subtype mapping - <name>'.
    {
        using trapteam::sharedtoys::Kind;
        using trapteam::sharedtoys::SubtypeOf;
        // The game's own bits [V]: Whirlwind, Eon's Elite, LightCore Smolderdash, Legendary Zoo Lou, Polar Whirlwind
        // (a Legendary of 2012 here), Series 2 Eruptor.
        CHECK(SubtypeOf(Kind::Character, 0x0000, false) == "normal");
        CHECK(SubtypeOf(Kind::Character, 0x3810, false) == "eons elite");
        CHECK(SubtypeOf(Kind::Character, 0x2206, true) == "light core");
        CHECK(SubtypeOf(Kind::Character, 0x2403, false) == "legendary 2013");
        CHECK(SubtypeOf(Kind::Character, 0x1C02, false) == "legendary 2012");
        CHECK(SubtypeOf(Kind::Character, 0x1801, true) == "wow pow 2012");
        CHECK(SubtypeOf(Kind::Character, 0x1805, false) == "special edition wow pow 2012");
        CHECK(SubtypeOf(Kind::Item, 0x1206, false) == "normal");
    }
    if (g_failures == 0)
        printf("TTCompleteSaveTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
