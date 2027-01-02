#pragma once

#include "level_complete.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

struct PPCContext;

// The 100% save [Lux] (docs/engines/lux/complete_save.md): the levels whose completion the game records, in the order the
// story ends them, recorded as their own end does (lux::LevelTrigger, mode 0). Named by their CRC-32, as the game names
// levels; no game data.
namespace lux
{
    inline constexpr uint32_t HubLevel = LevelComplete::Crc("Level_Hub");

    // Chapters 1 to 22 (the order of the game's English chapter titles), Kaos' arena after Chapter 22, then the four
    // adventure packs (Chapters 23 to 26).
    inline constexpr std::array<uint32_t, 27> StoryLevels = {
        LevelComplete::Crc("Level_027"),
        LevelComplete::Crc("Level_021"),
        LevelComplete::Crc("Level_018"),
        LevelComplete::Crc("Level_026"),
        LevelComplete::Crc("Level_014"),
        LevelComplete::Crc("Level_037"),
        LevelComplete::Crc("Level_006"),
        LevelComplete::Crc("Level_001"),
        LevelComplete::Crc("Level_019"),
        LevelComplete::Crc("Level_038"),
        LevelComplete::Crc("Level_017"),
        LevelComplete::Crc("Level_009"),
        LevelComplete::Crc("Level_040"),
        LevelComplete::Crc("Level_034"),
        LevelComplete::Crc("Level_023"),
        LevelComplete::Crc("Level_002"),
        LevelComplete::Crc("Level_032"),
        LevelComplete::Crc("Level_000"),
        LevelComplete::Crc("Level_024"),
        LevelComplete::Crc("Level_039"),
        LevelComplete::Crc("Level_025"),
        LevelComplete::Crc("Level_010"),
        LevelComplete::Crc("Level_010b"),
        LevelComplete::Crc("Level_003"),
        LevelComplete::Crc("Level_008"),
        LevelComplete::Crc("Level_036"),
        LevelComplete::Crc("Level_046"),
    };

    // A level record's finds, keyed as the game keys them: the number found, the level's total, and the game's tally of
    // every level's finds (kept beside the story, where the Portal Master rewards read it).
    struct Collectible
    {
        uint32_t found, total, tally;
    };
    inline constexpr std::array<Collectible, 6> Collectibles = { {
        { LevelComplete::Crc("treasure chest"), LevelComplete::Crc("total treasure chest"), 0xDEB1C037 },
        { LevelComplete::Crc("legendary treasure"), LevelComplete::Crc("total legendary treasure"), 0x3CFB6735 },
        { LevelComplete::Crc("champion upgrade medal"), LevelComplete::Crc("total champion upgrade medal"),
            0xB74857B4 }, // the soul gem
        { LevelComplete::Crc("hat"), LevelComplete::Crc("total hat"), 0xED0DC8D1 },
        { LevelComplete::Crc("story tablet"), LevelComplete::Crc("total story tablet"), 0x55620369 }, // the scroll
        { LevelComplete::Crc("butterfly"), LevelComplete::Crc("total butterfly"), 0xD23BBE11 },
    } };
    // The dare's goals beside the finds: every enemy, every area.
    inline constexpr std::array<std::array<uint32_t, 2>, 2> Goals = { {
        { LevelComplete::Crc("enemy killed"), LevelComplete::Crc("total enemy") },
        { LevelComplete::Crc("area found"), LevelComplete::Crc("total area") },
    } };
    // A level's missions, one flag each ("total mission" of them make the story star), and the dare's last goal.
    inline constexpr std::array<uint32_t, 3> MissionDone = { 0xF340A29D, 0x6A49F327, 0x1D4EC3B1 };
    inline constexpr uint32_t DareDone = 0x53AB42F3;

    // The tallies' two masks of the 22 chapters' other stars (the story's is the level record's own), which the slot's
    // "% Complete" counts with it: (story + dare + finds bits + Kaos beaten) of 67.
    inline constexpr std::array<uint32_t, 2> ChapterStarMasks = { 0xDA759226, 0x11294183 };
    inline constexpr uint32_t AllChapters = (1u << 22) - 1;

    // The tallies' mask of the Heroic Challenges unlocked for good, a bit per challenge's index: Bodi offers the
    // others only with their Skylander on the portal. The game reads it into its challenge list at a slot's load.
    inline constexpr uint32_t ChallengesUnlocked = 0x086E3AEA;

    // An item the tallies keep once picked up, as the game names it: <prefix>_Lv<NN>.
    constexpr uint32_t ItemKey(std::string_view prefix, int n)
    {
        char name[16]{};
        size_t at = 0;
        for (char c : prefix)
            name[at++] = c;
        for (char c : std::string_view("_Lv"))
            name[at++] = c;
        name[at++] = static_cast<char>('0' + n / 10);
        name[at++] = static_cast<char>('0' + n % 10);
        return LevelComplete::Crc(std::string_view(name, at));
    }

    template <size_t N>
    constexpr std::array<uint32_t, N> ItemKeys(std::string_view prefix, const std::array<int, N>& numbers)
    {
        std::array<uint32_t, N> keys{};
        for (size_t i = 0; i < N; i++)
            keys[i] = ItemKey(prefix, numbers[i]);
        return keys;
    }

    // The Collection's pages show what the tallies hold. The 32 soul gems (no 28): a Skylander's soul gem upgrade is
    // also sold once the tallies hold its item (the upgrade's itemToUnlock).
    inline constexpr std::array<uint32_t, 32> SoulGems = ItemKeys("UPGRADE", [] {
        std::array<int, 32> numbers{};
        for (int n = 0, at = 0; n <= 32; n++)
            if (n != 28)
                numbers[at++] = n;
        return numbers;
    }());
    // A legendary treasure and a story scroll in each chapter, numbered as its level.
    inline constexpr std::array<int, 26> ChapterItems = { 0, 1, 2, 3, 6, 8, 9, 10, 14, 17, 18, 19, 21, 23, 24, 25, 26,
        27, 32, 34, 36, 37, 38, 39, 40, 46 };
    inline constexpr std::array<uint32_t, 26> LegendaryTreasures = ItemKeys("LEGEND", ChapterItems);
    inline constexpr std::array<uint32_t, 26> StoryScrolls = ItemKeys("STORY", ChapterItems);
    // The accolades (the Collection's trophies), keyed by their English title. The game gives each once and counts
    // them (AccoladesGiven); the 18th gives Grand Admiral.
    inline constexpr std::array<uint32_t, 18> Accolades = {
        LevelComplete::Crc("Student of Thought"),
        LevelComplete::Crc("Seeker Adept"),
        LevelComplete::Crc("Power Excavator"),
        LevelComplete::Crc("Fashion Elite"),
        LevelComplete::Crc("Savior of Skylands"),
        LevelComplete::Crc("Chief Scholar"),
        LevelComplete::Crc("Treasure Hunter"),
        LevelComplete::Crc("Soul Warden"),
        LevelComplete::Crc("Wardrobe Saint"),
        LevelComplete::Crc("Skylander Superstar"),
        LevelComplete::Crc("Captain"),
        LevelComplete::Crc("Sergeant Major"),
        LevelComplete::Crc("Ambassador"),
        LevelComplete::Crc("Commander"),
        LevelComplete::Crc("General"),
        LevelComplete::Crc("Field Marshal"),
        LevelComplete::Crc("Master of Skyland"),
        LevelComplete::Crc("Elite Agent"),
    };
    // The Skylanders of the Collection, by their internal name: the page shows those the progress has seen.
    inline constexpr std::array<uint32_t, 37> Skylanders = {
        LevelComplete::Crc("AirDragon"),
        LevelComplete::Crc("FireElf"),
        LevelComplete::Crc("MetalDragon"),
        LevelComplete::Crc("GoldenCheat"),
        LevelComplete::Crc("CrustBuckler"),
        LevelComplete::Crc("SpyroJr"),
        LevelComplete::Crc("StealthElf"),
        LevelComplete::Crc("ShadowMaid"),
        LevelComplete::Crc("BombTroll"),
        LevelComplete::Crc("GillGrunt"),
        LevelComplete::Crc("ForceFieldGrub"),
        LevelComplete::Crc("DrillBot"),
        LevelComplete::Crc("Griffin"),
        LevelComplete::Crc("LandShark"),
        LevelComplete::Crc("StormGiant"),
        LevelComplete::Crc("RockDragon"),
        LevelComplete::Crc("SkyTurtle"),
        LevelComplete::Crc("Eruptor"),
        LevelComplete::Crc("Yeti"),
        LevelComplete::Crc("TikiWizard"),
        LevelComplete::Crc("StumpSmashEnt"),
        LevelComplete::Crc("PandoranGuard"),
        LevelComplete::Crc("LegendaryRockDragon"),
        LevelComplete::Crc("LegendaryGoldenCheat"),
        LevelComplete::Crc("PhoenixDragon"),
        LevelComplete::Crc("GemGolem"),
        LevelComplete::Crc("LegendaryPandoranGuard"),
        LevelComplete::Crc("GhostEater"),
        LevelComplete::Crc("WaterDragon"),
        LevelComplete::Crc("PlantDragon"),
        LevelComplete::Crc("LegendarySpyro"),
        LevelComplete::Crc("DarkSpyro"),
        LevelComplete::Crc("SkullOrc"),
        LevelComplete::Crc("FlameKnight"),
        LevelComplete::Crc("DinoRang"),
        LevelComplete::Crc("Cynder"),
        LevelComplete::Crc("Bambazooker"),
    };
    inline constexpr uint32_t GrandAdmiral = LevelComplete::Crc("Grand Admiral"), AccoladesGiven = 0xBBD0CA63;
    constexpr uint32_t ChallengeBit(uint32_t index) { return index < 32 ? 1u << index : 0; }

    struct RecordWrite
    {
        uint32_t key, value;
    };
    struct CompletedRecord
    {
        std::array<RecordWrite, 13> writes{};
        size_t count = 0;
        std::array<uint32_t, Collectibles.size()> tally{}; // what each tally gains
    };

    // What completes a level's record, so Chapter Select gives its three stars: each find and goal at its total, the
    // missions and the dare done, the best time within the level's time. `read(key)` gives the record's value, if any.
    template <typename Read>
    CompletedRecord CompleteRecord(Read read)
    {
        CompletedRecord out;
        const auto write = [&out](uint32_t key, uint32_t value) { out.writes[out.count++] = { key, value }; };
        for (size_t i = 0; i < Collectibles.size(); i++)
        {
            const uint32_t total = read(Collectibles[i].total).value_or(0),
                           found = read(Collectibles[i].found).value_or(0);
            if (found < total)
            {
                write(Collectibles[i].found, total);
                out.tally[i] = total - found;
            }
        }
        for (const auto& [done, total] : Goals)
            if (const uint32_t want = read(total).value_or(0); read(done).value_or(0) < want)
                write(done, want);
        const uint32_t missions = std::min<uint32_t>(read(LevelComplete::Crc("total mission")).value_or(0), 3);
        for (uint32_t i = 0; i < missions; i++)
            if (read(MissionDone[i]).value_or(0) == 0)
                write(MissionDone[i], 1);
        if (read(DareDone).value_or(0) == 0)
            write(DareDone, 1);
        if (const auto time = read(LevelComplete::Crc("total time"));
            time && read(LevelComplete::Crc("best time")).value_or(0xFFFFFFFF) > *time)
            write(LevelComplete::Crc("best time"), *time);
        return out;
    }

    // One frame on the game's thread (games/spyros-adventure/ssa/menu_hook.cpp): a "Complete this save" asked for runs here, in the hub,
    // once the game is not paused.
    void CompleteSaveFrame(PPCContext& ctx, uint8_t* base);
}
