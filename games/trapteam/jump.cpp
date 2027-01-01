// Jumps at a frame rate above 30 (#867) [TrapTeam]: jump.h. The movement is the game's script, 'Movement - Update Force
// on Mover' (movementUpdate.ai), so the hook is on the script's assignment and knows the numbers by their names.
#include "jump.h"
#include "game_hooks.h"
#include "kernel/video.h"
#include "memory.h"
#include "script_objects.h"
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_ScriptValue_Assign
PPC_FUNC_IMPL(GAME_IMP(ScriptValue_Assign));
// (right-hand side, where the object assigned to is, ?) -> void.
PPC_FUNC(GAME_HOOK(ScriptValue_Assign))
{
    using namespace trapteam::script;
    const uint32_t number = FrameScale() < 1.0f ? g_memory.Read<uint32_t>(ctx.r4.u32) : 0;
    GAME_IMP(ScriptValue_Assign)(ctx, base);
    if (number == 0 || W(number) != NumberVtable)
        return;
    static trapteam::JumpGravity jump; // the script runs on the game thread only
    const std::string_view name = NameOf(number);
    if (name == "time since last update")
        jump.Start(number, g_memory.Read<float>(number + NumberValue));
    else if (name == "vertical difference last update")
        jump.InAir(g_memory.Read<float>(number + NumberValue));
    else if (name == "gravity velocity")
    {
        const float gravity = g_memory.Read<float>(number + NumberValue), kept = jump.Gravity(gravity);
        if (kept != gravity)
            g_memory.Write<float>(number + NumberValue, kept);
    }
}
#endif
