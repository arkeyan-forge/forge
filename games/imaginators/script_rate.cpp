// The Sky Fortress wrecking ball at a frame rate above 30 (#134) [Imaginators].
//
// The minigame is two visual scripts with steps tuned for the console's 30 frames a second. The crane's controller moves
// the crane a fixed step each frame the stick is held: its input listener's holding callback adds up to 12.5 and 7.5 to
// the script's XVal and YVal (the crane's position, kept inside its bounds); the script's update, once a frame, only
// places the crane, the ball's anchor and the camera from them. The ball's detector takes the distance the ball moved
// since its last update as the hit's speed (Momentum), the speed it sends to the vulture it hits (its update node,
// interval -1: every frame). At 60 the crane moved twice as fast and every hit was half as hard.
//
// Above 30 FPS the detector runs 30 times a second, as on the console: its update node is given an interval of 1/30 s
// for the call (the node then runs the script once that much game time has passed, and keeps the rest); it only measures,
// so nothing on screen steps. The crane's listener runs every frame and its move is scaled to the frame's game time (the
// time the controller's update node was last given): run 30 times a second, the crane and the camera moved in steps at
// 60 and the ball shook (launcher issue #262).
#include "game_hooks.h"
#include "kernel/video.h"
#include "memory.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_ScriptUpdateNode) && defined(GAME_HOOK_InputListenerUpdate)
namespace
{
    // The script object a callback delegate calls, if its class is `script`: the first (target, method) pair, the
    // method's declaring class and its name, the target handle's object. 0 otherwise.
    uint32_t ScriptCalled(uint32_t delegate, const char* script)
    {
        if (delegate == 0 || g_memory.Read<uint32_t>(delegate + game::DelegateCount) == 0)
            return 0;
        const uint32_t pairs = g_memory.Read<uint32_t>(delegate + game::DelegatePairs);
        const uint32_t method = pairs == 0 ? 0 : g_memory.Read<uint32_t>(pairs + 4);
        const uint32_t type = method == 0 ? 0 : g_memory.Read<uint32_t>(method + game::MethodDeclaringType);
        const uint32_t name = type == 0 ? 0 : g_memory.Read<uint32_t>(type + game::TypeName);
        if (name == 0 || strncmp(static_cast<const char*>(g_memory.Translate(name)), script, 64) != 0)
            return 0;
        const uint32_t handle = g_memory.Read<uint32_t>(pairs);
        return handle == 0 ? 0 : g_memory.Read<uint32_t>(handle + game::HandleObject);
    }

    // The offsets of the crane controller's XVal and YVal, from its class's field list; 0 when not found.
    struct CraneFields
    {
        uint32_t type = 0, x = 0, y = 0;
    };

    CraneFields CraneFieldsOf(uint32_t crane)
    {
        static CraneFields found;
        const uint32_t type = g_memory.Read<uint32_t>(crane + game::ScriptClass);
        if (type == found.type)
            return found;
        found = { type, 0, 0 };
        const uint32_t count = g_memory.Read<uint32_t>(type + game::ClassFieldCount);
        const uint32_t fields = g_memory.Read<uint32_t>(type + game::ClassFields);
        for (uint32_t i = 0; i < count && i < 512; i++)
        {
            const uint32_t field = g_memory.Read<uint32_t>(fields + 4 * i);
            const uint32_t name = g_memory.Read<uint32_t>(field + game::FieldName);
            if (name == 0)
                continue;
            const char* text = static_cast<const char*>(g_memory.Translate(name));
            const uint32_t offset = g_memory.Read<uint16_t>(field + game::FieldOffset);
            if (strncmp(text, "XVal", 5) == 0)
                found.x = offset;
            else if (strncmp(text, "YVal", 5) == 0)
                found.y = offset;
        }
        return found;
    }

    // The game time of the frame, as the crane controller's update node was last given it.
    float g_frameSeconds = 0.0f;

    void LogOnce()
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            fprintf(stderr,
                "[script] the wrecking ball's crane follows the frame time, its detector runs 30 times a second\n");
        }
    }
}

PPC_FUNC_IMPL(GAME_IMP(ScriptUpdateNode));
// (update node, f1 the frame time) -> void.
PPC_FUNC(GAME_HOOK(ScriptUpdateNode))
{
    const uint32_t node = ctx.r3.u32;
    const float interval = g_memory.Read<float>(node + game::UpdateNodeInterval);
    if (FrameScale() >= 1.0f || interval > 0.0f)
    {
        GAME_IMP(ScriptUpdateNode)(ctx, base);
        return;
    }
    const uint32_t callback = g_memory.Read<uint32_t>(node + game::UpdateNodeCallback);
    if (ScriptCalled(callback, game::CraneScript) != 0)
        g_frameSeconds = float(ctx.f1.f64);
    if (ScriptCalled(callback, game::DetectorScript) == 0)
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
    const uint32_t crane =
        FrameScale() >= 1.0f
            ? 0
            : ScriptCalled(g_memory.Read<uint32_t>(listener + game::InputListenerHolding), game::CraneScript);
    const CraneFields fields = crane == 0 ? CraneFields{} : CraneFieldsOf(crane);
    if (fields.x == 0 || fields.y == 0)
    {
        GAME_IMP(InputListenerUpdate)(ctx, base);
        return;
    }
    LogOnce();
    const float x = g_memory.Read<float>(crane + fields.x), y = g_memory.Read<float>(crane + fields.y);
    GAME_IMP(InputListenerUpdate)(ctx, base);
    // The step was clamped to the crane's bounds, so a share of it stays inside them too.
    const float share = std::clamp(g_frameSeconds * 30.0f, 0.0f, 1.0f);
    g_memory.Write<float>(crane + fields.x, x + (g_memory.Read<float>(crane + fields.x) - x) * share);
    g_memory.Write<float>(crane + fields.y, y + (g_memory.Read<float>(crane + fields.y) - y) * share);
}
#endif
