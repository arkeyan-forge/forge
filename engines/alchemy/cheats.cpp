// [<game>] cheats [Alchemy] (docs/runtime/host/cheats.md): hooks that change what the game reads while a cheat is on,
// never what it saves. Each is compiled in only for a game whose addresses.h names its function.
// - Invincible: the damage filter of the game's debug god mode (GAME_HOOK_GodModeDamageFilter) zeroes a hit on a player
//   hero when its flag byte (game::GodModeFlag) is set; the hook sets the byte from the cheat before each hit.
// - Infinite gold: the player stat change (GAME_HOOK_PlayerStatChange: r4 the stat, r7 the mode, f1 the amount) adds 0
//   instead of a negative amount to the gold stat, then sets the gold stat to game::GoldCap through the same function,
//   so the HUD and the figure's next save see it (cheat_rules.h); its variant with an explicit cap
//   (GAME_HOOK_PlayerStatChangeCapped) takes the same arguments.
// - XP and gold multiplier: the same stat change multiplies a gain of the XP stat (game::XpStat) or the gold stat.
// - Every gate open: the script native testSkylanderElement (GAME_HOOK_TestSkylanderElement: entity r3, element r4, the
//   true and false answers' bytes r5 and r6) answers "matches" after the game's own test. Only the scripts ask it: the
//   native code's element bonuses read the element elsewhere.
#include "cheat_rules.h"
#include "game_hooks.h"
#include "host/cheats.h"
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_GodModeDamageFilter
PPC_FUNC_IMPL(GAME_IMP(GodModeDamageFilter));
PPC_FUNC(GAME_HOOK(GodModeDamageFilter))
{
    PPC_STORE_U8(game::GodModeFlag, cheats::On(cheats::Invincible) ? 1 : 0);
    GAME_IMP(GodModeDamageFilter)(ctx, base);
}
#endif

#if defined(GAME_HOOK_PlayerStatChange) || defined(GAME_HOOK_PlayerStatChangeCapped)
namespace
{
    template <typename Change>
    void ChangeStat(PPCContext& ctx, uint8_t* base, Change change)
    {
        if (const uint32_t factor = cheats::ActiveMultiplier(); factor != 1)
            ctx.f1.f64 = alchemy::Multiplied(ctx.r4.u32, ctx.r7.u32, ctx.f1.f64, game::XpStat, game::GoldStat, factor);
        if (!cheats::On(cheats::Gold) || !alchemy::FillGold(ctx.r4.u32, game::GoldStat))
        {
            change(ctx, base);
            return;
        }
        if (alchemy::KeepGold(ctx.r4.u32, ctx.r7.u32, ctx.f1.f64, game::GoldStat))
            ctx.f1.f64 = 0.0;
        PPCContext fill = ctx;
        change(ctx, base);
        // The caller keeps the first call's registers; the set only moves the stat itself.
        fill.r7.u64 = alchemy::StatSet;
        fill.f1.f64 = double(game::GoldCap);
        change(fill, base);
    }
}
#endif

#ifdef GAME_HOOK_PlayerStatChange
PPC_FUNC_IMPL(GAME_IMP(PlayerStatChange));
PPC_FUNC(GAME_HOOK(PlayerStatChange)) { ChangeStat(ctx, base, GAME_IMP(PlayerStatChange)); }
#endif

#ifdef GAME_HOOK_PlayerStatChangeCapped
PPC_FUNC_IMPL(GAME_IMP(PlayerStatChangeCapped));
PPC_FUNC(GAME_HOOK(PlayerStatChangeCapped)) { ChangeStat(ctx, base, GAME_IMP(PlayerStatChangeCapped)); }
#endif

#ifdef GAME_HOOK_TestSkylanderElement
PPC_FUNC_IMPL(GAME_IMP(TestSkylanderElement));
PPC_FUNC(GAME_HOOK(TestSkylanderElement))
{
    const uint32_t matches = ctx.r5.u32, differs = ctx.r6.u32;
    GAME_IMP(TestSkylanderElement)(ctx, base);
    if (cheats::On(cheats::Gates) && matches != 0 && differs != 0)
    {
        PPC_STORE_U8(matches, 1);
        PPC_STORE_U8(differs, 0);
    }
}
#endif
