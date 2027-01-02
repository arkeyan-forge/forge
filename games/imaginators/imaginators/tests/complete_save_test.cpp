// Imaginators' 100% save: the variables it raises (complete_save.h). No game data.
#include "complete_save.h"
#include <cstdio>
#include <set>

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
}

int main()
{
    using namespace imaginators::completesave;

    // FNV-1a's published values, and the case the game folds.
    CHECK(NameHash("") == 0x811C9DC5u);
    CHECK(NameHash("a") == 0xE40C292Cu);
    CHECK(NameHash("foobar") == 0xBF9CF968u);
    CHECK(NameHash("Map_Progression") == NameHash("map_progression"));
    CHECK(NameHash("Level_State_500") != NameHash("Level_State_501"));

    CHECK(Raised(0, 3) == 3);
    CHECK(Raised(500, 3) == 500); // the final boss state a finished story leaves
    CHECK(Raised(3, 3) == 3);

    std::set<uint32_t> hashes;
    bool progression = false;
    for (const StoryValue& value : Story)
    {
        hashes.insert(NameHash(value.name));
        progression |= value.name == MapProgression;
        CHECK(value.name != MapLocations.name);
        CHECK(value.value > 0);
    }
    CHECK(hashes.size() == Story.size());
    CHECK(progression);

    const std::set<uint32_t> types(TrackerTypes.begin(), TrackerTypes.end());
    CHECK(types.size() == TrackerTypes.size());
    for (uint32_t collection : { 16u, 37u, 45u, 46u }) // the Skylanders, Skystones cards, crystals
        CHECK(types.count(collection) == 1);
    CHECK(NameHash("Level_State_AE_07") != NameHash("Level_State_EA_07"));
    CHECK(RaceSecondRecord < RaceBestTime && RaceBestTime != NoTime);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
