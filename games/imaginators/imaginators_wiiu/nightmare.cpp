// [imaginators_wiiu] nightmare_from_start: the difficulty menu offers Nightmare before the story is beaten. The save's own
// answer is replaced where the menu reads it and never written (engines/alchemy/nightmare.cpp, the Xbox 360's).
#include "nightmare.h"
#include "wiiu/guest.h"
#include <atomic>
#include <cstdio>

namespace
{
    std::atomic<bool> g_fromStart{ false };
}

void imaginators::SetNightmareFromStart(bool on)
{
    if (g_fromStart.exchange(on) != on && on)
        fprintf(stderr, "[nightmare] offered from the start (the save is not changed)\n");
}

WIIU_ORIGINAL(isNightmareDifficultyUnlocked__9CSaveLoadFv);
WIIU_HOOK(isNightmareDifficultyUnlocked__9CSaveLoadFv)
{
    WIIU_CALL_ORIGINAL(isNightmareDifficultyUnlocked__9CSaveLoadFv);
    if (g_fromStart)
        wiiu::Return(ctx, 1);
}
