#pragma once

// What Imaginators' "Complete this save" raises (games/imaginators/imaginators/complete_save.cpp, games/imaginators/imaginators/docs/
// complete_save.md), checked by IMGCompleteSaveTest. The story's variables and their end values are the ones the
// overland map's script sets for a finished story.
#include <array>
#include <cstdint>
#include <string_view>

namespace imaginators::completesave
{
    struct StoryValue
    {
        std::string_view name;
        int32_t value;
    };

    // Every chapter and side level done (3), the map at its last stage, the final boss beaten, the ten Kaos parts
    // found, the Sensei gate open.
    inline constexpr std::array<StoryValue, 30> Story = { {
        { "Level_State_500", 3 },
        { "Level_State_501", 3 },
        { "Level_State_502", 3 },
        { "Level_State_503", 3 },
        { "Level_State_504", 3 },
        { "Level_State_505", 3 },
        { "Level_State_506", 3 },
        { "Level_State_508", 3 },
        { "Level_State_509", 3 },
        { "Level_State_507", 3 },
        { "Level_State_510", 3 },
        { "Level_State_512", 3 },
        { "Level_State_Crash_Bandicoot", 3 },
        { "Level_State_EA_01", 3 },
        { "Level_State_EA_02", 3 },
        { "Level_State_EA_03", 3 },
        { "Level_State_EA_04", 3 },
        { "Level_State_EA_05", 3 },
        { "Level_State_EA_06", 3 },
        { "Level_State_AE_07", 3 }, // sic: the game's own name
        { "Level_State_EA_08", 3 },
        { "Level_State_EA_09", 3 },
        { "Level_State_EA_10", 3 },
        { "Level_State_PU_01", 3 },
        { "Level_State_PU_02", 3 },
        { "Level_State_PU_06", 3 },
        { "Map_Progression", 500 },
        { "Final_Boss_Battle_State", 3 },
        { "Parts_Collected", 10 },
        { "SenseiGateOpened", 1 },
    } };

    // The map's locations go with its last stage: set only when Map_Progression is raised, since a story finished in
    // play leaves them at another value.
    inline constexpr std::string_view MapProgression = "Map_Progression";
    inline constexpr StoryValue MapLocations = { "Map_Locations", 15 };

    // The collectible trackers collected, by type: butterflies (2), hats (4), legendary treasures (6), each level's own
    // collectibles (7), soul gems (10), story scrolls (11), treasure chests (12), creation parts (39), creation part
    // sets (42), legendary frames (43), and the Collection's: the Skylanders, race packs, expansions, Skystones cards
    // and crystals (16, 17, 18, 20 to 23, 37, 45, 46).
    inline constexpr std::array<uint32_t, 20> TrackerTypes = { 2, 4, 6, 7, 10, 11, 12, 39, 42, 43, 16, 17, 18, 20, 21,
        22, 23, 37, 45, 46 };

    // A race with no time gets one, at each difficulty: 3:00 as its best time and 1:00 as its second record, in
    // milliseconds. A time already set is kept.
    inline constexpr uint32_t RaceBestTime = 180000, RaceSecondRecord = 60000, NoTime = 0xFFFFFFFF;

    // A game variable's name, as its handle holds it: FNV-1a of the lower-case name.
    constexpr uint32_t NameHash(std::string_view name)
    {
        uint32_t hash = 0x811C9DC5;
        for (char c : name)
        {
            hash ^= uint8_t(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
            hash *= 0x01000193;
        }
        return hash;
    }

    // A variable is never lowered: a slot further on keeps its value.
    constexpr int32_t Raised(int32_t current, int32_t target) { return current > target ? current : target; }
}
