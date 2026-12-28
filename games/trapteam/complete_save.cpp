// The 100% save [TrapTeam] (games/trapteam/docs/complete_save.md, complete_save.h). Asked for in the F3 menu
// (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run; in the Academy, the slot's list gets what a
// finished game leaves in it (complete_save.h, Fills), and the game writes that list at its next save, as always. The slot's
// content opens are marked for the kernel, which keeps the slot's achievements off.
#include "complete_save.h"
#include "game_hooks.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "memory.h"
#include "script_objects.h"
#include "game.h"
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string_view>
#include <vector>
#include <ppc_config.h>
#include <ppc_context.h>

using namespace trapteam::script;
namespace tcs = trapteam::completesave;

namespace
{
    Global g_params("console save params");
    Global g_progress("level progression data");

    struct Param
    {
        uint32_t bit = 0, bits = 0, fields = 0;
        bool found = false;
        tcs::Layout Layout() const { return { bit, bits, fields }; }
    };

    Param ParamOf(uint32_t params, std::string_view name)
    {
        const uint32_t p = Member(params, name);
        if (W(p) != StructureVtable)
            return {};
        return { Value(Member(p, "bit index")), Value(Member(p, "num bits")), Value(Member(p, "fields total")), true };
    }

    // The list a save param lives in: the slot's, or the header's (shared by the four slots).
    uint32_t ValueList(uint32_t params, bool header)
    {
        return Target(Member(params, header ? "header save val set" : "save val set"));
    }

    // The bit's number in the list, 0 past its end.
    uint32_t WordOf(uint32_t list, uint32_t bit)
    {
        const uint32_t number = Item(list, tcs::PlaceOf(bit).word);
        return W(number) == NumberVtable ? number : 0;
    }

    bool Bit(uint32_t list, uint32_t bit)
    {
        const uint32_t number = WordOf(list, bit);
        return number != 0 && (Value(number) & tcs::PlaceOf(bit).mask) != 0;
    }

    bool SetBit(uint32_t list, uint32_t bit)
    {
        const uint32_t number = WordOf(list, bit);
        if (number == 0)
            return false;
        g_memory.Write<uint32_t>(number + NumberValue, Value(number) | tcs::PlaceOf(bit).mask);
        return true;
    }

    size_t ChaptersDone(uint32_t params)
    {
        const Param flags = ParamOf(params, "level flags");
        const uint32_t list = ValueList(params, false);
        size_t done = 0;
        for (uint32_t chapter = 0; flags.found && chapter < tcs::StoryChapters; chapter++)
            done += Bit(list, flags.bit + chapter * flags.bits + tcs::CompletedFlag) ? 1 : 0;
        return done;
    }

    bool InAcademy()
    {
        char level[64];
        game::CopyCurrentLevel(level, sizeof(level));
        return std::string_view(level).starts_with("level_hub_2014");
    }

    // The adventures as their ends leave them in play: done, and the story's open, so the Academy and the chapter
    // select read them before the slot is loaded again. The packs' stay as their figures leave them.
    size_t MarkAdventuresInPlay(uint32_t progress)
    {
        const uint32_t adventures = Member(progress, "adventure data");
        size_t marked = 0;
        for (uint32_t i = 0; i < 64; i++)
        {
            const uint32_t adventure = Item(adventures, i);
            if (adventure == 0)
                break;
            const uint32_t complete = Member(adventure, "complete"), unlocked = Member(adventure, "unlocked");
            if (W(complete) != NumberVtable || W(unlocked) != NumberVtable)
                continue;
            if (Value(complete) == 0)
                g_memory.Write<uint32_t>(complete + NumberValue, 1);
            if (i < tcs::StoryChapters)
                g_memory.Write<uint32_t>(unlocked + NumberValue, 1);
            marked++;
        }
        return marked;
    }

    // The list's numbers, read whole; empty if one is not a number.
    std::vector<uint32_t> ReadList(uint32_t list)
    {
        std::vector<uint32_t> words;
        for (uint32_t i = 0;; i++)
        {
            const uint32_t number = Item(list, i);
            if (number == 0)
                return words;
            if (W(number) != NumberVtable)
                return {};
            words.push_back(Value(number));
        }
    }

    void WriteList(uint32_t list, const std::vector<uint32_t>& words)
    {
        for (uint32_t i = 0; i < words.size(); i++)
            g_memory.Write<uint32_t>(Item(list, i) + NumberValue, words[i]);
    }

    void Complete(uint32_t params, uint32_t progress)
    {
        const Param options = ParamOf(params, "header - options flags"),
                    rewards = ParamOf(params, "portalmaster - rewards");
        const uint32_t list = ValueList(params, false), header = ValueList(params, true);
        std::vector<uint32_t> words = ReadList(list), headerWords = ReadList(header);
        if (!options.found || !rewards.found || words.empty() || headerWords.empty())
        {
            fprintf(stderr, "[complete] the save's layout was not found: nothing changed\n");
            return;
        }
        // Before the bits: a chapter's end can unlock an achievement.
        completesave::Completed();
        size_t filled = 0;
        for (const tcs::Fill& fill : tcs::Fills)
        {
            const Param p = ParamOf(params, fill.param);
            if (!p.found)
                fprintf(stderr, "[complete] no save param '%.*s'\n", int(fill.param.size()), fill.param.data());
            else if (tcs::FillParam(fill.header ? headerWords : words, p.Layout(), fill.value) == p.fields)
                filled++;
        }
        tcs::EarnRewards(words, rewards.Layout());
        WriteList(list, words);
        WriteList(header, headerWords);
        const bool beaten = SetBit(header, options.bit + tcs::StoryBeatenFlag * options.bits);
        const size_t inPlay = MarkAdventuresInPlay(progress);
        fprintf(stderr,
            "[complete] the save is completed: %zu of %zu params filled, %zu chapters read back done, %zu adventures "
            "marked in play, story beaten %s; the game saves it at its next save (a chapter, or Quit)\n",
            filled, std::size(tcs::Fills), ChaptersDone(params), inPlay, beaten ? "set" : "NOT set");
    }

    // Save_Slot_<n> is a slot's content; Save_Header is shared by the four.
    bool IsSlot(uint32_t contentData)
    {
        constexpr uint32_t FileName = 0x108;
        const char* name = static_cast<const char*>(g_memory.Translate(contentData + FileName));
        return strncmp(name, "Save_Slot_", 10) == 0;
    }
}

#if defined(GAME_HOOK_CompleteSave_Frame) && defined(GAME_HOOK_SaveContent_Open)
PPC_FUNC_IMPL(GAME_IMP(CompleteSave_Frame));
PPC_FUNC(GAME_HOOK(CompleteSave_Frame))
{
    // ARKEYAN_COMPLETE_SAVE=1 asks at start; =check only says, once in the Academy, how many chapters the save has done.
    static bool check = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_COMPLETE_SAVE");
        const std::string_view asked = value != nullptr ? value : "";
        if (asked == "1")
            completesave::Request();
        return asked == "check";
    }();
    // Found early: a slot's save asks whether it is a new game's.
    const uint32_t params = g_params.Get();
    if ((completesave::Requested() || check) && params != 0 && InAcademy())
        if (const uint32_t progress = g_progress.Get(); progress != 0)
        {
            if (check)
            {
                check = false;
                const Param options = ParamOf(params, "header - options flags");
                const std::vector<uint32_t> words = ReadList(ValueList(params, false)),
                                            headerWords = ReadList(ValueList(params, true));
                size_t full = 0;
                for (const tcs::Fill& fill : tcs::Fills)
                {
                    const std::vector<uint32_t>& read = fill.header ? headerWords : words;
                    std::vector<uint32_t> filled = read;
                    const Param p = ParamOf(params, fill.param);
                    tcs::FillParam(filled, p.Layout(), fill.value);
                    if (p.found && filled == read)
                        full++;
                    else
                        fprintf(
                            stderr, "[complete] '%.*s' is not complete\n", int(fill.param.size()), fill.param.data());
                }
                fprintf(stderr,
                    "[complete] in the Academy, the save has %zu of %u chapters done, %zu of %zu params complete, "
                    "story beaten %s\n",
                    ChaptersDone(params), tcs::StoryChapters, full, std::size(tcs::Fills),
                    Bit(ValueList(params, true), options.bit + tcs::StoryBeatenFlag * options.bits) ? "yes" : "no");
            }
            if (completesave::TakeRequest())
                Complete(params, progress);
        }
    GAME_IMP(CompleteSave_Frame)(ctx, base);
}

// A slot's content opened to read (open existing) or to write (create always). A save made while the first chapter is
// not done is a new game's: a completed slot it replaces loses its mark.
PPC_FUNC_IMPL(GAME_IMP(SaveContent_Open));
PPC_FUNC(GAME_HOOK(SaveContent_Open))
{
    constexpr uint32_t OpenExisting = 3;
    const bool slot = IsSlot(ctx.r5.u32), load = (ctx.r6.u32 & 0xF) == OpenExisting;
    if (!slot)
    {
        GAME_IMP(SaveContent_Open)(ctx, base);
        return;
    }
    const uint32_t params = g_params.Get();
    const bool newGame = !load && params != 0 && ChaptersDone(params) == 0;
    {
        completesave::SlotScope scope(load      ? completesave::Scope::Load
                                      : newGame ? completesave::Scope::SaveNewGame
                                                : completesave::Scope::Save);
        GAME_IMP(SaveContent_Open)(ctx, base);
    }
    if (load && ctx.r3.u32 == 0)
        recompachievements::SaveLoaded(gpu::FramesPresented());
}
#endif
