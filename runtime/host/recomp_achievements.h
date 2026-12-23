#pragma once

// RecompLauncher's Recomp Achievements (docs/runtime/xbox360/xam.md, "RecompLauncher"): the unlocks, the saves loaded and
// what makes a session Casual, sent to the launcher that started the game. Our own client, written from the public
// protocol: https://github.com/elripalda/RecompAchievements/blob/main/docs/SPEC.md
// Without RL_SESSION in the environment nothing here starts: no thread, no connection, no log line.
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace recompachievements
{
    struct Achievement
    {
        uint32_t id = 0;
        std::string title, description;
        uint32_t gamerscore = 0;
    };

    // Starts the worker that talks to the launcher when RL_SESSION is set. `earlier`: what the player had unlocked before.
    void Start(const std::vector<Achievement>& list, const std::vector<uint32_t>& earlier);
    // The game unlocked `id` for the first time. Like SaveLoaded, only queues a line: the game never waits.
    void Unlocked(uint32_t id);
    // The game loaded a save at its presented frame `frame`.
    void SaveLoaded(uint64_t frame);
    // The launcher shows the unlocks: the game hides its own toast.
    bool LauncherShowsToast();
    // Before the process ends: gives the lines still waiting a second at most.
    void Finish();

    // The session's unlocks do not count as Ranked from now on; the first reason is the one sent. In the header, so that
    // the cheats, the Toy Box and the online options need no other source file; the worker or the next line sends it.
    inline std::atomic<const char*> g_casual{ nullptr };
    inline void Casual(const char* reason)
    {
        const char* none = nullptr;
        g_casual.compare_exchange_strong(none, reason);
    }
}
