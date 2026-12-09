// The test-only level end [Lux] [SSA] (docs/engines/lux/level_complete.md, level_complete.h for the rules).
// ARKEYAN_LEVEL_COMPLETE=<seconds>: that long after a level's first frame, once the game is not paused and the hero's
// controls are free, the level's own lux::LevelTrigger is fired as when the hero reaches the level's end.
// ARKEYAN_LEVEL_CHAIN=<hub>,<chapter>,...: in the hub, the chapter after the last one ended is loaded the same way
// (ARKEYAN_LEVEL_CHAIN_WAIT=<seconds> in the hub first; ARKEYAN_LEVEL_COMPLETE's otherwise).
#include "level_complete.h"
#include "game_hooks.h"
#include "host/env.h"
#include "memory.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <vector>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_LevelTrigger_Load) && defined(GAME_FUNC_LevelTrigger_Fire) &&                                    \
    defined(GAME_FUNC_LevelManager_Switch)
PPC_EXTERN_FUNC(GAME_FUNC_LevelTrigger_Fire);
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Get);
PPC_EXTERN_FUNC(GAME_FUNC_LevelManager_Switch);

namespace
{
    // lux::LevelTrigger: the level it leads to (CRC-32), whether reaching it completes the level.
    constexpr uint32_t TriggerNext = 68, TriggerCompletes = 72, TriggerMode = 76;

    lux::LevelComplete& End()
    {
        static lux::LevelComplete end = [] {
            const char* value = arkeyanenv::Get("ARKEYAN_LEVEL_COMPLETE");
            lux::LevelComplete made(value != nullptr ? strtod(value, nullptr) : 0.0);
            std::vector<uint32_t> chain;
            const char* names = arkeyanenv::Get("ARKEYAN_LEVEL_CHAIN");
            for (std::string_view rest = names != nullptr ? names : ""; !rest.empty();)
            {
                const size_t comma = rest.find(',');
                const std::string_view name = rest.substr(0, comma);
                if (!name.empty())
                    chain.push_back(lux::LevelComplete::Crc(name));
                rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
            }
            const char* wait = arkeyanenv::Get("ARKEYAN_LEVEL_CHAIN_WAIT");
            if (made.On() && chain.size() > 1)
                fprintf(stderr, "[level] story chain: the hub %08X, %zu chapters\n", chain[0], chain.size() - 1);
            made.Chain(std::move(chain), wait != nullptr ? strtod(wait, nullptr) : 0.0);
            return made;
        }();
        return end;
    }

    double Now()
    {
        static const auto start = std::chrono::steady_clock::now();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }

    uint32_t CurrentLevel() { return g_memory.Read<uint32_t>(game::LevelManager + game::LevelCurrent); }

    // What keeps the level from ending now, one bit each: paused, a menu, the hero's controls locked, their lock count.
    uint32_t Blocked()
    {
        return (g_memory.Read<uint32_t>(game::PausedFlag) != 0 ? 1u : 0u) |
               (g_memory.Read<uint32_t>(game::MenuState) != 0 ? 2u : 0u) |
               (g_memory.Read<uint32_t>(game::ControlLocks) != 0 ? 4u : 0u) |
               (int8_t(g_memory.Read<uint8_t>(game::ControlLockCount)) > 0 ? 8u : 0u);
    }
}

PPC_FUNC_IMPL(GAME_IMP(LevelTrigger_Load));
PPC_FUNC(GAME_HOOK(LevelTrigger_Load))
{
    const uint32_t trigger = ctx.r3.u32;
    GAME_IMP(LevelTrigger_Load)(ctx, base);
    if (!End().On())
        return;
    const uint32_t next = g_memory.Read<uint32_t>(trigger + TriggerNext);
    const bool completes = g_memory.Read<uint8_t>(trigger + TriggerCompletes) != 0;
    const uint32_t current = CurrentLevel();
    const uint32_t requested = g_memory.Read<uint32_t>(game::LevelManager + game::LevelRequested);
    const uint32_t mode = g_memory.Read<uint32_t>(trigger + TriggerMode);
    fprintf(stderr, "[level] level trigger %08X loaded: to %08X%s, mode %u, level %08X, asked %08X\n", trigger, next,
        completes ? ", completes" : "", mode, current, requested);
    End().Loaded(trigger, next, completes, current, requested, mode);
}

void lux::LevelCompleteFrame(PPCContext& ctx, uint8_t* base)
{
    if (!End().On())
        return;
    const uint32_t level = CurrentLevel();
    const uint32_t blocked = Blocked();
    // Logged on a change only: why a level that should end does not.
    static uint32_t lastBlocked = 0;
    if (blocked != lastBlocked)
    {
        fprintf(stderr,
            "[level] level %08X end %s: paused %u, menu %u (%08X), controls locked %u (%08X), lock count %d\n", level,
            blocked != 0 ? "held" : "free", blocked & 1u, (blocked >> 1) & 1u, g_memory.Read<uint32_t>(game::MenuState),
            (blocked >> 2) & 1u, g_memory.Read<uint32_t>(game::ControlLocks),
            int(int8_t(g_memory.Read<uint8_t>(game::ControlLockCount))));
        lastBlocked = blocked;
    }
    const lux::LevelComplete::Action action = End().Frame(level, Now(), { blocked == 0 });
    if (action.level != 0)
    {
        fprintf(stderr, "[level] level %08X: the story chain loads %08X (ARKEYAN_LEVEL_CHAIN)\n", level, action.level);
        const PPCContext saved = ctx;
        GAME_FUNC_LevelManager_Get(ctx, base);
        ctx.r4.u64 = action.level;
        ctx.r5.u64 = 1;
        GAME_FUNC_LevelManager_Switch(ctx, base);
        ctx = saved;
        return;
    }
    const uint32_t trigger = action.trigger;
    if (trigger == 0)
        return;
    // The level unloaded under it: its memory no longer holds a trigger of this level.
    if (g_memory.Read<uint32_t>(trigger) != game::LevelTriggerVtable ||
        g_memory.Read<uint8_t>(trigger + TriggerCompletes) == 0)
    {
        fprintf(stderr, "[level] level trigger %08X is gone, level %08X not completed\n", trigger, level);
        return;
    }
    fprintf(stderr, "[level] level %08X complete: trigger %08X fired, to %08X (ARKEYAN_LEVEL_COMPLETE)\n", level,
        trigger, g_memory.Read<uint32_t>(trigger + TriggerNext));
    const PPCContext saved = ctx;
    ctx.r3.u64 = trigger;
    GAME_FUNC_LevelTrigger_Fire(ctx, base);
    ctx = saved;
}
#else
void lux::LevelCompleteFrame(PPCContext&, uint8_t*) {}
#endif
