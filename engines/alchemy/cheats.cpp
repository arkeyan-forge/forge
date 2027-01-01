// [<game>] cheats [Alchemy] (docs/runtime/host/cheats.md): hooks that change what the game reads while a cheat is on,
// never what it saves. Each is compiled in only for a game whose addresses.h names its function.
// - Invincible: the damage filter of the game's debug god mode (GAME_HOOK_GodModeDamageFilter) zeroes a hit on a player
//   hero when its flag byte (game::GodModeFlag) is set; the hook sets the byte from the cheat before each hit, for a
//   player's Skylander or vehicle only (cheat_rules.h, GodMode; GAME_ACTOR_PLAYER: the offset of an actor's player, 0
//   for a minion, and the next word has bit 8 for a vehicle).
// - Infinite gold: the player stat change (GAME_HOOK_PlayerStatChange: r4 the stat, r7 the mode, f1 the amount) adds 0
//   instead of a negative amount to the gold stat, then sets the gold stat to game::GoldCap through the same function,
//   so the HUD and the figure's next save see it (cheat_rules.h); its variant with an explicit cap
//   (GAME_HOOK_PlayerStatChangeCapped) takes the same arguments.
// - XP and gold multiplier: the same stat change multiplies a gain of the XP stat (game::XpStat) or the gold stat. Where
//   the disc's scripts award XP and gold (Giants, Trap Team), the script variables they write (GAME_HOOK_ScriptValue_Set)
//   and read (GAME_HOOK_ScriptValue_Get) show the award macros' steps (cheat_rules.h, ScriptAwards). The XP lock takes
//   the same path: XP times 0 (cheats::XpFactor).
// - Every gate open: the script native testSkylanderElement (GAME_HOOK_TestSkylanderElement: entity r3, element r4, the
//   true and false answers' bytes r5 and r6) answers "matches" after the game's own test. Only the scripts ask it: the
//   native code's element bonuses read the element elsewhere.
// - Revive: the portal's Load step (GAME_HOOK_MagicMomentLoad) sends a Skylander put back with no health to "Dead" (the
//   "pick another one" prompt) for the rest of the level. Before it runs, a Skylander out of health gets its full health:
//   Swap Force's character through the game's own revive (the character's virtual game::CharacterReviveSlot: fraction f1,
//   1.0), which its Load step calls itself in some game modes; SuperChargers' and Imaginators' figure gets its health
//   fraction (GAME_MAGIC_MOMENT_HEALTH_FRACTION: the stats its virtual game::CharacterStatsSlot returns, the fraction at
//   game::StatsHealthFraction, what its virtual game::CharacterHealthSlot reads) set to 1.
#include "cheat_rules.h"
#include "dialogue_skip.h"
#include "game_hooks.h"
#include "host/cheats.h"
#include "host/toybox.h"
#include <bit>
#include <cstdio>
#include "memory.h"
#include "script_names.h"
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_GodModeDamageFilter
PPC_FUNC_IMPL(GAME_IMP(GodModeDamageFilter));
PPC_FUNC(GAME_HOOK(GodModeDamageFilter))
{
    bool on = cheats::On(cheats::Invincible);
#ifdef GAME_ACTOR_PLAYER
    if (const uint32_t victim = PPC_LOAD_U32(ctx.r3.u32); victim != 0)
        on = alchemy::GodMode(
            on, PPC_LOAD_U32(victim + GAME_ACTOR_PLAYER) != 0, (PPC_LOAD_U32(victim + GAME_ACTOR_PLAYER + 4) & 8) != 0);
#endif
    PPC_STORE_U8(game::GodModeFlag, on ? 1 : 0);
    GAME_IMP(GodModeDamageFilter)(ctx, base);
}
#endif

#if defined(GAME_HOOK_PlayerStatChange) || defined(GAME_HOOK_PlayerStatChangeCapped)
namespace
{
    template <typename Change>
    void ChangeStat(PPCContext& ctx, uint8_t* base, Change change)
    {
        if (cheats::GainsChanged())
            ctx.f1.f64 = alchemy::Multiplied(ctx.r4.u32, ctx.r7.u32, ctx.f1.f64, game::XpStat, game::GoldStat,
                cheats::XpFactor(), cheats::ActiveMultiplier());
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

#ifdef GAME_HOOK_MagicMomentLoad
namespace
{
    // Revive: the portal's Load step (GAME_HOOK_MagicMomentLoad, the magic moment r3) checks the Skylander that comes in
    // and sends one out of health back to "Dead"; before it runs, a Skylander out of health gets its full health.
    void ReviveArriving(PPCContext& ctx, uint8_t* base, uint32_t character)
    {
        const uint32_t vtable = PPC_LOAD_U32(character);
        const PPCContext saved = ctx;
#ifdef GAME_MAGIC_MOMENT_HEALTH_FRACTION
        ctx.r3.u64 = character;
        PPC_CALL_INDIRECT_FUNC(PPC_LOAD_U32(vtable + game::CharacterHealthSlot));
        const float health = float(ctx.f1.f64);
        ctx.r3.u64 = character;
        PPC_CALL_INDIRECT_FUNC(PPC_LOAD_U32(vtable + game::CharacterStatsSlot));
        const uint32_t stats = ctx.r3.u32;
        ctx = saved;
        if (stats == 0 || !alchemy::OutOfHealth(health))
            return;
        PPC_STORE_U32(stats + game::StatsHealthFraction, std::bit_cast<uint32_t>(1.0f));
        fprintf(stderr, "[cheats] revive: a Skylander out of health comes back with its full health\n");
#else
        if (!alchemy::OutOfHealth(PPC_LOAD_U8(character + game::CharacterAlive) != 0,
                int32_t(PPC_LOAD_U32(character + game::CharacterHealth))))
            return;
        ctx.r3.u64 = character;
        ctx.f1.f64 = 1.0;
        ctx.r5.u64 = 1;
        PPC_CALL_INDIRECT_FUNC(PPC_LOAD_U32(vtable + game::CharacterReviveSlot));
        ctx = saved;
        fprintf(stderr, "[cheats] revive: a Skylander out of health comes back with %d health\n",
            int32_t(PPC_LOAD_U32(character + game::CharacterHealth)));
#endif
        ToyboxRevived();
    }
}

PPC_FUNC_IMPL(GAME_IMP(MagicMomentLoad));
PPC_FUNC(GAME_HOOK(MagicMomentLoad))
{
    const uint32_t character = PPC_LOAD_U32(ctx.r3.u32 + game::MagicMomentCharacter);
    if (cheats::On(cheats::Revive) && character != 0)
        ReviveArriving(ctx, base, character);
    GAME_IMP(MagicMomentLoad)(ctx, base);
}
#endif

#if defined(GAME_HOOK_ScriptValue_Set) && defined(GAME_HOOK_ScriptValue_Get)
namespace
{
    using Award = alchemy::ScriptAwards::Name;

    // A name the awards watch; once seen, its interned pointer matches without reading the name again.
    struct WatchedName
    {
        std::string_view text;
        Award name;
        uint32_t pointer = 0;

        bool Is(uint32_t candidate)
        {
            if (candidate == pointer && pointer != 0)
                return true;
            if (!alchemy::ScriptNameIs(candidate, text, game::ScriptNameOffset))
                return false;
            pointer = candidate;
            return true;
        }
    };

    WatchedName g_watched[] = { { "amount", Award::Amount }, { "loot collected", Award::LootCollected },
        { "exp value", Award::ExpValue } };
    alchemy::ScriptAwards g_awards;

    Award NameOf(uint32_t record)
    {
        const uint32_t pointer = g_memory.Read<uint32_t>(record + alchemy::ValueName);
        for (WatchedName& watched : g_watched)
            if (watched.Is(pointer))
                return watched.name;
        return Award::Other;
    }

    // After the script wrote its record (`old` the value before).
    void Written(uint32_t record, uint32_t old)
    {
        if (!cheats::GainsChanged())
            return;
        const int32_t value = int32_t(g_memory.Read<uint32_t>(record + alchemy::ValueWord));
        const alchemy::ScriptAwards::Write write = g_awards.Written(
            NameOf(record), record, int32_t(old), value, cheats::XpFactor(), cheats::ActiveMultiplier());
        if (write.amountRecord != 0)
            g_memory.Write<uint32_t>(write.amountRecord + alchemy::ValueWord, uint32_t(write.amount));
        if (write.value != value)
            g_memory.Write<uint32_t>(record + alchemy::ValueWord, uint32_t(write.value));
    }
}

void alchemy::ScriptValueWritten(uint32_t record, uint32_t old) { Written(record, old); }

// Read a variable: sub(record**) in Trap Team, which passes script arguments by reference; sub(record, int*) in Giants.
PPC_FUNC_IMPL(GAME_IMP(ScriptValue_Get));
PPC_FUNC(GAME_HOOK(ScriptValue_Get))
{
    if (cheats::GainsChanged())
    {
        const uint32_t record = game::ScriptArgumentsByReference ? g_memory.Read<uint32_t>(ctx.r3.u32) : ctx.r3.u32;
        g_awards.Read(NameOf(record));
    }
    GAME_IMP(ScriptValue_Get)(ctx, base);
}

#if !(defined(GAME_HOOK_Sound_Play) && defined(GAME_HOOK_Sound_Stop))
// The games without the dialogue skip's own hook (engines/alchemy/dialogue_skip.cpp): sub(record, const int* value).
PPC_FUNC_IMPL(GAME_IMP(ScriptValue_Set));
PPC_FUNC(GAME_HOOK(ScriptValue_Set))
{
    const uint32_t record = ctx.r3.u32, old = g_memory.Read<uint32_t>(record + alchemy::ValueWord);
    GAME_IMP(ScriptValue_Set)(ctx, base);
    Written(record, old);
}
#endif
#endif
