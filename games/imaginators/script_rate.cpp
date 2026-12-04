// The Sky Fortress wrecking ball at a frame rate above 30 (#134) [Imaginators].
//
// The minigame is two visual scripts the game runs once a frame: the crane's controller moves the crane a fixed step
// each frame the stick is held (its input listener's holding callback), and the ball's detector takes the distance the
// ball moved since its last update as the hit's speed, the speed it sends to the vulture it hits (its update node,
// interval -1: every frame). Both steps were tuned for the console's 30 frames a second: at 60 the crane moves twice as
// fast and every hit is half as hard, so the vultures are hard to knock off the ship. Both scripts run 30 times a second
// here, as on the console: their update nodes are given an interval of 1/30 s for the call (the node then runs the
// script once that much game time has passed, and keeps the rest), and the crane's listener is updated only once a 30th
// of a second has passed.
#include "game_hooks.h"
#include "kernel/video.h"
#include "memory.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_ScriptUpdateNode) && defined(GAME_HOOK_InputListenerUpdate)
namespace
{
    // Whether a callback delegate calls one of the stepped scripts: its first (target, method) pair, the method's
    // declaring class, the class's name.
    bool CallsSteppedScript(uint32_t delegate)
    {
        if (delegate == 0 || g_memory.Read<uint32_t>(delegate + game::DelegateCount) == 0)
            return false;
        const uint32_t pairs = g_memory.Read<uint32_t>(delegate + game::DelegatePairs);
        const uint32_t method = pairs == 0 ? 0 : g_memory.Read<uint32_t>(pairs + 4);
        const uint32_t type = method == 0 ? 0 : g_memory.Read<uint32_t>(method + game::MethodDeclaringType);
        const uint32_t name = type == 0 ? 0 : g_memory.Read<uint32_t>(type + game::TypeName);
        if (name == 0)
            return false;
        const char* text = static_cast<const char*>(g_memory.Translate(name));
        for (const char* stepped : game::SteppedScripts)
        {
            if (strncmp(text, stepped, 64) == 0)
                return true;
        }
        return false;
    }

    void LogOnce()
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            fprintf(stderr, "[script] the wrecking ball's scripts run 30 times a second\n");
        }
    }
}

PPC_FUNC_IMPL(GAME_IMP(ScriptUpdateNode));
// (update node, f1 the frame time) -> void.
PPC_FUNC(GAME_HOOK(ScriptUpdateNode))
{
    const uint32_t node = ctx.r3.u32;
    const float interval = g_memory.Read<float>(node + game::UpdateNodeInterval);
    if (FrameScale() >= 1.0f || interval > 0.0f ||
        !CallsSteppedScript(g_memory.Read<uint32_t>(node + game::UpdateNodeCallback)))
    {
        GAME_IMP(ScriptUpdateNode)(ctx, base);
        return;
    }
    LogOnce();
    g_memory.Write<float>(node + game::UpdateNodeInterval, 1.0f / 30.0f);
    GAME_IMP(ScriptUpdateNode)(ctx, base);
    g_memory.Write<float>(node + game::UpdateNodeInterval, interval);
}

PPC_FUNC_IMPL(GAME_IMP(InputListenerUpdate));
// (input listener) -> void.
PPC_FUNC(GAME_HOOK(InputListenerUpdate))
{
    const uint32_t listener = ctx.r3.u32;
    if (FrameScale() >= 1.0f || !CallsSteppedScript(g_memory.Read<uint32_t>(listener + game::InputListenerHolding)))
    {
        GAME_IMP(InputListenerUpdate)(ctx, base);
        return;
    }
    // One listener matches (the crane's), so one clock.
    using Clock = std::chrono::steady_clock;
    constexpr auto step = std::chrono::microseconds(33333);
    static Clock::time_point due;
    const auto now = Clock::now();
    if (now < due)
        return;
    due = now - due > 4 * step ? now + step : due + step;
    LogOnce();
    GAME_IMP(InputListenerUpdate)(ctx, base);
}
#endif
