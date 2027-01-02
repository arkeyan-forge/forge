// Spyro's Adventure: "Gotta buy them all" (purchase all upgrades for any one Skylander). The game compares the whole
// upgrade word when an upgrade is bought, so a figure with another Skylander of its element in the save never matched
// (#729), and it never looks at a figure that has nothing left to buy. Here both are looked at by the upgrade bits.
#include "game_hooks.h"
#include "memory.h"
#include "upgrades.h"
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_Upgrade_Buy) && defined(GAME_HOOK_Progress_FigureArrived)
PPC_EXTERN_FUNC(GAME_FUNC_Progress_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Progress_Owns);
PPC_EXTERN_FUNC(GAME_FUNC_Handle_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Find);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Value);
PPC_EXTERN_FUNC(GAME_FUNC_Ref_Release);
PPC_EXTERN_FUNC(GAME_FUNC_Achievements_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Achievements_Award);

namespace
{
    constexpr uint32_t AllUpgradesAchievement = 28;

    // The upgrade word of a character's figure, 0 when it has none. Moves r1 and the argument registers.
    uint32_t UpgradeWord(PPCContext& ctx, uint8_t* base, uint32_t character)
    {
        const uint32_t out = ctx.r1.u32 + 80, found = ctx.r1.u32 + 88;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        g_memory.Write<uint32_t>(found, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = character + 300;
        GAME_FUNC_Handle_Get(ctx, base);
        const uint32_t table = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
        uint32_t word = 0;
        if (table != 0)
        {
            ctx.r3.u64 = found;
            ctx.r4.u64 = table;
            ctx.r5.u64 = game::UpgradesProperty;
            GAME_FUNC_Property_Find(ctx, base);
            if (const uint32_t property = g_memory.Read<uint32_t>(found); property != 0)
            {
                ctx.r3.u64 = property + 12;
                GAME_FUNC_Property_Value(ctx, base);
                word = ctx.r3.u32;
            }
        }
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        return word;
    }

    // Awards the achievement, as the game does, when the save owns the figure and it has every upgrade. The kernel keeps
    // and shows an achievement once (kernel/xam_achievements.cpp), so awarding it again does nothing more.
    void AwardIfComplete(PPCContext& ctx, uint8_t* base, uint32_t characterReference)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        g_memory.Write<uint32_t>(ctx.r1.u32, saved.r1.u32);
        const uint32_t character = g_memory.Read<uint32_t>(characterReference);
        if (character != 0 && ssaupgrades::Complete(UpgradeWord(ctx, base, character)))
        {
            GAME_FUNC_Progress_Get(ctx, base);
            ctx.r4.u64 = characterReference;
            GAME_FUNC_Progress_Owns(ctx, base);
            if ((ctx.r3.u32 & 0xFF) != 0)
            {
                GAME_FUNC_Achievements_Get(ctx, base);
                if (g_memory.Read<uint8_t>(ctx.r3.u32 + game::AchievementsReady) != 0)
                {
                    ctx.r4.u64 = AllUpgradesAchievement;
                    GAME_FUNC_Achievements_Award(ctx, base);
                }
            }
        }
        ctx = saved;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Upgrade_Buy));
PPC_FUNC(GAME_HOOK(Upgrade_Buy))
{
    const uint32_t characterReference = ctx.r3.u32;
    GAME_IMP(Upgrade_Buy)(ctx, base);
    if (ctx.r3.u32 == 0) // bought
        AwardIfComplete(ctx, base, characterReference);
}

PPC_FUNC_IMPL(GAME_IMP(Progress_FigureArrived));
PPC_FUNC(GAME_HOOK(Progress_FigureArrived))
{
    const uint32_t characterReference = ctx.r4.u32;
    GAME_IMP(Progress_FigureArrived)(ctx, base);
    AwardIfComplete(ctx, base, characterReference);
}

#endif
