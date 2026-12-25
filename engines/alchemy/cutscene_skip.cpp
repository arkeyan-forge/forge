// A cutscene seen for the first time skips as a seen one does [Alchemy] [SwapForce]
// (docs/engines/alchemy/dialogue_skip.md, "Swap Force").
//
// GAME_HOOK_CutsceneSkipAllowed answers whether the skip button may end the playing cutscene: yes once the save has seen
// it or gone past its zone, no on a first viewing. Answering yes lets Y end any cutscene through the game's own skip,
// the path a replay takes; the same answer on both computers online.
#include "game_hooks.h"
#include <atomic>
#include <cstdio>
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_CutsceneSkipAllowed
PPC_FUNC_IMPL(GAME_IMP(CutsceneSkipAllowed));
PPC_FUNC(GAME_HOOK(CutsceneSkipAllowed))
{
    static std::atomic<bool> allowing{ false }; // asked again each frame the skip prompt can show: log the change only
    GAME_IMP(CutsceneSkipAllowed)(ctx, base);
    const bool seen = (ctx.r3.u32 & 0xFF) != 0;
    if (!seen && !allowing.exchange(true))
        fprintf(stderr, "[cutscene] first viewing: the skip button may end it\n");
    else if (seen)
        allowing = false;
    ctx.r3.u64 = 1;
}
#endif
