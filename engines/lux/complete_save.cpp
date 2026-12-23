// The 100% save [Lux] [SSA] (docs/engines/lux/complete_save.md, complete_save.h for the levels). Asked for in the F3
// menu (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run; in the hub, every story level is recorded
// as its own end records it, and that record asks the game to save. The slot loads and saves are marked for the kernel,
// which keeps the slot's achievements off.
#include "complete_save.h"
#include "game_hooks.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "memory.h"
#include <cstdio>
#include <string_view>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_FUNC_Progress_Get) && defined(GAME_FUNC_Progress_RecordLevel) && defined(GAME_HOOK_StoryFlag_Get)
PPC_EXTERN_FUNC(GAME_FUNC_Progress_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Progress_RecordLevel);
PPC_EXTERN_FUNC(GAME_HOOK_StoryFlag_Get);

namespace
{
    // Whether the save's progress has the level done, as the chapter select and the hub ask it.
    bool LevelDone(PPCContext& ctx, uint8_t* base, uint32_t level)
    {
        const PPCContext saved = ctx;
        GAME_FUNC_Progress_Get(ctx, base);
        ctx.r4.u64 = level;
        GAME_HOOK_StoryFlag_Get(ctx, base);
        const bool done = (ctx.r3.u32 & 0xFF) != 0;
        ctx = saved;
        return done;
    }

    size_t LevelsDone(PPCContext& ctx, uint8_t* base)
    {
        size_t done = 0;
        for (uint32_t level : lux::StoryLevels)
            done += LevelDone(ctx, base, level) ? 1 : 0;
        return done;
    }
}

void lux::CompleteSaveFrame(PPCContext& ctx, uint8_t* base)
{
    // ARKEYAN_COMPLETE_SAVE=1 asks at start; =check only says, once in the hub, how many story levels the save has done.
    static bool check = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_COMPLETE_SAVE");
        const std::string_view asked = value != nullptr ? value : "";
        if (asked == "1")
            completesave::Request();
        return asked == "check";
    }();
    if (!completesave::Requested() && !check)
        return;
    const uint32_t level = g_memory.Read<uint32_t>(game::LevelManager + game::LevelCurrent);
    if (level != HubLevel || g_memory.Read<uint32_t>(game::PausedFlag) != 0 ||
        g_memory.Read<uint32_t>(game::MenuState) != 0)
        return;
    if (check)
    {
        check = false;
        fprintf(stderr,
            "[complete] in the hub, the save has %zu of %zu story levels done (ARKEYAN_COMPLETE_SAVE=check)\n",
            LevelsDone(ctx, base), StoryLevels.size());
    }
    if (!completesave::TakeRequest())
        return;
    // Before the records: a level's end can unlock an achievement.
    completesave::Completed();
    const PPCContext saved = ctx;
    for (uint32_t story : StoryLevels)
    {
        GAME_FUNC_Progress_Get(ctx, base);
        ctx.r4.u64 = story;
        ctx.r5.u64 = 0; // a level's end, not a Heroic Challenge's
        GAME_FUNC_Progress_RecordLevel(ctx, base);
    }
    ctx = saved;
    fprintf(stderr,
        "[complete] the save is completed: %zu story levels recorded in the hub, %zu read back done; the "
        "game saves it\n",
        StoryLevels.size(), LevelsDone(ctx, base));
}

#if defined(GAME_HOOK_SaveSlot_Write) && defined(GAME_HOOK_SaveSlot_Read)
// A save made before the first chapter's end is a new game's: a completed slot it replaces loses its mark.
PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Write));
PPC_FUNC(GAME_HOOK(SaveSlot_Write))
{
    const bool newGame = !LevelDone(ctx, base, lux::StoryLevels[0]);
    completesave::SlotScope scope(newGame ? completesave::Scope::SaveNewGame : completesave::Scope::Save);
    GAME_IMP(SaveSlot_Write)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Read));
PPC_FUNC(GAME_HOOK(SaveSlot_Read))
{
    // The request's third word is how much of the save to read: 0 when only the slot's header is (the slots' menu, and
    // after every autosave).
    const bool whole = g_memory.Read<uint32_t>(ctx.r4.u32 + 8) != 0;
    completesave::SlotScope scope(completesave::Scope::Load);
    GAME_IMP(SaveSlot_Read)(ctx, base);
    if (whole && uint8_t(ctx.r3.u32) != 0)
        recompachievements::SaveLoaded(gpu::FramesPresented());
}
#endif
#else
void lux::CompleteSaveFrame(PPCContext&, uint8_t*) {}
#endif
