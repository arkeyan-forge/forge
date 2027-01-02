// Checks the 100% save: the Lux story levels it records (games/spyros-adventure/lux/complete_save.h) and the mark that keeps a
// completed slot's achievements off from save to save (runtime/host/complete_save.h). No game data.
// usage: ArkeyanCompleteSaveTest
#include "complete_save.h"
#include "host/complete_save.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string_view>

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

    namespace fs = std::filesystem;
    using completesave::Scope;

    // What the kernel does when the game opens a slot's folder inside one of the engine's scopes.
    void Open(Scope scope, const fs::path& folder, bool replace)
    {
        completesave::SlotScope inside(scope);
        const bool wasMarked = completesave::Marked(folder);
        if (replace)
            fs::remove_all(folder);
        fs::create_directories(folder);
        completesave::Opened(folder, replace, wasMarked);
    }
}

int main()
{
    using lux::LevelComplete;
    using lux::StoryLevels;

    // The story: 22 chapters from Shattered Island to the Lair of Kaos, Kaos' arena, the four adventure packs; each
    // level once, never the hub.
    CHECK(StoryLevels.front() == 0x2F2FA0CC); // Level_027
    CHECK(StoryLevels[21] == LevelComplete::Crc("Level_010"));
    CHECK(StoryLevels[22] == 0xAE44665C); // Level_010b, the record's own case for the story's end
    CHECK(StoryLevels.back() == LevelComplete::Crc("Level_046"));
    CHECK(lux::HubLevel == 0xD1F4E59D);
    for (size_t i = 0; i < StoryLevels.size(); i++)
    {
        CHECK(StoryLevels[i] != lux::HubLevel);
        CHECK(std::count(StoryLevels.begin(), StoryLevels.end(), StoryLevels[i]) == 1);
    }

    // A level record as a new game has it (a chapter with 3 chests, 1 of each other find, 21 enemies, 9 areas, one
    // mission, 228 s): every find and goal is brought to its total, the missions and the dare set, the best time within
    // the level's; the tally gets what was added.
    {
        using lux::Collectibles;
        std::map<uint32_t, uint32_t> record = {
            { LevelComplete::Crc("total treasure chest"), 3 },
            { LevelComplete::Crc("treasure chest"), 1 },
            { LevelComplete::Crc("total legendary treasure"), 1 },
            { LevelComplete::Crc("total champion upgrade medal"), 1 },
            { LevelComplete::Crc("total hat"), 1 },
            { LevelComplete::Crc("total story tablet"), 1 },
            { LevelComplete::Crc("total butterfly"), 0 },
            { LevelComplete::Crc("total enemy"), 21 },
            { LevelComplete::Crc("total area"), 9 },
            { LevelComplete::Crc("total mission"), 1 },
            { LevelComplete::Crc("total time"), 228 },
            { LevelComplete::Crc("best time"), 0xFFFFFFFF },
        };
        const auto read = [&record](uint32_t key) -> std::optional<uint32_t> {
            const auto found = record.find(key);
            return found != record.end() ? std::optional(found->second) : std::nullopt;
        };
        const lux::CompletedRecord done = lux::CompleteRecord(read);
        for (size_t i = 0; i < done.count; i++)
            record[done.writes[i].key] = done.writes[i].value;
        CHECK(record[LevelComplete::Crc("treasure chest")] == 3);
        CHECK(done.tally[0] == 2 && Collectibles[0].found == LevelComplete::Crc("treasure chest"));
        for (size_t i = 1; i < 5; i++)
            CHECK(record[Collectibles[i].found] == 1 && done.tally[i] == 1);
        CHECK(record.count(LevelComplete::Crc("butterfly")) == 0 && done.tally[5] == 0);
        CHECK(record[LevelComplete::Crc("enemy killed")] == 21);
        CHECK(record[LevelComplete::Crc("area found")] == 9);
        CHECK(record[lux::MissionDone[0]] == 1 && record.count(lux::MissionDone[1]) == 0);
        CHECK(record[lux::DareDone] == 1);
        CHECK(record[LevelComplete::Crc("best time")] == 228);
        // The slot's "% Complete": the 22 chapters' bit in each star mask.
        CHECK(lux::AllChapters == 0x3FFFFF);
        // Bodi's Heroic Challenges: one bit per challenge's index, none past the mask's 32.
        // The soul gems: the items a Skylander's soul gem upgrade asks for, UPGRADE_Lv00 to UPGRADE_Lv32 but 28.
        CHECK(lux::SoulGems[0] == LevelComplete::Crc("UPGRADE_Lv00") && lux::SoulGems[4] == 0x48982283u);
        CHECK(lux::SoulGems[27] == LevelComplete::Crc("UPGRADE_Lv27") &&
              lux::SoulGems[28] == LevelComplete::Crc("UPGRADE_Lv29"));
        CHECK(lux::SoulGems[31] == LevelComplete::Crc("UPGRADE_Lv32"));
        CHECK(lux::LegendaryTreasures[0] == 0x5657BF1Bu && lux::LegendaryTreasures[25] == 0xDB58DF2Au);
        CHECK(lux::StoryScrolls[1] == LevelComplete::Crc("STORY_Lv01") && lux::StoryScrolls[1] == 0x4404A913u);
        CHECK(
            lux::Accolades[0] == 0x0B402799u && lux::Accolades[4] == 0xFB0645FFu && lux::Accolades[14] == 0x01940FD6u);
        CHECK(lux::GrandAdmiral == 0x9874F280u);
        CHECK(lux::Skylanders[0] == 0x0A05F459u && lux::Skylanders[31] == 0xEF5AF9FEu &&
              lux::Skylanders[36] == 0xF9387AB5u);
        CHECK(lux::ChallengeBit(0) == 1 && lux::ChallengeBit(31) == 0x80000000u && lux::ChallengeBit(32) == 0);
        // Done twice: nothing left to write, nothing added.
        const lux::CompletedRecord again = lux::CompleteRecord(read);
        CHECK(again.count == 0);
        CHECK(std::all_of(again.tally.begin(), again.tally.end(), [](uint32_t n) { return n == 0; }));
    }

    const fs::path root = fs::temp_directory_path() / "arkeyan-complete-save-test";
    fs::remove_all(root);
    const fs::path slot1 = root / "00000001" / "Slot 1", slot2 = root / "00000001" / "Slot 2",
                   global = root / "00000001" / "Global";

    // A slot loaded and saved as usual: achievements are kept.
    Open(Scope::Load, slot1, false);
    Open(Scope::Save, slot1, true);
    CHECK(!completesave::AchievementsOff());

    // Asked for, then done by the engine: off at once, before the save; the save marks the slot.
    CHECK(!completesave::Requested());
    completesave::Request();
    CHECK(completesave::Requested() && completesave::TakeRequest() && !completesave::Requested());
    CHECK(recompachievements::g_casual == nullptr);
    completesave::Completed();
    CHECK(std::string_view(recompachievements::g_casual.load()) == "complete_save");
    CHECK(completesave::AchievementsOff());
    Open(Scope::None, global, true); // another package: neither marked nor the slot in play
    CHECK(!completesave::Marked(global));
    Open(Scope::Save, slot1, true);
    CHECK(completesave::Marked(slot1));
    CHECK(completesave::AchievementsOff());

    // The mark follows the slot from save to save, even with its folder replaced each time.
    Open(Scope::Save, slot1, true);
    CHECK(completesave::Marked(slot1) && completesave::AchievementsOff());

    // Another slot loaded: its achievements are kept; back to the completed one: off.
    Open(Scope::Load, slot2, false);
    CHECK(!completesave::AchievementsOff());
    Open(Scope::Save, slot2, true);
    CHECK(!completesave::Marked(slot2) && !completesave::AchievementsOff());
    Open(Scope::Load, slot1, false);
    CHECK(completesave::AchievementsOff());

    // A new game saved into the completed slot: the mark goes.
    Open(Scope::SaveNewGame, slot1, true);
    CHECK(!completesave::Marked(slot1) && !completesave::AchievementsOff());

    // A slot the game deletes takes its mark with it.
    completesave::Completed();
    Open(Scope::Save, slot2, true);
    CHECK(completesave::Marked(slot2));
    fs::remove_all(slot2);
    CHECK(!completesave::AchievementsOff());

    // Completed in memory and the window closed before the game saved: the slot keeps a pending note, so the engine
    // completes it again at its next load; its achievements stay off meanwhile. The save that writes it drops the note.
    Open(Scope::Load, slot1, false);
    completesave::Completed();
    completesave::MarkPending();
    CHECK(completesave::Pending(slot1) && completesave::PendingInPlay());
    completesave::detail::g_unmarked.store(false); // the game closed
    Open(Scope::Load, slot2, false);
    CHECK(!completesave::PendingInPlay() && !completesave::AchievementsOff());
    Open(Scope::Load, slot1, false);
    CHECK(completesave::PendingInPlay() && completesave::AchievementsOff());
    completesave::Completed();
    Open(Scope::Save, slot1, true);
    CHECK(completesave::Marked(slot1) && !completesave::Pending(slot1) && completesave::AchievementsOff());
    // A save into the same folder drops it too, and so does a new game.
    completesave::MarkPending();
    Open(Scope::Save, slot1, false);
    CHECK(!completesave::Pending(slot1));
    Open(Scope::Load, slot2, false);
    completesave::MarkPending();
    Open(Scope::SaveNewGame, slot2, false);
    CHECK(!completesave::Pending(slot2));

    fs::remove_all(root);
    if (g_failures == 0)
        printf("ArkeyanCompleteSaveTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
