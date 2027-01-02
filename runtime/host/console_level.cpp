// The level in play on the Wii U and the 3DS hosts, said by each game's own hook on its level loads
// (games/*/<id>/zone.cpp), and what runtime/game.h asks about it.
#include "game.h"
#include "host/collection/presence.h"
#include "host/toybox.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <mutex>

namespace
{
    std::mutex g_levelMutex;
    std::string g_level;
    std::atomic<bool> g_inMenuLevel{ true }; // no level yet: the logos and the title
}

bool game::InMenuLevel() { return g_inMenuLevel; }
bool game::InMenu() { return g_inMenuLevel || (Current().MenuOpen != nullptr && Current().MenuOpen()); }

void game::LevelStarted(std::string_view name)
{
    std::lock_guard lock(g_levelMutex);
    if (g_level == name)
        return;
    g_level = name;
    g_inMenuLevel = std::ranges::find(Current().menuLevels, name) != Current().menuLevels.end();
    presence::LevelStarted(name, g_inMenuLevel);
    fprintf(stderr, "[level] %.*s starts\n", int(name.size()), name.data());
    ToyboxLevelStarted();
}

void game::CopyCurrentLevel(char* text, size_t capacity)
{
    if (capacity == 0)
        return;
    std::lock_guard lock(g_levelMutex);
    text[g_level.copy(text, capacity - 1)] = 0;
}
