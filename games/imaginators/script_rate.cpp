// The Sky Fortress wrecking ball at a frame rate above 30 (#134) [Imaginators]: script_rate.h.
#include "script_rate.h"
#include "game_hooks.h"
#include "kernel/video.h"
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_ScriptUpdateNode) && defined(GAME_HOOK_InputListenerUpdate)
PPC_FUNC_IMPL(GAME_IMP(ScriptUpdateNode));
// (update node, f1 the frame time) -> void.
PPC_FUNC(GAME_HOOK(ScriptUpdateNode))
{
    if (FrameScale() >= 1.0f)
        GAME_IMP(ScriptUpdateNode)(ctx, base);
    else
        imaginators::wreckingball::UpdateNode(
            ctx.r3.u32, float(ctx.f1.f64), [&] { GAME_IMP(ScriptUpdateNode)(ctx, base); });
}

PPC_FUNC_IMPL(GAME_IMP(InputListenerUpdate));
// (input listener) -> void.
PPC_FUNC(GAME_HOOK(InputListenerUpdate))
{
    if (FrameScale() >= 1.0f)
        GAME_IMP(InputListenerUpdate)(ctx, base);
    else
        imaginators::wreckingball::UpdateListener(ctx.r3.u32, [&] { GAME_IMP(InputListenerUpdate)(ctx, base); });
}
#endif
