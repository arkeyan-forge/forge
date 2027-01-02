// Imaginite chests added from the launcher (launcher #152; games/imaginators/imaginators/docs/research.md, "The chest pile";
// host/collection/chests.h for the two files). The launcher asks for chests of each kind for the slot played last
// (chests_add.txt); the next time that slot enters the Academy, each chest is added through the game's own in-game chest
// award, its type and variant swapped for the kind's in the two calls that make the chest (the loot roll and the id), so
// the game rolls the loot, adds the chest to the pile and saves it itself. chests.txt tells the launcher the slot and its
// pile each time a zone of a game is entered.
#include "chest_pile.h"
#include "game.h"
#include "game_hooks.h"
#include "host/collection/progress.h"
#include "imaginators.h"
#include <atomic>
#include <cstdio>
#include <mutex>
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_ZONE_ENTERED
PPC_EXTERN_FUNC(GAME_FUNC_Chests_AwardInGame);

namespace
{
    using imaginators::ChestKind;

    std::atomic<int> g_slot{ -1 };
    // The kind being added, on the game thread that adds it: the two hooks below change only that call's chest.
    thread_local const ChestKind* t_adding = nullptr;

    chests::Folder& Files()
    {
        static chests::Folder files(progress::Folder(g_gameInfo.id));
        return files;
    }

    uint32_t Pile(uint8_t* base)
    {
        const uint32_t manager = PPC_LOAD_U32(game::ChestManager);
        const uint32_t system = manager != 0 ? PPC_LOAD_U32(manager + game::ChestSystem) : 0;
        return system != 0 ? PPC_LOAD_U32(system + game::ChestPile) : 0;
    }

    // One chest of `kind` through the game's award.
    void AddChest(PPCContext& ctx, uint8_t* base, const ChestKind& kind)
    {
        const PPCContext saved = ctx;
        ctx.r3.u64 = 0; // no popup
        ctx.f1.f64 = 0.0;
        ctx.f2.f64 = 0.0;
        t_adding = &kind;
        GAME_FUNC_Chests_AwardInGame(ctx, base);
        t_adding = nullptr;
        ctx = saved;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Chests_LootRoll));
// (system, toy type, tier, group, bit 9, bit 10, bit 11) -> the loot of a new chest, 0 when there is none.
PPC_FUNC(GAME_HOOK(Chests_LootRoll))
{
    if (const ChestKind* kind = t_adding; kind != nullptr && kind->variant != 0)
    {
        const imaginators::LootRoll roll = imaginators::LootRollOf(*kind);
        ctx.r4.u64 = roll.type;
        ctx.r5.u64 = roll.tier;
        ctx.r6.u64 = roll.group;
        ctx.r7.u64 = roll.bit9;
        ctx.r8.u64 = roll.bit10;
        ctx.r9.u64 = roll.bit11;
    }
    GAME_IMP(Chests_LootRoll)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Chests_ToyId));
// (toy type, variant, serial) -> the 64-bit toy id.
PPC_FUNC(GAME_HOOK(Chests_ToyId))
{
    if (const ChestKind* kind = t_adding; kind != nullptr && kind->variant != 0)
    {
        ctx.r3.u64 = kind->type;
        ctx.r4.u64 = kind->variant;
    }
    GAME_IMP(Chests_ToyId)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Chests_SlotSet));
// (options storage, slot): a game was started or continued in that slot.
PPC_FUNC(GAME_HOOK(Chests_SlotSet))
{
    const int slot = int32_t(ctx.r4.u32);
    if (slot >= 0 && g_slot.exchange(slot) != slot)
        fprintf(stderr, "[chests] save slot %d\n", slot);
    GAME_IMP(Chests_SlotSet)(ctx, base);
}

void GAME_ZONE_ENTERED(PPCContext& ctx, uint8_t* base, std::string_view zone)
{
    const int slot = g_slot;
    // The menus hold no slot's pile.
    if (slot < 0 || game::InMenuLevel())
        return;
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    imaginators::ShareCollection(ctx, base);
    if (zone == game::ChestZone)
    {
        imaginators::CompleteSaveAcademy(ctx, base);
        imaginators::AddAskedChests(
            Files(), slot, [&] { return Pile(base); }, [&](const ChestKind& kind) { AddChest(ctx, base, kind); });
    }
    Files().WriteStatus(imaginators::ReadPile(Pile(base), slot), imaginators::ChestKindNames);
}
#endif
