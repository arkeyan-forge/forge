// The 100% save [Lux] [SSA] (docs/engines/lux/complete_save.md, complete_save.h for the levels). Asked for in the F3
// menu (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run; in the hub, every story level is recorded
// as its own end records it, and that record asks the game to save. The slot loads and saves are marked for the kernel,
// which keeps the slot's achievements off.
#include "complete_save.h"
#include "game.h"
#include "game_hooks.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "host/shared_collection.h"
#include "host/figures/figure_catalog.h"
#include "memory.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <optional>
#include <string_view>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_FUNC_Progress_Get) && defined(GAME_FUNC_Progress_RecordLevel) && defined(GAME_HOOK_StoryFlag_Get) &&  \
    defined(GAME_FUNC_Progress_Rewards) && defined(GAME_FUNC_Progress_ReadChallenges)
PPC_EXTERN_FUNC(GAME_FUNC_Progress_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Progress_RecordLevel);
PPC_EXTERN_FUNC(GAME_HOOK_StoryFlag_Get);
PPC_EXTERN_FUNC(GAME_FUNC_Progress_FindRecord);
PPC_EXTERN_FUNC(GAME_FUNC_Ref_Release);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Find);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Make);
PPC_EXTERN_FUNC(GAME_FUNC_Value_Set);
PPC_EXTERN_FUNC(GAME_FUNC_Progress_Rewards);
PPC_EXTERN_FUNC(GAME_FUNC_Property_Commit);
PPC_EXTERN_FUNC(GAME_FUNC_Progress_ReadChallenges);
PPC_EXTERN_FUNC(GAME_HOOK_Progress_LevelStats);

namespace
{
    // Whether the save's progress has the level done, as the chapter select and the hub ask it.
    bool LevelDone(PPCContext& ctx, uint8_t* base, uint32_t level)
    {
        const PPCContext saved = ctx;
        GAME_FUNC_Progress_Get(ctx, base);
        ctx.r4.u64 = level;
        GAME_HOOK_StoryFlag_Get(ctx, base);
        const bool done = (ctx.r3.u32 & 0xFF) != 0;
        ctx = saved;
        return done;
    }

    // A property table of the game, read and written through its own functions. Every call keeps the caller's context.
    struct Table
    {
        PPCContext& ctx;
        uint8_t* base;
        uint32_t table;

        // The property (type at +12, integer at +16), 0 when the table has no such key.
        uint32_t Find(uint32_t key) const
        {
            const PPCContext saved = ctx;
            ctx.r1.u64 -= 128;
            const uint32_t out = ctx.r1.u32 + 80;
            ctx.r3.u64 = out;
            ctx.r4.u64 = table;
            ctx.r5.u64 = key;
            GAME_FUNC_Property_Find(ctx, base);
            const uint32_t property = g_memory.Read<uint32_t>(out);
            ctx = saved;
            return property;
        }

        std::optional<uint32_t> Read(uint32_t key) const
        {
            const uint32_t property = Find(key);
            if (property == 0 || g_memory.Read<uint32_t>(property + 12) != 1)
                return std::nullopt;
            return g_memory.Read<uint32_t>(property + 16);
        }

        // Copies the values into what the slot saves: one key, or 0 for every key but a level's totals.
        void Commit(uint32_t key = 0) const
        {
            const PPCContext saved = ctx;
            ctx.r3.u64 = table;
            ctx.r4.u64 = key;
            GAME_FUNC_Property_Commit(ctx, base);
            ctx = saved;
        }

        void Write(uint32_t key, uint32_t value) const
        {
            uint32_t property = Find(key);
            const PPCContext saved = ctx;
            ctx.r1.u64 -= 128;
            const uint32_t out = ctx.r1.u32 + 80, integer = ctx.r1.u32 + 88;
            if (property == 0)
            {
                g_memory.Write<uint32_t>(out, 0);
                ctx.r3.u64 = out;
                ctx.r4.u64 = table;
                ctx.r5.u64 = key;
                ctx.r6.u64 = 1;
                ctx.r7.u64 = 0;
                ctx.r8.u64 = 0;
                GAME_FUNC_Property_Make(ctx, base);
                property = g_memory.Read<uint32_t>(out);
            }
            if (property != 0)
            {
                g_memory.Write<uint32_t>(integer, 1);
                g_memory.Write<uint32_t>(integer + 4, value);
                ctx.r3.u64 = property + 12;
                ctx.r4.u64 = integer;
                GAME_FUNC_Value_Set(ctx, base);
            }
            ctx = saved;
        }
    };

    // Calls fn(table) with each story level's record (Kaos' arena has none: Chapter 22's record holds it).
    template <typename Fn>
    void EachRecord(PPCContext& ctx, uint8_t* base, uint32_t progress, Fn fn)
    {
        for (uint32_t level : lux::StoryLevels)
        {
            const PPCContext saved = ctx;
            ctx.r1.u64 -= 128;
            const uint32_t out = ctx.r1.u32 + 80;
            g_memory.Write<uint32_t>(out, 0);
            g_memory.Write<uint32_t>(out + 4, 0);
            ctx.r3.u64 = out;
            ctx.r4.u64 = progress;
            ctx.r5.u64 = level;
            GAME_FUNC_Progress_FindRecord(ctx, base);
            const uint32_t record = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
            ctx = saved;
            if (record != 0)
                fn(Table{ ctx, base, record });
            if (reference != 0)
            {
                ctx.r3.u64 = reference;
                GAME_FUNC_Ref_Release(ctx, base);
                ctx = saved;
            }
        }
    }

    uint32_t ProgressOf(PPCContext& ctx, uint8_t* base)
    {
        const PPCContext saved = ctx;
        GAME_FUNC_Progress_Get(ctx, base);
        const uint32_t progress = ctx.r3.u32;
        ctx = saved;
        return progress;
    }

    // A level started since the shared collection's last turn.
    constexpr int ShareSettleFrames = 60;
    std::atomic<bool> g_sharePending{ false };

    // The shared collection (host/shared_collection.h): the Skylanders the collection played in other games, seen in
    // this save as when they come on the portal. The game saves them at its next save.
    void ShareSeen(PPCContext& ctx, uint8_t* base)
    {
        if (!sharedcollection::Enabled())
            return;
        const Table seen{ ctx, base, g_memory.Read<uint32_t>(ProgressOf(ctx, base) + game::ProgressSeen) };
        if (seen.table == 0)
            return;
        int added = 0;
        for (const collection::Figure& figure : sharedcollection::Figures())
        {
            const figures::ToyInfo* toy = figures::FindToy(figure.type, "ssa");
            if (toy == nullptr || toy->portrait == nullptr)
                continue;
            const uint32_t key = lux::LevelComplete::Crc(toy->portrait);
            if (std::ranges::find(lux::Skylanders, key) == lux::Skylanders.end() || seen.Read(key).value_or(0) != 0)
                continue;
            seen.Write(key, 1);
            seen.Commit(key);
            added++;
        }
        sharedcollection::Report(added);
    }

    // The Heroic Challenges the game holds unlocked for good (its list's flags, read from the save at the load).
    size_t ChallengesOpen(PPCContext& ctx, uint8_t* base)
    {
        const uint32_t list = ProgressOf(ctx, base) + game::ProgressChallenges;
        size_t open = 0;
        for (uint32_t node = g_memory.Read<uint32_t>(list + 4); node != list; node = g_memory.Read<uint32_t>(node + 4))
            open += g_memory.Read<uint8_t>(node + game::ChallengeUnlocked) != 0 ? 1 : 0;
        return open;
    }

    // How many of `keys` a table of the progress (the tallies by default) holds.
    template <size_t N>
    size_t Held(
        PPCContext& ctx, uint8_t* base, const std::array<uint32_t, N>& keys, uint32_t at = game::ProgressTallies)
    {
        const Table tallies{ ctx, base, g_memory.Read<uint32_t>(ProgressOf(ctx, base) + at) };
        if (tallies.table == 0)
            return 0;
        return static_cast<size_t>(std::count_if(
            keys.begin(), keys.end(), [&tallies](uint32_t key) { return tallies.Read(key).value_or(0) != 0; }));
    }

    // Every story level's record brought to its three stars, the tallies raised by what was added, then the rewards
    // the tallies have earned, as a pickup asks them, and every Heroic Challenge unlocked. Returns the finds added;
    // `records` the records completed, `challenges` the Heroic Challenges unlocked.
    uint32_t CompleteRecords(PPCContext& ctx, uint8_t* base, size_t& records, size_t& challenges)
    {
        const uint32_t progress = ProgressOf(ctx, base);
        std::array<uint32_t, lux::Collectibles.size()> added{};
        EachRecord(ctx, base, progress, [&](const Table& table) {
            const lux::CompletedRecord done = lux::CompleteRecord([&table](uint32_t key) { return table.Read(key); });
            for (size_t i = 0; i < done.count; i++)
                table.Write(done.writes[i].key, done.writes[i].value);
            table.Commit();
            for (size_t i = 0; i < added.size(); i++)
                added[i] += done.tally[i];
            records++;
        });
        const Table tallies{ ctx, base, g_memory.Read<uint32_t>(progress + game::ProgressTallies) };
        uint32_t finds = 0;
        for (size_t i = 0; i < added.size(); i++)
        {
            const uint32_t key = lux::Collectibles[i].tally;
            if (added[i] != 0)
            {
                tallies.Write(key, tallies.Read(key).value_or(0) + added[i]);
                tallies.Commit(key);
            }
            finds += added[i];
        }
        for (uint32_t mask : lux::ChapterStarMasks)
        {
            tallies.Write(mask, tallies.Read(mask).value_or(0) | lux::AllChapters);
            tallies.Commit(mask);
        }
        const uint32_t list = progress + game::ProgressChallenges;
        uint32_t unlocked = tallies.Read(lux::ChallengesUnlocked).value_or(0);
        for (uint32_t node = g_memory.Read<uint32_t>(list + 4); node != list; node = g_memory.Read<uint32_t>(node + 4))
            unlocked |= lux::ChallengeBit(g_memory.Read<uint32_t>(node + game::ChallengeIndex));
        tallies.Write(lux::ChallengesUnlocked, unlocked);
        tallies.Commit(lux::ChallengesUnlocked);
        const auto hold = [](const Table& table, uint32_t key) {
            if (table.Read(key).value_or(0) != 0)
                return false;
            table.Write(key, 1);
            table.Commit(key);
            return true;
        };
        for (uint32_t item : lux::SoulGems)
            hold(tallies, item);
        for (uint32_t item : lux::LegendaryTreasures)
            hold(tallies, item);
        for (uint32_t item : lux::StoryScrolls)
            hold(tallies, item);
        // As the game's own unlock does, without its notice for each.
        uint32_t given = tallies.Read(lux::AccoladesGiven).value_or(0);
        for (uint32_t accolade : lux::Accolades)
            given += hold(tallies, accolade) ? 1 : 0;
        tallies.Write(lux::AccoladesGiven, given);
        tallies.Commit(lux::AccoladesGiven);
        hold(tallies, lux::GrandAdmiral);
        if (const Table seen{ ctx, base, g_memory.Read<uint32_t>(progress + game::ProgressSeen) }; seen.table != 0)
            for (uint32_t skylander : lux::Skylanders)
                hold(seen, skylander);
        const PPCContext saved = ctx;
        ctx.r3.u64 = progress;
        GAME_FUNC_Progress_ReadChallenges(ctx, base);
        ctx = saved;
        challenges = ChallengesOpen(ctx, base);
        for (uint32_t kind = 1; kind <= 4; kind++)
        {
            ctx.r3.u64 = progress;
            ctx.r4.u64 = kind;
            GAME_FUNC_Progress_Rewards(ctx, base);
            ctx = saved;
        }
        return finds;
    }

    // The story levels with Chapter Select's three stars, as the game reckons them from the record: the story (all
    // missions), the dare (enemies, areas, time) and the finds.
    size_t LevelsWithStars(PPCContext& ctx, uint8_t* base)
    {
        constexpr uint32_t Stars = 1u << 3 | 1u << 8 | 1u << 14;
        const uint32_t progress = ProgressOf(ctx, base);
        size_t stars = 0;
        for (uint32_t level : lux::StoryLevels)
        {
            const PPCContext saved = ctx;
            ctx.r3.u64 = progress;
            ctx.r4.u64 = level;
            GAME_HOOK_Progress_LevelStats(ctx, base);
            stars += (g_memory.Read<uint32_t>(ctx.r3.u32 + game::LevelStatsFlags) & Stars) == Stars ? 1 : 0;
            ctx = saved;
        }
        return stars;
    }

    size_t LevelsDone(PPCContext& ctx, uint8_t* base)
    {
        size_t done = 0;
        for (uint32_t level : lux::StoryLevels)
            done += LevelDone(ctx, base, level) ? 1 : 0;
        return done;
    }
}

void lux::CompleteSaveFrame(PPCContext& ctx, uint8_t* base)
{
    // ARKEYAN_COMPLETE_SAVE=1 asks at start; =check only says, once in the hub, how many story levels the save has done.
    static bool check = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_COMPLETE_SAVE");
        const std::string_view asked = value != nullptr ? value : "";
        if (asked == "1")
            completesave::Request();
        return asked == "check";
    }();
    const uint32_t level = g_memory.Read<uint32_t>(game::LevelManager + game::LevelCurrent);
    // Each level start but the menu's, a new game's first included, once it has settled: the slot's progress is the
    // one in play by then (at a read's end it is still replaced).
    static uint32_t shareLevel = 0;
    static int shareFrames = 0;
    if (level != shareLevel)
    {
        shareLevel = level;
        shareFrames = 0;
        g_sharePending.store(level != 0);
    }
    else if (shareFrames < ShareSettleFrames)
        ++shareFrames;
    else if (g_sharePending.exchange(false) && !game::InMenuLevel())
        ShareSeen(ctx, base);
    if (!completesave::Requested() && !check)
        return;
    if (level != HubLevel || g_memory.Read<uint32_t>(game::PausedFlag) != 0 ||
        g_memory.Read<uint32_t>(game::MenuState) != 0)
        return;
    if (check)
    {
        check = false;
        fprintf(stderr,
            "[complete] in the hub, the save has %zu of %zu story levels done, %zu levels with three stars, %zu "
            "Heroic Challenges unlocked, %zu soul gems, %zu legendary treasures, %zu story scrolls, %zu accolades, %zu "
            "Skylanders "
            "(ARKEYAN_COMPLETE_SAVE=check)\n",
            LevelsDone(ctx, base), StoryLevels.size(), LevelsWithStars(ctx, base), ChallengesOpen(ctx, base),
            Held(ctx, base, SoulGems), Held(ctx, base, LegendaryTreasures), Held(ctx, base, StoryScrolls),
            Held(ctx, base, Accolades) + Held(ctx, base, std::array{ GrandAdmiral }),
            Held(ctx, base, Skylanders, game::ProgressSeen));
    }
    if (!completesave::TakeRequest())
        return;
    // Before the records: a level's end can unlock an achievement.
    completesave::Completed();
    const PPCContext saved = ctx;
    // The finds first: the story's records below end in the save that keeps them.
    size_t records = 0, challenges = 0;
    const uint32_t finds = CompleteRecords(ctx, base, records, challenges);
    for (uint32_t story : StoryLevels)
    {
        GAME_FUNC_Progress_Get(ctx, base);
        ctx.r4.u64 = story;
        ctx.r5.u64 = 0; // a level's end, not a Heroic Challenge's
        GAME_FUNC_Progress_RecordLevel(ctx, base);
    }
    ctx = saved;
    fprintf(stderr,
        "[complete] the save is completed: %zu story levels recorded in the hub, %zu read back done; %zu level "
        "records completed (%u finds added), %zu levels read back with three stars, %zu Heroic Challenges unlocked, "
        "%zu soul gems, %zu legendary treasures, %zu story scrolls, %zu accolades, %zu Skylanders; the game saves it\n",
        StoryLevels.size(), LevelsDone(ctx, base), records, finds, LevelsWithStars(ctx, base), challenges,
        Held(ctx, base, SoulGems), Held(ctx, base, LegendaryTreasures), Held(ctx, base, StoryScrolls),
        Held(ctx, base, Accolades) + Held(ctx, base, std::array{ GrandAdmiral }),
        Held(ctx, base, Skylanders, game::ProgressSeen));
}

#if defined(GAME_HOOK_SaveSlot_Write) && defined(GAME_HOOK_SaveSlot_Read)
// A save made before the first chapter's end is a new game's: a completed slot it replaces loses its mark.
PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Write));
PPC_FUNC(GAME_HOOK(SaveSlot_Write))
{
    const bool newGame = !LevelDone(ctx, base, lux::StoryLevels[0]);
    completesave::SlotScope scope(newGame ? completesave::Scope::SaveNewGame : completesave::Scope::Save);
    GAME_IMP(SaveSlot_Write)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(SaveSlot_Read));
PPC_FUNC(GAME_HOOK(SaveSlot_Read))
{
    // The request's third word is how much of the save to read: 0 when only the slot's header is (the slots' menu, and
    // after every autosave).
    const bool whole = g_memory.Read<uint32_t>(ctx.r4.u32 + 8) != 0;
    completesave::SlotScope scope(completesave::Scope::Load);
    GAME_IMP(SaveSlot_Read)(ctx, base);
    if (whole && uint8_t(ctx.r3.u32) != 0)
        recompachievements::SaveLoaded(gpu::FramesPresented());
}
#endif
#else
void lux::CompleteSaveFrame(PPCContext&, uint8_t*) {}
#endif
