// The 100% save [Alchemy] [SwapForce] (docs/engines/alchemy/complete_save.md, complete_save.h for what it completes).
// Asked for in the F3 menu (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run; taken in Story Mode at the
// slot load's end, once the loaded slot is in memory, or at the game's next save of the slot (it saves at each zone's
// start), just before the game reads its objects. A completed slot is topped up at each load. The slot loads and saves
// are marked for the kernel, which keeps the slot's achievements off.
#include "complete_save.h"
#include "shared_toys.h"
#include "game_hooks.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "memory.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_SaveSlot_Read) && defined(GAME_HOOK_SaveSlot_Write) && defined(GAME_HOOK_SaveSlot_Loaded) &&     \
    defined(GAME_FUNC_Stats_Handle) && defined(GAME_FUNC_Nightmare_Unlock)
PPC_EXTERN_FUNC(GAME_FUNC_Stats_Handle);
PPC_EXTERN_FUNC(GAME_FUNC_Stats_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Stats_Set);
PPC_EXTERN_FUNC(GAME_FUNC_Handle_Release);
PPC_EXTERN_FUNC(GAME_FUNC_Nightmare_Unlock);

namespace
{
    class CompleteSaveMemory final : public alchemy::completesave::Memory
    {
    public:
        uint32_t Word(uint32_t address) const override
        {
            return Ok(address, 4) && (address & 3) == 0 ? g_memory.Read<uint32_t>(address) : 0;
        }
        std::string_view Text(uint32_t address) const override
        {
            // Zone names run past 64 characters ("multiplayer/survival/survival_sandcastle_alt01/...").
            if (!Ok(address, MaxText))
                return {};
            const char* chars = static_cast<const char*>(g_memory.Translate(address));
            const size_t length = strnlen(chars, MaxText);
            return length < MaxText ? std::string_view(chars, length) : std::string_view();
        }
        uint8_t Byte(uint32_t address) const override { return Ok(address, 1) ? g_memory.Read<uint8_t>(address) : 0; }
        void SetByte(uint32_t address, uint8_t value) override
        {
            if (Ok(address, 1))
                g_memory.Write<uint8_t>(address, value);
        }
        void SetWord(uint32_t address, uint32_t value) override
        {
            if (Ok(address, 4) && (address & 3) == 0)
                g_memory.Write<uint32_t>(address, value);
        }

    private:
        static constexpr uint32_t MaxText = 128;
        static bool Ok(uint32_t address, uint32_t size)
        {
            return address >= 0x10000 && uint64_t(address) + size <= 0xE0000000ull;
        }
    };

    // From the slot load's start to its end the game's objects still hold the slot before it (or none).
    std::atomic<bool> g_completeSaveLoading{ false };

    bool CompleteSaveStory()
    {
        return g_memory.Read<uint32_t>(game::GameInstance + game::GameModeOffset) == game::GameModeStory;
    }

    // ARKEYAN_COMPLETE_SAVE=1 asks at start; =check only says, at each slot load, how many story zones the slot has done.
    bool CompleteSaveCheck()
    {
        static bool check = [] {
            const char* value = arkeyanenv::Get("ARKEYAN_COMPLETE_SAVE");
            const std::string_view asked = value != nullptr ? value : "";
            if (asked == "1")
                ::completesave::Request();
            return asked == "check";
        }();
        return check;
    }

    // Adds the stars to the Portal Master's in one step, up to the top rank: added one at a time, as the game does, each
    // full rank would queue its rank-up, and some hundred at once run its memory out. The stars it holds after.
    int32_t CompleteSaveStars(PPCContext& ctx, uint8_t* base, uint32_t stars)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 = ctx.r1.u32 - 0x100; // the handle's slot, in a frame of our own
        const uint32_t slot = ctx.r1.u32 + 0x80;
        const auto stats = [&] {
            ctx.r3.u64 = slot;
            GAME_FUNC_Stats_Handle(ctx, base);
            return g_memory.Read<uint32_t>(slot);
        };
        const auto release = [&] {
            ctx.r3.u64 = g_memory.Read<uint32_t>(slot);
            GAME_FUNC_Handle_Release(ctx, base);
        };
        ctx.r3.u64 = stats();
        ctx.r4.u64 = game::PortalMasterStarsStat;
        GAME_FUNC_Stats_Get(ctx, base);
        const int64_t old = int32_t(ctx.r3.u32);
        release();
        const int64_t top = int64_t(int32_t(g_memory.Read<uint32_t>(game::PortalMasterMaxRank))) * game::StarsPerRank;
        int64_t value = old + stars;
        if (top > 0 && value > top)
            value = std::max(old, top);
        if (value != old)
        {
            ctx.r3.u64 = stats();
            ctx.r4.u64 = game::PortalMasterStarsStat;
            ctx.r5.u64 = uint32_t(value);
            ctx.r6.u64 = 1;
            GAME_FUNC_Stats_Set(ctx, base);
            release();
        }
        ctx = saved;
        return int32_t(value);
    }

    // Completes the slot in memory. `topUp`: the slot loaded is a completed one, done again for what its last completion
    // could not reach (a new game's first save has no record yet for most survival arenas; a load makes them all).
    void CompleteSaveApply(PPCContext& ctx, uint8_t* base, const char* where, bool topUp)
    {
        using namespace alchemy::completesave;
        if (!(topUp || ::completesave::Requested()) || !CompleteSaveStory())
            return;
        CompleteSaveMemory memory;
        const uint32_t zones = System(memory, game::SaveStorage, "CZoneInfoSystem");
        const uint32_t trackers = System(memory, game::SaveStorage, "CCollectibleTrackerSystem");
        const uint32_t accolades = System(memory, game::SaveStorage, "CAccoladeSystem");
        if (zones == 0 || trackers == 0 || !(topUp || ::completesave::TakeRequest()))
            return;
        // Before anything the game counts: a challenge can unlock an achievement.
        if (!topUp)
            ::completesave::Completed();
        const uint32_t game = game::GameInstance;
        const Result result = Complete(memory, zones, trackers, accolades, int32_t(game::DifficultyNightmare));
        if (result.farthestIndex > int8_t(g_memory.Read<uint8_t>(game + game::FarthestZoneOffset)))
            g_memory.Write<uint8_t>(game + game::FarthestZoneOffset, uint8_t(result.farthestIndex));
        if (result.lastHubIndex > int32_t(g_memory.Read<uint32_t>(game + game::HubCheckpointOffset)))
            g_memory.Write<uint32_t>(game + game::HubCheckpointOffset, uint32_t(result.lastHubIndex));
        const int32_t stars = CompleteSaveStars(ctx, base, result.newStars);
        if (topUp)
        {
            if (result.newStars != 0 || result.challenges != 0 || result.collectibles != 0 || result.toys != 0 ||
                result.combinations != 0)
                fprintf(stderr,
                    "[complete] the completed slot loads: %u stars added, %d in all, %u challenges, %u "
                    "collectibles, %u toys, %u combinations\n",
                    result.newStars, stars, result.challenges, result.collectibles, result.toys, result.combinations);
            return;
        }
        const PPCContext saved = ctx;
        GAME_FUNC_Nightmare_Unlock(ctx, base);
        ctx = saved;
        uint32_t all = 0;
        const uint32_t done = ChaptersDone(memory, zones, &all);
        fprintf(stderr,
            "[complete] the save is completed %s: %u of %u story zones done (%u with the adventure packs), %u bonus "
            "missions, %u Swap Zones, %u arenas, %u challenges, %u collectibles found, %u toys and %u Swap Force "
            "combinations added to the collection; %u stars added, %d in all; the game saves it\n",
            where, done, all, result.chapters, result.bonusMissions, result.swapZones, result.arenas, result.challenges,
            result.collectibles, result.toys, result.combinations, result.newStars, stars);
    }
}

PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Read));
PPC_FUNC(GAME_HOOK(SaveSlot_Read))
{
    g_completeSaveLoading.store(true);
    ::completesave::SlotScope scope(::completesave::Scope::Load);
    GAME_IMP(SaveSlot_Read)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Loaded));
PPC_FUNC(GAME_HOOK(SaveSlot_Loaded))
{
    GAME_IMP(SaveSlot_Loaded)(ctx, base);
    g_completeSaveLoading.store(false);
#if defined(GAME_SHARED_TOYS)
    {
        const CompleteSaveMemory memory;
        alchemy::ShareToys(
            ctx, base, alchemy::completesave::System(memory, game::SaveStorage, "CCollectibleTrackerSystem"));
    }
#endif
    recompachievements::SaveLoaded(gpu::FramesPresented());
    if (CompleteSaveCheck())
    {
        CompleteSaveMemory memory;
        uint32_t all = 0;
        const uint32_t done = alchemy::completesave::ChaptersDone(
            memory, alchemy::completesave::System(memory, game::SaveStorage, "CZoneInfoSystem"), &all);
        fprintf(stderr, "[complete] the slot loads with %u of %u story zones done (ARKEYAN_COMPLETE_SAVE=check)\n",
            done, all);
    }
    CompleteSaveApply(ctx, base, "as the slot loads", false);
    if (::completesave::AchievementsOff()) // the slot loaded has the mark
        CompleteSaveApply(ctx, base, "", true);
}

#if defined(GAME_SHARED_TOYS_ZONE)
void alchemy::ShareToysAtZone(PPCContext& ctx, uint8_t* base, std::string_view zone)
{
    // The lookup runs several times for one zone: once per zone entered.
    static char last[160] = {};
    if (zone == std::string_view(last) || zone.size() >= sizeof(last))
        return;
    zone.copy(last, zone.size());
    last[zone.size()] = '\0';
    if (zone == game::SharedToysMenuZone)
        return;
    const CompleteSaveMemory memory;
    alchemy::ShareToys(
        ctx, base, alchemy::completesave::System(memory, game::SaveStorage, "CCollectibleTrackerSystem"));
}
#endif

PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Save));
PPC_FUNC(GAME_HOOK(SaveSlot_Save))
{
    CompleteSaveCheck();
    if (!g_completeSaveLoading.load())
        CompleteSaveApply(ctx, base, "before the game saves", false);
    GAME_IMP(SaveSlot_Save)(ctx, base);
}

// A save before the story's first hub is a new game's: a completed slot it replaces loses its mark.
PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Write));
PPC_FUNC(GAME_HOOK(SaveSlot_Write))
{
    const int8_t farthest = int8_t(g_memory.Read<uint8_t>(game::GameInstance + game::FarthestZoneOffset));
    ::completesave::SlotScope scope(farthest <= 1 ? ::completesave::Scope::SaveNewGame : ::completesave::Scope::Save);
    GAME_IMP(SaveSlot_Write)(ctx, base);
}
#endif
