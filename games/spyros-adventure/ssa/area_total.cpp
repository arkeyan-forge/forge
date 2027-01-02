// Dragon's Peak's Completion star in Chapter Select [SSA] (area_total.h): the level's record asks for the 8 areas of the
// disc's level table, the level holds 6. The game refills the total from the table when it loads a slot and does not
// save it, so it is corrected in the record each time the level's stats are asked for; the results are left alone.
#include "area_total.h"
#include "game_hooks.h"
#include "memory.h"
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_Progress_LevelStats
PPC_EXTERN_FUNC(GAME_FUNC_Progress_FindRecord);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Find);
PPC_EXTERN_FUNC(GAME_FUNC_Ref_Release);

PPC_FUNC_IMPL(GAME_IMP(Progress_LevelStats));
PPC_FUNC(GAME_HOOK(Progress_LevelStats))
{
    const uint32_t level = ctx.r4.u32;
    if (level == ssaprogress::DragonsPeak)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        const uint32_t out = ctx.r1.u32 + 80;
        ctx.r5.u64 = level;
        ctx.r4.u64 = ctx.r3.u64;
        ctx.r3.u64 = out;
        GAME_FUNC_Progress_FindRecord(ctx, base);
        const uint32_t record = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
        if (record != 0)
        {
            ctx.r3.u64 = out;
            ctx.r4.u64 = record;
            ctx.r5.u64 = game::AreaTotalProperty;
            GAME_FUNC_Property_Find(ctx, base);
            // The value: its type (1: an integer) at +12, then the integer.
            const uint32_t property = g_memory.Read<uint32_t>(out);
            if (property != 0 && g_memory.Read<uint32_t>(property + 12) == 1)
            {
                const uint32_t total = g_memory.Read<uint32_t>(property + 16);
                if (const uint32_t right = ssaprogress::AreaTotal(level, total); right != total)
                    g_memory.Write<uint32_t>(property + 16, right);
            }
        }
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
    }
    GAME_IMP(Progress_LevelStats)(ctx, base);
}
#endif
