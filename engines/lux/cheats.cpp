// [<game>] cheats [Lux] [SSA] (docs/runtime/host/cheats.md): hooks that change what the game reads while a cheat is on,
// never what it saves. Each is compiled in only when the game's addresses.h names its function.
// - Invincible: a Character's hit handler (GAME_HOOK_Character_OnHit) returns at once when the character's flags have
//   the invulnerable bit, the one PlayerInvincibleTrigger sets; for a player-controlled character the hook sets it for
//   the call and puts the flags back.
// - Infinite gold: Property::Subtract (GAME_HOOK_Property_Subtract) is skipped for the gold property, and a gold gain
//   (GAME_HOOK_Character_AddGold) adds game::GoldCap, which the game's own cap turns into a full purse.
// - XP and gold multiplier: a positive amount of Character_AddGold (Infinite gold off) and Character_AddXp
//   (GAME_HOOK_Character_AddXp), times cheats::ActiveMultiplier(); XP times 0 with the XP lock (cheats::XpFactor).
// - Every gate open: an elemental gate's update (GAME_HOOK_ElementalGate_Update) opens when its element is the player's
//   entry of the element table; the table holds the gate's element for the call only.
// - Every level open: the chapter select's refresh (GAME_HOOK_ChapterSelect_Refresh) asks the story flags
//   (GAME_HOOK_StoryFlag_Get) whether each level was reached; inside it the answer is yes. The other readers of those
//   flags (Continue, the hub) get the real answer.
#include "game_hooks.h"
#include "host/cheats.h"
#include <ppc_config.h>
#include <ppc_context.h>

namespace
{
    // Read and written by the game's own thread, inside ChapterSelect_Refresh.
    [[maybe_unused]] thread_local bool t_chapterSelect = false;
}

#if defined(GAME_HOOK_Character_OnHit) && defined(GAME_FUNC_Character_IsPlayer)
PPC_EXTERN_FUNC(GAME_FUNC_Character_IsPlayer);
PPC_FUNC_IMPL(GAME_IMP(Character_OnHit));
PPC_FUNC(GAME_HOOK(Character_OnHit))
{
    const uint32_t character = ctx.r3.u32;
    bool shield = false;
    if (cheats::On(cheats::Invincible) && character != 0)
    {
        const PPCContext saved = ctx;
        GAME_FUNC_Character_IsPlayer(ctx, base);
        shield = (ctx.r3.u32 & 0xFF) != 0;
        ctx = saved;
    }
    const uint32_t flags = PPC_LOAD_U32(character + game::CharacterFlags);
    if (shield)
        PPC_STORE_U32(character + game::CharacterFlags, flags | game::CharacterInvulnerable);
    GAME_IMP(Character_OnHit)(ctx, base);
    if (shield && (flags & game::CharacterInvulnerable) == 0)
        PPC_STORE_U32(character + game::CharacterFlags,
            PPC_LOAD_U32(character + game::CharacterFlags) & ~game::CharacterInvulnerable);
}
#endif

#ifdef GAME_HOOK_Property_Subtract
// r3: the property's handle (the value's node + 16; its key, the name's hash, just before it).
PPC_FUNC_IMPL(GAME_IMP(Property_Subtract));
PPC_FUNC(GAME_HOOK(Property_Subtract))
{
    const uint32_t property = PPC_LOAD_U32(ctx.r3.u32);
    if (cheats::On(cheats::Gold) && property != 0 && PPC_LOAD_U32(property - 4) == game::GoldProperty)
        return;
    GAME_IMP(Property_Subtract)(ctx, base);
}
#endif

#ifdef GAME_HOOK_Character_AddGold
// r4: the amount added (AddGold caps the gold at game::GoldCap).
PPC_FUNC_IMPL(GAME_IMP(Character_AddGold));
PPC_FUNC(GAME_HOOK(Character_AddGold))
{
    if (cheats::On(cheats::Gold))
        ctx.r4.u64 = game::GoldCap;
    else if (ctx.r4.s32 > 0)
        ctx.r4.u64 = uint32_t(ctx.r4.s32) * cheats::ActiveMultiplier();
    GAME_IMP(Character_AddGold)(ctx, base);
}
#endif

#ifdef GAME_HOOK_Character_AddXp
// r4: the experience added (a pickup, a quest's reward); the game caps it.
PPC_FUNC_IMPL(GAME_IMP(Character_AddXp));
PPC_FUNC(GAME_HOOK(Character_AddXp))
{
    if (ctx.r4.s32 > 0)
        ctx.r4.u64 = uint32_t(ctx.r4.s32) * cheats::XpFactor();
    GAME_IMP(Character_AddXp)(ctx, base);
}
#endif

#ifdef GAME_HOOK_ElementalGate_Update
PPC_FUNC_IMPL(GAME_IMP(ElementalGate_Update));
PPC_FUNC(GAME_HOOK(ElementalGate_Update))
{
    if (!cheats::On(cheats::Gates))
    {
        GAME_IMP(ElementalGate_Update)(ctx, base);
        return;
    }
    const uint32_t element = PPC_LOAD_U32(ctx.r3.u32 + game::GateElement);
    uint32_t table[game::ElementCount];
    for (uint32_t i = 0; i < game::ElementCount; i++)
    {
        table[i] = PPC_LOAD_U32(game::ElementTable + 4 * i);
        PPC_STORE_U32(game::ElementTable + 4 * i, element);
    }
    GAME_IMP(ElementalGate_Update)(ctx, base);
    for (uint32_t i = 0; i < game::ElementCount; i++)
        PPC_STORE_U32(game::ElementTable + 4 * i, table[i]);
}
#endif

#if defined(GAME_HOOK_ChapterSelect_Refresh) && defined(GAME_HOOK_StoryFlag_Get)
PPC_FUNC_IMPL(GAME_IMP(ChapterSelect_Refresh));
PPC_FUNC(GAME_HOOK(ChapterSelect_Refresh))
{
    t_chapterSelect = cheats::On(cheats::Levels);
    GAME_IMP(ChapterSelect_Refresh)(ctx, base);
    t_chapterSelect = false;
}

PPC_FUNC_IMPL(GAME_IMP(StoryFlag_Get));
PPC_FUNC(GAME_HOOK(StoryFlag_Get))
{
    GAME_IMP(StoryFlag_Get)(ctx, base);
    if (t_chapterSelect)
        ctx.r3.u64 = 1;
}
#endif
