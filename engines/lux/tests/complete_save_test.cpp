// Checks the 100% save: the Lux story levels it records (engines/lux/complete_save.h) and the mark that keeps a
// completed slot's achievements off from save to save (runtime/host/complete_save.h). No game data.
// usage: ArkeyanCompleteSaveTest
#include "complete_save.h"
#include "host/complete_save.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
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

    fs::remove_all(root);
    if (g_failures == 0)
        printf("ArkeyanCompleteSaveTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
