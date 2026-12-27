// [superchargers_wiiu] cheats (docs/runtime/host/cheats.md): they change what the game reads, never what it saves.
#include "host/cheats.h"
#include "alchemy/cheat_rules.h"
#include "wiiu/guest.h"

namespace
{
    constexpr uint32_t CoinCount = 13; // ePSK_ToyPrimary_CoinCount
}

// The debug god mode's test: it keeps the heroes from a hit.
WIIU_ORIGINAL(HandleDamageModificationViaGeneric__19CActorProcessDamageFv);
WIIU_HOOK(HandleDamageModificationViaGeneric__19CActorProcessDamageFv)
{
    if (const uint32_t flag = wiiu::SymbolAddress("mGodMode__6CActor"); flag != 0)
        g_memory.Write<uint8_t>(flag, cheats::On(cheats::Invincible) ? 1 : 0);
    WIIU_CALL_ORIGINAL(HandleDamageModificationViaGeneric__19CActorProcessDamageFv);
}

// (game state, key, player, value f1, how to write it r6): every gain and every purchase; the second has a cap in f2.
WIIU_ORIGINAL(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteType);
WIIU_HOOK(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteType)
{
    if (cheats::On(cheats::Gold) && alchemy::KeepGold(ctx.r4.u32, ctx.r6.u32, ctx.f1.f64, CoinCount))
        ctx.f1.f64 = 0.0;
    WIIU_CALL_ORIGINAL(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteType);
}

WIIU_ORIGINAL(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteTypeT3);
WIIU_HOOK(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteTypeT3)
{
    if (cheats::On(cheats::Gold) && alchemy::KeepGold(ctx.r4.u32, ctx.r6.u32, ctx.f1.f64, CoinCount))
        ctx.f1.f64 = 0.0;
    WIIU_CALL_ORIGINAL(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteTypeT3);
}

// (entity, element, the byte for "it matches", the byte for "it does not", ...): what an elemental gate's script asks.
WIIU_ORIGINAL(testSkylanderElement__18CMacroSystemsNodesSFP7CEntity12EElementTypeRbT3bT5);
WIIU_HOOK(testSkylanderElement__18CMacroSystemsNodesSFP7CEntity12EElementTypeRbT3bT5)
{
    const uint32_t matches = ctx.r5.u32, differs = ctx.r6.u32;
    WIIU_CALL_ORIGINAL(testSkylanderElement__18CMacroSystemsNodesSFP7CEntity12EElementTypeRbT3bT5);
    if (cheats::On(cheats::Gates) && matches != 0 && differs != 0)
    {
        g_memory.Write<uint8_t>(matches, 1);
        g_memory.Write<uint8_t>(differs, 0);
    }
}
