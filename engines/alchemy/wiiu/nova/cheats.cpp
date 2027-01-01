// [<game>] cheats (docs/runtime/host/cheats.md), with the Xbox 360 editions' rules (engines/alchemy/cheats.cpp).
#include "host/cheats.h"
#include "alchemy/cheat_rules.h"
#include "alchemy/wiiu/engine.h"
#include "host/toybox.h"
#include "wiiu/guest.h"
#include <cstdio>

namespace
{
    constexpr uint32_t Experience = 11, CoinCount = 13; // ePSK_ToyPrimary_ExperienceAmount, ePSK_ToyPrimary_CoinCount
    constexpr double CoinCap = 65000; // the most a figure's gold field holds
    constexpr uint32_t PortalHealth = 0x18; // the health a figure came with, 0 to 1, in its record of the portal

    // (game state, key, player, value f1, how to write it r6): every gain and every purchase.
    void ChangeStat(PPCContext& ctx, uint8_t* base, PPCFunc* change)
    {
        if (cheats::GainsChanged())
            ctx.f1.f64 = alchemy::Multiplied(ctx.r4.u32, ctx.r6.u32, ctx.f1.f64, Experience, CoinCount,
                cheats::XpFactor(), cheats::ActiveMultiplier());
        if (!cheats::On(cheats::Gold) || !alchemy::FillGold(ctx.r4.u32, CoinCount))
        {
            change(ctx, base);
            return;
        }
        if (alchemy::KeepGold(ctx.r4.u32, ctx.r6.u32, ctx.f1.f64, CoinCount))
            ctx.f1.f64 = 0.0;
        PPCContext fill = ctx;
        change(ctx, base);
        // The caller keeps the first call's registers; the set only moves the stat itself.
        fill.r6.u64 = alchemy::StatSet;
        fill.f1.f64 = CoinCap;
        change(fill, base);
    }

    // What the game's own function `test` says of an actor.
    bool Ask(PPCContext& ctx, uint8_t* base, const char* test, uint32_t actor)
    {
        const uint32_t function = wiiu::SymbolAddress(test);
        return function != 0 && actor != 0 && wiiu::CallGuest(ctx, base, function, { actor }) != 0;
    }

    // Swap Force's actors have no getPlayer, only their player's number (-1: none) and whether the game drives them.
    bool HasPlayerNumber(uint32_t actor)
    {
        static const uint32_t number = alchemy::FieldOffset("k_mPlayerId__Q2_6CActor10MetaFields"),
                              driven = alchemy::FieldOffset("k_mAIControlled__Q2_6CActor10MetaFields");
        return number != 0 && actor != 0 && g_memory.Read<int32_t>(actor + number) >= 0 &&
               g_memory.Read<uint8_t>(actor + driven) == 0;
    }

    // On the thread that brings a Skylander in, while "Revive" is on.
    thread_local bool t_arriving = false;

    void Arriving(PPCContext& ctx, uint8_t* base, PPCFunc* step)
    {
        const bool outer = t_arriving;
        t_arriving = cheats::On(cheats::Revive);
        step(ctx, base);
        t_arriving = outer;
    }
}

// (damage in progress, its victim first): the debug god mode's test (cheat_rules.h, GodMode).
WIIU_ORIGINAL(HandleDamageModificationViaGeneric__19CActorProcessDamageFv);
WIIU_HOOK(HandleDamageModificationViaGeneric__19CActorProcessDamageFv)
{
    const uint32_t victim = g_memory.Read<uint32_t>(ctx.r3.u32);
    const bool on = cheats::On(cheats::Invincible);
    const bool player = on && (Ask(ctx, base, "getPlayer__6CActorCFv", victim) || HasPlayerNumber(victim));
    const bool vehicle = on && Ask(ctx, base, "IsPlayerVehicle__6CActorCFv", victim);
    if (const uint32_t flag = wiiu::SymbolAddress("mGodMode__6CActor"); flag != 0)
        g_memory.Write<uint8_t>(flag, alchemy::GodMode(on, player, vehicle) ? 1 : 0);
    WIIU_CALL_ORIGINAL(HandleDamageModificationViaGeneric__19CActorProcessDamageFv);
}

WIIU_ORIGINAL(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteType);
WIIU_HOOK(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteType)
{
    ChangeStat(ctx, base, wiiu_original_set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteType);
}

// The same with a cap in f2.
WIIU_ORIGINAL(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteTypeT3);
WIIU_HOOK(set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteTypeT3)
{
    ChangeStat(ctx, base, wiiu_original_set__10CGameStateF15EPlayerStateKey9EPlayerIdf10EWriteTypeT3);
}

// The actor made for a Skylander put on the portal takes its health from the figure, then the portal's Load step reads it
// again and sends one that has none left to "Dead" (the "pick another one" prompt). With "Revive", what they read is filled
// first; a two-part Skylander reads both its parts here.
WIIU_ORIGINAL(changePortalData__6CActorFP20CCharacterPortalData);
WIIU_HOOK(changePortalData__6CActorFP20CCharacterPortalData)
{
    Arriving(ctx, base, wiiu_original_changePortalData__6CActorFP20CCharacterPortalData);
}

WIIU_ORIGINAL(doLoad__12CMagicMomentFv);
WIIU_HOOK(doLoad__12CMagicMomentFv) { Arriving(ctx, base, wiiu_original_doLoad__12CMagicMomentFv); }

// (figure) -> f1; the figure's record of the portal is still in r3.
WIIU_ORIGINAL(getHealthPercent__20CCharacterPortalDataCFv);
WIIU_HOOK(getHealthPercent__20CCharacterPortalDataCFv)
{
    WIIU_CALL_ORIGINAL(getHealthPercent__20CCharacterPortalDataCFv);
    if (!t_arriving || ctx.r3.u32 == 0 || !alchemy::OutOfHealth(float(ctx.f1.f64)))
        return;
    g_memory.Write<float>(ctx.r3.u32 + PortalHealth, 1.0f);
    ctx.f1.f64 = 1.0;
    fprintf(stderr, "[cheats] revive: a Skylander out of health comes back with its full health\n");
    ToyboxRevived();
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
