// The 100% save [TrapTeam] (games/trap-team/trapteam/docs/complete_save.md, complete_save.h). Asked for in the F3 menu
// (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run; in the Academy, the slot's list gets what a
// finished game leaves in it (complete_save.h, Fills), and the game writes that list at its next save, as always. The slot's
// content opens are marked for the kernel, which keeps the slot's achievements off.
#include "complete_save.h"
#include "game_hooks.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "host/shared_collection.h"
#include "memory.h"
#include "script_objects.h"
#include "shared_toys.h"
#include "game.h"
#include <cstdio>
#include <cstring>
#include <atomic>
#include <iterator>
#include <string>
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
    Global g_toyData("toy data");
    // A level started since the shared collection's last turn.
    std::atomic<bool> g_sharePending{ false };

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

    uint32_t Set(uint32_t object) { return W(object) == ReferenceVtable ? Target(object) : object; }

    // The load hint of `set` whose 'item code' is the toy's type, 0 if none.
    uint32_t HintOf(uint32_t set, uint32_t type)
    {
        for (uint32_t i = 0;; i++)
        {
            const uint32_t hint = Set(Item(set, i));
            if (hint == 0)
                return 0;
            if (Value(Member(hint, "item code")) == type)
                return hint;
        }
    }

    // A trap's sculpt: its deco id's place in the 'valid deco ids' of its 'trap level loads' entry, -1 if none.
    int TrapSculpt(uint32_t toyData, uint32_t type, uint32_t deco)
    {
        const uint32_t loads = Set(Member(toyData, "trap level loads"));
        for (uint32_t i = 0;; i++)
        {
            const uint32_t load = Set(Item(loads, i));
            if (load == 0)
                return -1;
            if (Value(Member(load, "trap toy id")) != type)
                continue;
            const uint32_t decos = Set(Member(load, "valid deco ids"));
            for (uint32_t d = 0;; d++)
            {
                const uint32_t number = Item(decos, d);
                if (number == 0)
                    return -1;
                if (Value(number) == deco)
                    return int(d);
            }
        }
    }

    // Whether the list of numbers holds the value.
    bool Holds(uint32_t list, uint32_t value)
    {
        for (uint32_t i = 0;; i++)
        {
            const uint32_t number = Item(list, i);
            if (number == 0)
                return false;
            if (Value(number) == value)
                return true;
        }
    }

    // Whether the toy has any of its kinds: its first bit, or one of its group's in 'sky1 alt character lookups' (a
    // Spyro's Adventure Skylander and its alternates count as one).
    bool AnyCollected(uint32_t toyData, const std::vector<uint32_t>& words, tcs::Layout toys, uint32_t hint)
    {
        const auto any = [&](uint32_t h) { return h != 0 && tcs::Field(words, toys, Value(Member(h, "save offset"))); };
        if (any(hint))
            return true;
        const uint32_t lookups = Set(Member(toyData, "sky1 alt character lookups"));
        for (uint32_t i = 0;; i++)
        {
            const uint32_t lookup = Set(Item(lookups, i));
            if (lookup == 0)
                return false;
            const uint32_t normal = Set(Member(lookup, "normal")), alt = Set(Member(lookup, "alt"));
            if ((normal == hint || alt == hint) && (any(normal) || any(alt)))
                return true;
        }
    }

    // One more in a count field, kept within its width.
    void Raise(std::vector<uint32_t>& words, const Param& p, uint32_t field)
    {
        if (!p.found || field >= p.fields)
            return;
        const uint32_t value = tcs::Field(words, p.Layout(), field);
        if (value + 1 < (1u << p.bits))
            tcs::SetField(words, p.Layout(), field, value + 1);
    }

    // The shared collection (host/shared_collection.h): each toy of the collection played in another game gets its bit
    // in the header's toy collection, as 'System - Save - Toy Collection - Tag Collect/Check' sets it when the toy comes
    // on the portal (shared_toys.h). The game saves the header at its next save.
    void ShareToys(uint32_t params)
    {
        const uint32_t toyData = g_toyData.Get();
        const uint32_t header = ValueList(params, true);
        std::vector<uint32_t> words = ReadList(header);
        if (toyData == 0 || words.empty())
            return;
        namespace st = trapteam::sharedtoys;
        struct Source
        {
            const char* set;
            const char* param;
            st::Kind kind;
        };
        static constexpr Source Sources[] = {
            { "character level loads", "collection - toys", st::Kind::Character },
            { "magic item level loads", "collection - toys - items", st::Kind::Item },
            { "swapper top loads", "collection - toys - swapper tops", st::Kind::SwapperTop },
            { "soul cages", "collection - toys - traps", st::Kind::Trap },
        };
        const uint32_t giants = Set(Member(toyData, "giant loads"));
        int added = 0;
        for (const collection::Figure& figure : sharedcollection::Figures())
        {
            // A swapper's bottom half is counted with its top (1000-1015 and 2000-2015).
            const uint32_t type = figure.type >= 2000 && figure.type < 2016 ? figure.type - 1000u : figure.type;
            for (const Source& source : Sources)
            {
                const uint32_t hint = HintOf(Set(Member(toyData, source.set)), type);
                if (hint == 0)
                    continue;
                st::Kind kind = source.kind;
                if (kind == st::Kind::Character && HintOf(giants, type) != 0)
                    kind = st::Kind::Giant;
                int subtype = -1;
                if (kind == st::Kind::Trap)
                    subtype = TrapSculpt(toyData, type, st::TagOf(figure.variant).deco);
                else
                {
                    const st::Tag tag = st::TagOf(figure.variant);
                    const bool plainDeco =
                        (tag.repose && Holds(Set(Member(toyData, "valid wow pow deco ids")), tag.deco)) ||
                        (tag.lightcore && Holds(Set(Member(toyData, "valid light core deco ids")), tag.deco));
                    const uint32_t mapping = Member(
                        toyData, "subtype mapping - " + std::string(st::SubtypeOf(kind, figure.variant, plainDeco)));
                    subtype = W(mapping) == NumberVtable ? int(Value(mapping)) : -1;
                }
                const Param p = ParamOf(params, source.param);
                const uint32_t field = Value(Member(hint, "save offset")) + uint32_t(subtype);
                if (subtype < 0 || !p.found || field >= p.fields || tcs::Field(words, p.Layout(), field) != 0)
                    break;
                // A Skylander new to the slot (none of its kinds, nor of its Spyro's Adventure alternates') raises its
                // element's count and the slot's count, as the collect does.
                const bool counts =
                    kind != st::Kind::Item && kind != st::Kind::Trap && !AnyCollected(toyData, words, p.Layout(), hint);
                tcs::SetField(words, p.Layout(), field, 1);
                // A toy's first bit ('subtype mapping - any') says it has any of its kinds, as the collect sets it [V].
                if (kind != st::Kind::Trap)
                    tcs::SetField(words, p.Layout(), field - uint32_t(subtype), 1);
                if (counts)
                {
                    Raise(words, ParamOf(params, "collection - toy element counts"), Value(Member(hint, "element")));
                    Raise(words, ParamOf(params, "header - slot minions collected"), 0);
                }
                added++;
                break;
            }
        }
        WriteList(header, words);
        sharedcollection::Report(added);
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
    // The shared collection's turn at each level start but the title's, a new game's first included; 'toy data' is
    // found on a thread of its own after its first ask: the turn waits for it.
    char level[64];
    game::CopyCurrentLevel(level, sizeof(level));
    static char last[64] = {};
    if (strcmp(level, last) != 0)
    {
        memcpy(last, level, sizeof(last));
        g_sharePending.store(true);
    }
    if (params != 0 && level[0] != '\0' && strcmp(level, "title") != 0 && g_sharePending.load() &&
        sharedcollection::Enabled() && g_toyData.Get() != 0)
    {
        g_sharePending.store(false);
        ShareToys(params);
    }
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
    {
        recompachievements::SaveLoaded(gpu::FramesPresented());
    }
}
#endif
