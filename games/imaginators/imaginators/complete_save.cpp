// The 100% save [Imaginators] (games/imaginators/imaginators/docs/complete_save.md; complete_save.h for what it raises). Asked for
// in the F3 menu (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run; the next time the slot in play
// enters the Academy, the game's own calls give every level its stars, collect the collectibles, make every creation
// class, time every race, reach and claim the emblems, set the story's end and unlock Nightmare. Each marks the slot to be saved, and the game saves it itself. The
// slot loads and saves are marked for the kernel, which keeps the slot's achievements off.
#include "complete_save.h"
#include "game.h"
#include "game_hooks.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "host/shared_collection.h"
#include "alchemy/shared_toys.h"
#include "imaginators.h"
#include "memory.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_FUNC_Complete_Collect
PPC_EXTERN_FUNC(GAME_FUNC_Complete_Handle);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_ZoneStars);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_Collect);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_GameStateSet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_EmblemClaim);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_IntGet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_IntSet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_BoolSet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_NightmareUnlock);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_ClassMade);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_RaceTimeGet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_RaceTimeSet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_RaceSecondGet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_RaceSecondSet);
PPC_EXTERN_FUNC(GAME_FUNC_Complete_PlayerInPlay);

namespace
{
    using namespace imaginators::completesave;
    using game::complete::List;

    uint32_t Word(uint32_t address) { return address != 0 ? g_memory.Read<uint32_t>(address) : 0; }

    uint32_t Call(PPCContext& ctx, uint8_t* base, PPCFunc* function, uint32_t r3, uint32_t r4 = 0, uint32_t r5 = 0,
        uint32_t r6 = 0)
    {
        const PPCContext saved = ctx;
        ctx.r3.u64 = r3;
        ctx.r4.u64 = r4;
        ctx.r5.u64 = r5;
        ctx.r6.u64 = r6;
        function(ctx, base);
        const uint32_t result = ctx.r3.u32;
        ctx = saved;
        return result;
    }

    // A list's items: count at +8, items at +0x14.
    template <typename Each>
    void ForEach(uint32_t list, Each each)
    {
        const uint32_t count = Word(list + List::Count), items = Word(list + List::Items);
        for (uint32_t i = 0; i < count && items != 0; i++)
            each(items + 4 * i);
    }

    // The save record of the slot in play (its header's flags), 0 when none is.
    uint32_t SlotRecord()
    {
        using namespace game::complete;
        const uint32_t slot = Word(SaveManager + SaveSlot);
        return slot < SlotCount ? SaveManager + SaveRecords + slot * SaveRecordSize : 0;
    }

    // Every level its three stars, as a level's end gives them.
    int Stars(PPCContext& ctx, uint8_t* base)
    {
        using namespace game::complete;
        int zones = 0;
        ForEach(Word(Word(ZoneSystem) + ZoneSystemList), [&](uint32_t item) {
            const uint32_t zone = Call(ctx, base, GAME_FUNC_Complete_Handle, item);
            const uint32_t save = zone != 0 ? Word(zone + ZoneSave) : 0;
            if (save == 0 || Word(zone + ZoneType) == ZoneTypeExcluded)
                return;
            Call(ctx, base, GAME_FUNC_Complete_ZoneStars, save, 3, uint32_t(-1));
            zones++;
        });
        return zones;
    }

    // The game's collect for each tracker of the types; it skips those it already has or refuses.
    int Collect(PPCContext& ctx, uint8_t* base, uint32_t trackers)
    {
        using namespace game::complete;
        int collected = 0;
        for (uint32_t type : TrackerTypes)
        {
            const uint32_t entry = Word(trackers + TrackersByType) + type * TrackerEntrySize;
            const uint32_t count = Word(entry), items = Word(entry + TrackerEntryItems);
            for (uint32_t i = 0; i < count && items != 0; i++)
            {
                const uint32_t tracker = Word(items + 4 * i);
                if (tracker == 0 || g_memory.Read<uint8_t>(tracker + TrackerCollected) != 0)
                    continue;
                Call(ctx, base, GAME_FUNC_Complete_Collect, trackers, tracker, 0, 0); // player 0, no popup
                collected += g_memory.Read<uint8_t>(tracker + TrackerCollected) != 0 ? 1 : 0;
            }
        }
        return collected;
    }

    // Each emblem's goal reached (its game variables or game state raised to its last tier), then every reached tier
    // claimed with its reward, as the emblems screen does. The collectible, three-star, races' and creation classes'
    // emblems were reached by the steps before.
    int ClaimEmblems(PPCContext& ctx, uint8_t* base, uint32_t framework)
    {
        using namespace game::complete;
        int tiers = 0;
        ForEach(Word(Word(framework + EmblemManager) + EmblemList), [&](uint32_t item) {
            const uint32_t emblem = Word(item);
            const uint32_t tierList = Word(emblem + EmblemTiers);
            const uint32_t tierCount = Word(tierList + List::Count);
            if (emblem == 0 || tierCount == 0)
                return;
            const uint32_t last = Word(Word(tierList + List::Items) + 4 * (tierCount - 1));
            if (Word(emblem) == EmblemGameVariablesVtable)
            {
                int32_t target = 0;
                ForEach(tierList,
                    [&](uint32_t tier) { target = std::max(target, int32_t(Word(Word(tier) + TierVariableTarget))); });
                ForEach(Word(emblem + EmblemVariables), [&](uint32_t handle) {
                    const uint32_t variable = Call(ctx, base, GAME_FUNC_Complete_Handle, handle);
                    if (variable == 0)
                        return;
                    if (Word(variable) == BoolVariableVtable)
                        Call(ctx, base, GAME_FUNC_Complete_BoolSet, variable, 1);
                    else
                        Call(ctx, base, GAME_FUNC_Complete_IntSet, variable,
                            uint32_t(Raised(int32_t(Call(ctx, base, GAME_FUNC_Complete_IntGet, variable)), target)));
                });
            }
            else if (Word(emblem) == EmblemGameStateVtable)
                Call(ctx, base, GAME_FUNC_Complete_GameStateSet, Word(framework + GameState),
                    Word(emblem + EmblemGameStateKey), Word(last + TierGameStateTarget), GameStateRaise);
            Call(ctx, base, GAME_FUNC_Complete_EmblemClaim, emblem);
            tiers += int32_t(Word(emblem + EmblemLastRewardedTier)) + 1;
        });
        return tiers;
    }

    // A game variable by name: the variable store's keys are handles whose +8 is the name's hash.
    uint32_t Variable(PPCContext& ctx, uint8_t* base, uint32_t framework, std::string_view name)
    {
        using namespace game::complete;
        const uint32_t table = Word(Word(Word(framework + GameState) + GameStateVariables) + VariableTable);
        const uint32_t keys = Word(table + VariableKeys), capacity = Word(table + VariableKeysBytes) / 4;
        const uint32_t hash = NameHash(name);
        for (uint32_t i = 0; i < capacity && keys != 0; i++)
        {
            const uint32_t key = Word(keys + 4 * i);
            if (key != 0 && key != 0xFFFFFFFF && Word(key + HandleNameHash) == hash)
                return Call(ctx, base, GAME_FUNC_Complete_Handle, keys + 4 * i);
        }
        return 0;
    }

    // The story's end, raised only; false when a variable is missing.
    bool FinishStory(PPCContext& ctx, uint8_t* base, uint32_t framework)
    {
        bool all = true;
        bool progressed = false;
        auto raise = [&](const StoryValue& value) {
            const uint32_t variable = Variable(ctx, base, framework, value.name);
            if (variable == 0)
            {
                fprintf(stderr, "[complete] no game variable %.*s\n", int(value.name.size()), value.name.data());
                all = false;
                return false;
            }
            const int32_t current = int32_t(Call(ctx, base, GAME_FUNC_Complete_IntGet, variable));
            if (Raised(current, value.value) == current)
                return false;
            Call(ctx, base, GAME_FUNC_Complete_IntSet, variable, uint32_t(value.value));
            return true;
        };
        for (const StoryValue& value : imaginators::completesave::Story)
            progressed |= raise(value) && value.name == MapProgression;
        if (progressed)
            raise(MapLocations);
        // The header's flags, as the last chapter's end and the credits set them.
        if (const uint32_t record = SlotRecord(); record != 0)
        {
            g_memory.Write<uint8_t>(record + game::complete::RecordCreditsWatched, 1);
            g_memory.Write<uint8_t>(record + game::complete::RecordStoryCompleted, 1);
        }
        return all;
    }

    // Every creation class made, as a creation's first build of that class does.
    void Classes(PPCContext& ctx, uint8_t* base, uint32_t framework)
    {
        using namespace game::complete;
        const uint32_t classes = Word(framework + CreationClasses);
        for (uint32_t c = 1; c <= ClassCount && classes != 0; c++)
            Call(ctx, base, GAME_FUNC_Complete_ClassMade, classes, c);
    }

    // A time in every race at each difficulty, through the setters a race's end calls; a time already set is kept.
    int Races(PPCContext& ctx, uint8_t* base, uint32_t framework)
    {
        using namespace game::complete;
        const uint32_t player = Call(ctx, base, GAME_FUNC_Complete_PlayerInPlay, Word(framework + Players));
        int races = 0;
        ForEach(Word(Word(ZoneSystem) + ZoneSystemZones), [&](uint32_t item) {
            const uint32_t zone = Word(item);
            const uint32_t save = zone != 0 && Word(zone + ZoneKind) == ZoneKindRace ? Word(zone + ZoneSave) : 0;
            if (save == 0)
                return;
            for (uint32_t d = 0; d < RaceDifficulties; d++)
            {
                if (Call(ctx, base, GAME_FUNC_Complete_RaceTimeGet, save, d, player) == NoTime)
                    Call(ctx, base, GAME_FUNC_Complete_RaceTimeSet, save, RaceBestTime, d, player);
                if (Call(ctx, base, GAME_FUNC_Complete_RaceSecondGet, save, d, player) == NoTime)
                    Call(ctx, base, GAME_FUNC_Complete_RaceSecondSet, save, RaceSecondRecord, d, player);
            }
            races++;
        });
        return races;
    }

    void Complete(PPCContext& ctx, uint8_t* base)
    {
        using namespace game::complete;
        const uint32_t framework = Word(Framework);
        const uint32_t trackers = Word(framework + Trackers);
        if (framework == 0 || trackers == 0 || SlotRecord() == 0)
        {
            fprintf(stderr, "[complete] no slot in play: nothing done\n");
            return;
        }
        // Before the rest: a claimed emblem can unlock an achievement.
        ::completesave::Completed();
        const int zones = Stars(ctx, base);
        const int collected = Collect(ctx, base, trackers);
        Classes(ctx, base, framework);
        const int races = Races(ctx, base, framework);
        const int tiers = ClaimEmblems(ctx, base, framework);
        const bool story = FinishStory(ctx, base, framework);
        Call(ctx, base, GAME_FUNC_Complete_NightmareUnlock, 0);
        fprintf(stderr,
            "[complete] the save is completed: %d levels starred, %d collectibles collected, %d races timed, every "
            "creation class made, %d emblem tiers claimed, story %s, Nightmare unlocked; the game saves it\n",
            zones, collected, races, tiers, story ? "finished" : "partly finished");
    }
}

// The shared collection (host/shared_collection.h): each zone a slot enters, a new game's first included.
void imaginators::ShareCollection(PPCContext& ctx, uint8_t* base)
{
    alchemy::ShareToys(ctx, base, Word(Word(game::complete::Framework) + game::complete::Trackers));
}

void imaginators::CompleteSaveAcademy(PPCContext& ctx, uint8_t* base)
{
    // ARKEYAN_COMPLETE_SAVE=1 asks at start; =check only says, in the Academy, whether the slot's story is finished.
    static const bool check = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_COMPLETE_SAVE");
        const std::string_view asked = value != nullptr ? value : "";
        if (asked == "1")
            ::completesave::Request();
        return asked == "check";
    }();
    if (check)
    {
        const uint32_t record = SlotRecord();
        fprintf(stderr, "[complete] in the Academy, story completed %d (ARKEYAN_COMPLETE_SAVE=check)\n",
            record != 0 ? g_memory.Read<uint8_t>(record + game::complete::RecordStoryCompleted) : -1);
    }
    if (::completesave::TakeRequest())
        Complete(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Complete_SlotWrite));
// (save manager, the content to write, ...): a slot or the options.
PPC_FUNC(GAME_HOOK(Complete_SlotWrite))
{
    using namespace game::complete;
    const uint32_t content = ctx.r4.u32 - (SaveManager + SlotContents);
    if (content % ContentDataSize != 0 || content / ContentDataSize >= SlotCount)
        return GAME_IMP(Complete_SlotWrite)(ctx, base);
    // A slot whose story is not finished is a new game's: a completed slot it replaces loses its mark.
    const uint32_t record = SlotRecord();
    const bool newGame = record == 0 || g_memory.Read<uint8_t>(record + RecordStoryCompleted) == 0;
    ::completesave::SlotScope scope(newGame ? ::completesave::Scope::SaveNewGame : ::completesave::Scope::Save);
    GAME_IMP(Complete_SlotWrite)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Complete_SlotRead));
// (save manager, ?, ?, the content to read): a slot or the options.
PPC_FUNC(GAME_HOOK(Complete_SlotRead))
{
    using namespace game::complete;
    const uint32_t content = ctx.r6.u32 - (SaveManager + SlotContents);
    if (content % ContentDataSize != 0 || content / ContentDataSize >= SlotCount)
        return GAME_IMP(Complete_SlotRead)(ctx, base);
    ::completesave::SlotScope scope(::completesave::Scope::Load);
    GAME_IMP(Complete_SlotRead)(ctx, base);
    recompachievements::SaveLoaded(gpu::FramesPresented());
}
#else
void imaginators::CompleteSaveAcademy(PPCContext&, uint8_t*) {}
void imaginators::ShareCollection(PPCContext&, uint8_t*) {}
#endif
