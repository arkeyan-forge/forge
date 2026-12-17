// [<game>] cheats [Alchemy] (docs/runtime/host/cheats.md): hooks that change what the game reads while a cheat is on,
// never what it saves. Each is compiled in only for a game whose addresses.h names its function.
// - Invincible: the damage filter of the game's debug god mode (GAME_HOOK_GodModeDamageFilter) zeroes a hit on a player
//   hero when its flag byte (game::GodModeFlag) is set; the hook sets the byte from the cheat before each hit.
// - Infinite gold: the player stat change (GAME_HOOK_PlayerStatChange: r4 the stat, r7 the mode, f1 the amount) adds 0
//   instead of a negative amount to the gold stat (cheat_rules.h); its variant with an explicit cap
//   (GAME_HOOK_PlayerStatChangeCapped) takes the same arguments.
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

#ifdef GAME_HOOK_PlayerStatChange
PPC_FUNC_IMPL(GAME_IMP(PlayerStatChange));
PPC_FUNC(GAME_HOOK(PlayerStatChange))
{
    if (cheats::On(cheats::Gold) && alchemy::KeepGold(ctx.r4.u32, ctx.r7.u32, ctx.f1.f64, game::GoldStat))
        ctx.f1.f64 = 0.0;
    GAME_IMP(PlayerStatChange)(ctx, base);
}
#endif

#ifdef GAME_HOOK_PlayerStatChangeCapped
PPC_FUNC_IMPL(GAME_IMP(PlayerStatChangeCapped));
PPC_FUNC(GAME_HOOK(PlayerStatChangeCapped))
{
    if (cheats::On(cheats::Gold) && alchemy::KeepGold(ctx.r4.u32, ctx.r7.u32, ctx.f1.f64, game::GoldStat))
        ctx.f1.f64 = 0.0;
    GAME_IMP(PlayerStatChangeCapped)(ctx, base);
}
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
