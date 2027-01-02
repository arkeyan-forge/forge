// The 100% save [SuperChargers] (docs/runtime/host/cheats.md, "Complete this save"). Asked for in the F3 menu
// (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run. In the Academy, each story zone in story order is
// ended by the game's own level end (GAME_FUNC_Level_Complete) with the current zone pointed at it, its records set to
// every star and 100 percent, the story quests are resolved, every collectible is collected, the race tracks and cups get their
// best records, the Portal Master is at the last rank with a perk taken at each rank-up, every emblem tier now met is
// redeemed, and the game saves its slot.
#include "game.h"
#include "game_hooks.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "host/shared_collection.h"
#include "alchemy/shared_toys.h"
#include "memory.h"
#include "zone_name.h"
#include <algorithm>
#include <atomic>
#include <iterator>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_Pad_Update) && defined(GAME_FUNC_Level_Complete) && defined(GAME_ZONE_ENTERED)
PPC_EXTERN_FUNC(GAME_FUNC_Level_Complete);
PPC_EXTERN_FUNC(GAME_FUNC_Zone_SetSessionField);
PPC_EXTERN_FUNC(GAME_FUNC_Zone_SetStars);
PPC_EXTERN_FUNC(GAME_FUNC_Collectible_Collect);
PPC_EXTERN_FUNC(GAME_FUNC_Tracker_SetCollected);
PPC_EXTERN_FUNC(GAME_FUNC_Object_Lock);
PPC_EXTERN_FUNC(GAME_FUNC_Object_Unlock);
PPC_EXTERN_FUNC(GAME_FUNC_Save_Manager);
PPC_EXTERN_FUNC(GAME_FUNC_Save_Request);
PPC_EXTERN_FUNC(GAME_FUNC_Slot_State);
PPC_EXTERN_FUNC(GAME_FUNC_QuestTrack_SetProgress);
PPC_EXTERN_FUNC(GAME_FUNC_Quest_Resolve);
PPC_EXTERN_FUNC(GAME_FUNC_Emblem_Redeem);
PPC_EXTERN_FUNC(GAME_FUNC_GameState_GetInt);
PPC_EXTERN_FUNC(GAME_FUNC_GameState_SetInt);
PPC_EXTERN_FUNC(GAME_FUNC_RaceGoal_Met);
PPC_EXTERN_FUNC(GAME_FUNC_PortalMaster_ChoosePerk);

namespace
{
    constexpr std::string_view Hub = "academy/academy";
    // The Academy's systems are not all up on the frame it is entered.
    constexpr int SettleFrames = 60;
    // The kinds the game's collect takes from the Academy: areas, winged sapphires, hats, legendary treasures, level items,
    // soul gems, story scrolls, treasure chests, vehicle mods and blueprints, Skystones Smash cards, theater. The others
    // are only marked (GAME_FUNC_Tracker_SetCollected).
    constexpr uint32_t GameCollects[] = { 0x01, 0x02, 0x04, 0x06, 0x07, 0x0A, 0x0B, 0x0C, 0x19, 0x1A, 0x1F, 0x21 };
    std::atomic<bool> g_inHub{ false };
    std::thread::id g_mainThread;
    int g_framesInHub = 0;
    // A zone entered since the shared collection's last turn, and its frames so far.
    std::atomic<bool> g_sharePending{ false };
    int g_framesInZone = 0;

    // An engine list ({count +8, data +20}).
    std::vector<uint32_t> ListAt(uint32_t list)
    {
        std::vector<uint32_t> items;
        const uint32_t count = list != 0 ? g_memory.Read<uint32_t>(list + 8) : 0;
        const uint32_t data = count != 0 ? g_memory.Read<uint32_t>(list + 20) : 0;
        for (uint32_t i = 0; data != 0 && i < count; ++i)
            items.push_back(g_memory.Read<uint32_t>(data + 4 * i));
        return items;
    }

    uint32_t MetaGamePart(uint32_t offset)
    {
        const uint32_t meta = g_memory.Read<uint32_t>(game::MetaGame);
        return meta != 0 ? g_memory.Read<uint32_t>(meta + offset) : 0;
    }

    // The story zones in story order: the zone manager's list at +16 holds every zone; a story zone has a progression index
    // (+0xC0) of 0 or more.
    std::vector<uint32_t> StoryZones()
    {
        std::vector<std::pair<int32_t, uint32_t>> found;
        for (const uint32_t zone : ListAt(g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(game::ZoneManager) + 16)))
        {
            if (zone != 0 && g_memory.Read<int32_t>(zone + 0xC0) >= 0)
                found.push_back({ g_memory.Read<int32_t>(zone + 0xC0), zone });
        }
        std::sort(found.begin(), found.end());
        std::vector<uint32_t> zones;
        for (const auto& entry : found)
            zones.push_back(entry.second);
        return zones;
    }

    void CompleteZone(PPCContext& ctx, uint8_t* base, uint32_t zone)
    {
        alchemy::g_currentZoneOverride = zone;
        GAME_FUNC_Level_Complete(ctx, base);
        alchemy::g_currentZoneOverride = 0;
        const uint32_t save = g_memory.Read<uint32_t>(zone + 0xB4);
        if (save == 0)
            return;
        // 100 percent, on Nightmare (the Hero emblem's last tier).
        const std::pair<uint32_t, uint32_t> records[] = { { game::ZonePercentField, 100 },
            { game::ZoneDifficultyField, game::Nightmare } };
        for (const auto& [field, value] : records)
        {
            ctx.r3.u64 = save;
            ctx.r4.u64 = g_memory.Read<uint32_t>(field);
            ctx.r5.u64 = value;
            ctx.r6.s64 = -1;
            GAME_FUNC_Zone_SetSessionField(ctx, base);
        }
        // A star for each of the land, sea and sky objectives (+0x84) the zone has; a quest zone (kind +0x60 5) has one.
        uint32_t stars = g_memory.Read<uint32_t>(zone + 0x60) == game::QuestZone ? 1 : 0;
        for (uint32_t k = 0; k < 3; ++k)
            if (g_memory.Read<uint32_t>(zone + 0x84 + 4 * k) != 0)
                stars |= 1u << k;
        if (stars == 0)
            return;
        ctx.r3.u64 = save;
        ctx.r4.u64 = stars;
        ctx.r5.s64 = -1;
        GAME_FUNC_Zone_SetStars(ctx, base);
    }

    // The value that meets a race goal's tier (the goal's vfunc 80 gives its target; the comparison is the goal's own).
    uint32_t RaceGoalValue(PPCContext& ctx, uint8_t* base, uint32_t goal, uint32_t tier)
    {
        ctx.r3.u64 = goal;
        ctx.r4.u64 = tier;
        PPCFunc* const targetOf = PPC_LOOKUP_FUNC(base, g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(goal) + 80));
        targetOf(ctx, base);
        const uint32_t target = ctx.r3.u32;
        for (const uint32_t value : { target, target - 1, target + 1 })
        {
            ctx.r3.u64 = goal;
            ctx.r4.u64 = value;
            ctx.r5.u64 = target;
            GAME_FUNC_RaceGoal_Met(ctx, base);
            if ((ctx.r3.u32 & 0xFF) != 0)
                return value;
        }
        return target;
    }

    void SetZoneField(PPCContext& ctx, uint8_t* base, uint32_t save, uint32_t field, uint32_t value)
    {
        ctx.r3.u64 = save;
        ctx.r4.u64 = g_memory.Read<uint32_t>(field);
        ctx.r5.u64 = value;
        ctx.r6.s64 = -1;
        GAME_FUNC_Zone_SetSessionField(ctx, base);
    }

    // The Racing Action Pack tracks (the zones with a boss pursuit goal): each goal's record set to its last tier (the
    // Sky Pilot, Seafarer and Speedster emblems count them), and each cup, normal and mirror, won on Hard.
    size_t CompleteRaces(PPCContext& ctx, uint8_t* base)
    {
        size_t tracks = 0;
        for (const uint32_t zone : ListAt(g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(game::ZoneManager) + 16)))
        {
            const uint32_t boss = zone != 0 ? g_memory.Read<uint32_t>(zone + game::ZoneBossPursuitGoal) : 0;
            const uint32_t save = zone != 0 ? g_memory.Read<uint32_t>(zone + 0xB4) : 0;
            if (boss == 0 || save == 0)
                continue;
            ++tracks;
            SetZoneField(ctx, base, save, game::BossPursuitField, RaceGoalValue(ctx, base, boss, 3));
            const std::pair<uint32_t, const uint32_t*> goals[] = { { game::ZoneSingleRaceGoal, game::SingleRaceFields },
                { game::ZoneTimeTrialGoal, game::TimeTrialFields } };
            for (const auto& [offset, fields] : goals)
            {
                const uint32_t goal = g_memory.Read<uint32_t>(zone + offset);
                for (uint32_t difficulty = 0; goal != 0 && difficulty < 3; ++difficulty)
                    SetZoneField(ctx, base, save, fields[difficulty], RaceGoalValue(ctx, base, goal, difficulty));
            }
        }
        const uint32_t manager = g_memory.Read<uint32_t>(game::ActionPacksManager);
        const uint32_t data = manager != 0 ? g_memory.Read<uint32_t>(manager + 0x20) : 0;
        for (uint32_t cup = 0; data != 0 && cup < 6; ++cup)
        {
            const uint32_t record = g_memory.Read<uint32_t>(data + 0xC + 4 * cup);
            for (uint32_t field = 0x8; record != 0 && field <= 0x10; field += 4)
                g_memory.Write<uint32_t>(record + field, game::Hard);
        }
        return tracks;
    }

    // The story quests (the first quest track): the track moved to its last quest, which is resolved too.
    size_t ResolveStoryQuests(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t system = MetaGamePart(game::QuestSystem);
        const uint32_t data = system != 0 ? g_memory.Read<uint32_t>(system + 8) : 0;
        const std::vector<uint32_t> tracks = ListAt(data != 0 ? g_memory.Read<uint32_t>(data + 8) : 0);
        const std::vector<uint32_t> quests = ListAt(!tracks.empty() ? g_memory.Read<uint32_t>(tracks[0] + 0x10) : 0);
        if (quests.empty())
            return 0;
        ctx.r3.u64 = tracks[0];
        ctx.r4.u64 = quests.back();
        GAME_FUNC_QuestTrack_SetProgress(ctx, base);
        ctx.r3.u64 = quests.back();
        GAME_FUNC_Quest_Resolve(ctx, base);
        return quests.size();
    }

    // Every collectible tracker of every type: toys and vehicles (the collections), hats, treasures, cards, mods...
    // figureItemsOnly: only the items a figure brings (_acquisitionMethod 1: other Skylanders' soul gems, vehicles' own
    // mods, Skystones cards, theater), which the slot does not keep: they are marked again each time a completed slot is
    // in the Academy.
    int CollectAll(PPCContext& ctx, uint8_t* base, bool figureItemsOnly)
    {
        const uint32_t system = MetaGamePart(game::CollectibleSystem);
        const uint32_t byType = system != 0 ? g_memory.Read<uint32_t>(system + game::CollectiblesByType) : 0;
        if (byType == 0)
            return -1;
        int collected = 0;
        ctx.r3.u64 = system;
        GAME_FUNC_Object_Lock(ctx, base);
        for (uint32_t type = 1; type < game::CollectibleTypes; ++type)
        {
            const uint32_t count = g_memory.Read<uint32_t>(byType + 12 * type);
            const uint32_t trackers = g_memory.Read<uint32_t>(byType + 12 * type + 8);
            for (uint32_t i = 0; trackers != 0 && i < count; ++i)
            {
                const uint32_t tracker = g_memory.Read<uint32_t>(trackers + 4 * i);
                if (tracker == 0 || g_memory.Read<uint8_t>(tracker + game::TrackerCollected) != 0)
                    continue;
                const bool figureItem = g_memory.Read<uint32_t>(tracker + game::TrackerAcquisition) == game::ByFigure;
                if (figureItemsOnly && !figureItem)
                    continue;
                if (!figureItem &&
                    std::find(std::begin(GameCollects), std::end(GameCollects), type) != std::end(GameCollects))
                {
                    ctx.r3.u64 = system;
                    ctx.r4.u64 = tracker;
                    ctx.r5.u64 = 4;
                    ctx.r6.u64 = 0;
                    GAME_FUNC_Collectible_Collect(ctx, base);
                }
                else
                {
                    ctx.r3.u64 = tracker;
                    ctx.r4.u64 = 1;
                    ctx.r5.u64 = 4;
                    GAME_FUNC_Tracker_SetCollected(ctx, base);
                }
                ++collected;
            }
        }
        ctx.r3.u64 = system;
        GAME_FUNC_Object_Unlock(ctx, base);
        return collected;
    }

    // An emblem's last tier and its index (the emblem's vfunc 84: its tier at an index, 0 past the last).
    std::pair<uint32_t, int32_t> LastTier(PPCContext& ctx, uint8_t* base, uint32_t emblem)
    {
        PPCFunc* const tierAt = PPC_LOOKUP_FUNC(base, g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(emblem) + 84));
        std::pair<uint32_t, int32_t> last{ 0, -1 };
        for (int32_t index = 0; index < 64; ++index)
        {
            ctx.r3.u64 = emblem;
            ctx.r4.u64 = uint32_t(index);
            tierAt(ctx, base);
            if (ctx.r3.u32 == 0)
                break;
            last = { ctx.r3.u32, index };
        }
        return last;
    }

    // A game state number raised to at least the value, under the state's lock as the game does.
    void RaiseNumber(PPCContext& ctx, uint8_t* base, uint32_t state, uint32_t key, uint32_t value)
    {
        ctx.r3.u64 = state;
        GAME_FUNC_Object_Lock(ctx, base);
        ctx.r3.u64 = state;
        ctx.r4.u64 = key;
        GAME_FUNC_GameState_GetInt(ctx, base);
        if (int32_t(ctx.r3.u32) < int32_t(value))
        {
            ctx.r3.u64 = state;
            ctx.r4.u64 = key;
            ctx.r5.u64 = value;
            ctx.r6.u64 = 1;
            GAME_FUNC_GameState_SetInt(ctx, base);
        }
        ctx.r3.u64 = state;
        GAME_FUNC_Object_Unlock(ctx, base);
    }

    // A value of an int-keyed hash table, 0 when the key is not in it.
    uint32_t HashValue(uint32_t table, uint32_t key)
    {
        const uint32_t keys = table != 0 ? g_memory.Read<uint32_t>(table + game::HashKeys + 4) : 0;
        const uint32_t values = table != 0 ? g_memory.Read<uint32_t>(table + game::HashValues + 4) : 0;
        const uint32_t slots = keys != 0 ? (g_memory.Read<uint32_t>(table + game::HashKeys) & 0xFFFFFF) / 4 : 0;
        for (uint32_t i = 0; values != 0 && i < slots; ++i)
            if (g_memory.Read<uint32_t>(keys + 4 * i) == key)
                return g_memory.Read<uint32_t>(values + 4 * i);
        return 0;
    }

    // The Portal Master at the last rank with the stardust it needs, set before the emblems are claimed so that no
    // rank-up plays. Each rank with no perk taken gets the first perk offered, as if picked on the rank-up screen; a unique
    // perk already taken at another rank is passed over, as the screen does. Returns the rank and the perks taken.
    std::pair<uint32_t, int> MaxPortalMaster(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t rank = MetaGamePart(game::PortalMasterRank), perks = MetaGamePart(game::PerkSystem);
        const uint32_t state = MetaGamePart(game::GameState);
        const uint32_t data = rank != 0 ? g_memory.Read<uint32_t>(rank + game::RankData) : 0;
        if (data == 0 || perks == 0 || state == 0)
            return { 0, 0 };
        const uint32_t last = g_memory.Read<uint32_t>(data + game::LastRank);
        RaiseNumber(ctx, base, state, game::RankKey, last);
        RaiseNumber(
            ctx, base, state, game::StardustKey, HashValue(g_memory.Read<uint32_t>(data + game::StardustByRank), last));
        std::vector<uint32_t> taken;
        for (uint32_t r = 1; r <= last; ++r)
            if (const uint32_t handle = HashValue(g_memory.Read<uint32_t>(perks + game::PerksTaken), r))
                taken.push_back(handle);
        int chosen = 0;
        for (uint32_t r = 1; r <= last; ++r)
        {
            if (HashValue(g_memory.Read<uint32_t>(perks + game::PerksTaken), r) != 0)
                continue;
            for (const uint32_t handle : ListAt(HashValue(g_memory.Read<uint32_t>(perks + game::PerksOffered), r)))
            {
                const uint32_t perk = handle != 0 ? g_memory.Read<uint32_t>(handle + game::HandlePerk) : 0;
                if (perk == 0 || (g_memory.Read<uint8_t>(perk + game::PerkUnique) != 0 &&
                                     std::find(taken.begin(), taken.end(), handle) != taken.end()))
                    continue;
                ctx.r3.u64 = r;
                ctx.r4.u64 = perk;
                GAME_FUNC_PortalMaster_ChoosePerk(ctx, base);
                taken.push_back(handle);
                ++chosen;
                break;
            }
        }
        g_memory.Write<uint8_t>(g_memory.Read<uint32_t>(game::MetaGame) + game::OptionsDirty, 1);
        return { last, chosen };
    }

    // The emblems that count a game state number (enemies defeated, Skystones games won, elemental gates, online races...):
    // that number raised to its last tier's goal. Then each emblem's tiers whose goal is now met are claimed, as at Eon
    // (the Portal Master rank follows).
    // Returns the emblems at their last tier, of all.
    std::pair<int, size_t> RedeemEmblems(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t manager = MetaGamePart(game::EmblemManager);
        const uint32_t state = MetaGamePart(game::GameState);
        const std::vector<uint32_t> emblems = ListAt(manager != 0 ? g_memory.Read<uint32_t>(manager + 8) : 0);
        for (const uint32_t emblem : emblems)
        {
            const uint32_t tier = LastTier(ctx, base, emblem).first;
            if (tier != 0 && state != 0 && g_memory.Read<uint32_t>(tier) == game::GameStateTierVtable)
                RaiseNumber(
                    ctx, base, state, g_memory.Read<uint32_t>(tier + 0x1C), g_memory.Read<uint32_t>(tier + 0x18));
        }
        int full = 0;
        for (const uint32_t emblem : emblems)
        {
            ctx.r3.u64 = emblem;
            GAME_FUNC_Emblem_Redeem(ctx, base);
            if (int32_t(g_memory.Read<uint32_t>(emblem + 20)) == LastTier(ctx, base, emblem).second)
                ++full;
        }
        return { full, emblems.size() };
    }

    bool IsSlot(uint32_t contentData)
    {
        constexpr std::string_view Prefix = "SUPERCHARGERS_";
        const char* name = static_cast<const char*>(g_memory.Translate(contentData + 0x108));
        const std::string_view file(name, strnlen(name, 42));
        return file.size() > Prefix.size() && file.starts_with(Prefix) &&
               std::all_of(file.begin() + Prefix.size(), file.end(), [](char c) { return c >= '0' && c <= '9'; });
    }

    // The slot in play's state (Slot_State(save manager)), 0 with no slot in play.
    uint32_t SlotState(PPCContext& ctx, uint8_t* base)
    {
        const PPCContext saved = ctx;
        GAME_FUNC_Save_Manager(ctx, base);
        const int32_t slot = g_memory.Read<int32_t>(ctx.r3.u32 + 24);
        uint32_t state = 0;
        if (slot >= 0 && slot <= 3)
        {
            GAME_FUNC_Slot_State(ctx, base);
            state = ctx.r3.u32;
        }
        ctx = saved;
        return state;
    }

    bool StoryCompleted(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t state = SlotState(ctx, base);
        return state != 0 && g_memory.Read<uint8_t>(state + game::SlotStoryCompleted) != 0;
    }
}

void GAME_ZONE_ENTERED(PPCContext&, uint8_t*, std::string_view zone)
{
    g_mainThread = std::this_thread::get_id();
    g_inHub = zone == Hub;
    g_framesInHub = 0;
    g_framesInZone = 0;
    g_sharePending = !game::InMenuLevel();
}

PPC_FUNC_IMPL(GAME_IMP(Content_Create));
PPC_FUNC(GAME_HOOK(Content_Create))
{
    const uint32_t data = ctx.r5.u32;
    if (data == 0 || !IsSlot(data))
    {
        GAME_IMP(Content_Create)(ctx, base);
        return;
    }
    // A slot is read with 0x13 and written with 0x12 (create always): a new game writes a story not completed.
    const bool load = (ctx.r6.u32 & 0xF) == 3;
    const completesave::Scope scope = load                        ? completesave::Scope::Load
                                      : StoryCompleted(ctx, base) ? completesave::Scope::Save
                                                                  : completesave::Scope::SaveNewGame;
    {
        completesave::SlotScope inside(scope);
        GAME_IMP(Content_Create)(ctx, base);
    }
    if (load && ctx.r3.u32 == 0)
    {
        recompachievements::SaveLoaded(gpu::FramesPresented());
    }
}

// Once a frame, after the game's pad update (sub_8267F6D8; another hook of it calls this after the original instead).
void CompleteSaveFrame(PPCContext& ctx, uint8_t* base)
{
    static const bool asked = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_COMPLETE_SAVE");
        if (value != nullptr && std::string_view(value) == "1")
            completesave::Request();
        return true;
    }();
    (void)asked;
    if (std::this_thread::get_id() != g_mainThread)
        return;
    if (g_framesInZone < SettleFrames)
        ++g_framesInZone;
    else if (g_sharePending.exchange(false) && sharedcollection::Enabled())
    {
        // The shared collection (host/shared_collection.h): each zone but the menus', a new game's first included;
        // the game shows a tracker marked at once. Saved if it added any.
        const PPCContext saved = ctx;
        const uint32_t system = MetaGamePart(game::CollectibleSystem);
        ctx.r3.u64 = system;
        GAME_FUNC_Object_Lock(ctx, base);
        const int added = alchemy::ShareToys(ctx, base, system);
        ctx.r3.u64 = system;
        GAME_FUNC_Object_Unlock(ctx, base);
        if (added > 0)
            GAME_FUNC_Save_Request(ctx, base);
        ctx = saved;
    }
    if (!g_inHub)
        return;
    if (g_framesInHub < SettleFrames && ++g_framesInHub == SettleFrames && completesave::AchievementsOff() &&
        !completesave::Requested())
    {
        const PPCContext saved = ctx;
        CollectAll(ctx, base, true);
        ctx = saved;
    }
    if (g_framesInHub < SettleFrames || !completesave::TakeRequest())
        return;
    completesave::Completed();
    const PPCContext saved = ctx;
    const std::vector<uint32_t> zones = StoryZones();
    for (const uint32_t zone : zones)
        CompleteZone(ctx, base, zone);
    const size_t quests = ResolveStoryQuests(ctx, base);
    const int collected = CollectAll(ctx, base, false);
    const size_t tracks = CompleteRaces(ctx, base);
    const auto [rank, perks] = MaxPortalMaster(ctx, base);
    const auto [emblemsFull, emblems] = RedeemEmblems(ctx, base);
    // The end credits play once on the next load of a completed story unless they were watched.
    if (const uint32_t state = SlotState(ctx, base))
        g_memory.Write<uint8_t>(state + game::SlotCreditsWatched, 1);
    GAME_FUNC_Save_Request(ctx, base);
    ctx = saved;
    fprintf(stderr,
        "[complete] %zu story zones completed, %zu story quests resolved, %d collectibles collected, %zu race tracks, "
        "%d of %zu emblems at their last tier, Portal Master rank %u (%d perks taken); saving\n",
        zones.size(), quests, collected, tracks, emblemsFull, emblems, rank, perks);
}

PPC_FUNC_IMPL(GAME_IMP(Pad_Update));
PPC_FUNC(GAME_HOOK(Pad_Update))
{
    GAME_IMP(Pad_Update)(ctx, base);
    CompleteSaveFrame(ctx, base);
}
#endif
