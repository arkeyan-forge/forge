// Imaginite chests added from the launcher, as on the Xbox 360 (games/imaginators/imaginators/chests.cpp): once the slot played last
// enters the Academy, each chest goes through the game's own award, its type and variant changed for the kind's in the two
// calls that make it (the loot roll and the id).
#include "../imaginators/chest_pile.h"
#include "alchemy/wiiu/engine.h"
#include "game.h"
#include "host/collection/progress.h"
#include "nova_game.h"
#include "wiiu/guest.h"
#include <atomic>
#include <mutex>

namespace
{
    using imaginators::ChestKind;
    constexpr std::string_view AcademyZone = "2016/hub_2016/hub_2016";
    constexpr uint32_t ChestList = 0x30; // CCollectibleTrackerSystem: the slot's chests

    std::atomic<int> g_slot{ -1 };
    // The kind being added, on the game thread that adds it.
    thread_local const ChestKind* t_adding = nullptr;

    chests::Folder& Files()
    {
        static chests::Folder files(progress::Folder(g_gameInfo.id));
        return files;
    }

    uint32_t Pile()
    {
        const uint32_t framework = alchemy::Global("_Instance__18CMetaGameFramework");
        const uint32_t field = alchemy::FieldOffset("k_collectibleTrackerSystem__Q2_18CMetaGameFramework10MetaFields");
        const uint32_t system = framework != 0 && field != 0 ? g_memory.Read<uint32_t>(framework + field) : 0;
        return system != 0 ? g_memory.Read<uint32_t>(system + ChestList) : 0;
    }
}

// (system, toy type, tier, group, bit 9, bit 10, bit 11) -> the loot of a new chest, 0 when there is none.
WIIU_ORIGINAL(
    getToyLootData__25CCollectibleTrackerSystemF20kTfbSpyroTag_ToyType19kTfbSpyroTag_DecoID15ESkylandersGamebN24);
WIIU_HOOK(getToyLootData__25CCollectibleTrackerSystemF20kTfbSpyroTag_ToyType19kTfbSpyroTag_DecoID15ESkylandersGamebN24)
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
    WIIU_CALL_ORIGINAL(
        getToyLootData__25CCollectibleTrackerSystemF20kTfbSpyroTag_ToyType19kTfbSpyroTag_DecoID15ESkylandersGamebN24);
}

// (toy type, variant, serial) -> the 64-bit toy id.
WIIU_ORIGINAL(makeTagContentId__10CPortalTagSF20kTfbSpyroTag_ToyTypeUsUi);
WIIU_HOOK(makeTagContentId__10CPortalTagSF20kTfbSpyroTag_ToyTypeUsUi)
{
    if (const ChestKind* kind = t_adding; kind != nullptr && kind->variant != 0)
    {
        ctx.r3.u64 = kind->type;
        ctx.r4.u64 = kind->variant;
    }
    WIIU_CALL_ORIGINAL(makeTagContentId__10CPortalTagSF20kTfbSpyroTag_ToyTypeUsUi);
}

// (storage, slot): a game was started or continued in that slot.
WIIU_ORIGINAL(storeMostRecentSlot__9CSaveLoadFi);
WIIU_HOOK(storeMostRecentSlot__9CSaveLoadFi)
{
    const int slot = ctx.r4.s32;
    if (slot >= 0 && g_slot.exchange(slot) != slot)
        fprintf(stderr, "[chests] save slot %d\n", slot);
    WIIU_CALL_ORIGINAL(storeMostRecentSlot__9CSaveLoadFi);
}

void imaginators::ChestsZoneEntered(PPCContext& ctx, uint8_t* base, std::string_view zone)
{
    const int slot = g_slot;
    // The menus hold no slot's pile.
    if (slot < 0 || game::InMenuLevel())
        return;
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    if (zone == AcademyZone)
        imaginators::AddAskedChests(Files(), slot, Pile, [&](const ChestKind& kind) {
            // (show a popup, two times for it)
            const uint32_t award = wiiu::SymbolAddress("awardRandomLootViaVirtualChest__18CMacroSystemsNodesSFbfT2");
            t_adding = &kind;
            if (award != 0)
                wiiu::CallGuest(ctx, base, award, { 0 });
            t_adding = nullptr;
        });
    Files().WriteStatus(imaginators::ReadPile(Pile(), slot), imaginators::ChestKindNames);
}
