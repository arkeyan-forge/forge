// The 100% save [Giants] (docs/engines/alchemy/complete_save.md, complete_save.h). Asked for in the F3 menu
// (host/complete_save.h) or by ARKEYAN_COMPLETE_SAVE=1 in a test run; in any level, each story chapter gets what its end
// and its finds give it in the save the game holds (its three stars, its story scroll and winged sapphire, the story's
// end), with every hat, Skystone, legendary treasure, charm, Upgrade-o-Tron part, story movie, Skylander and figure; the
// game writes it at
// its next save. Closed before that, the slot is completed again at its next load, before the game reads it. The slot
// loads and saves are marked for the kernel, which keeps the slot's achievements off.
#include "complete_save.h"
#include "game.h"
#include "game_hooks.h"
#include "giants.h"
#include "gpu/gpu.h"
#include "host/complete_save.h"
#include "host/env.h"
#include "host/recomp_achievements.h"
#include "host/shared_collection.h"
#include "memory.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_CompleteSave_Frame) && defined(GAME_HOOK_SaveContent_Open) && defined(GAME_HOOK_SaveContent_Close)
namespace
{
    // The script's objects (docs/engines/alchemy/complete_save.md): +8 the name; a structure's members at +0x18 (+8
    // how many, +0x14 the array); a list's storage at +0x18 (the same two words); a number's value at +0x20; a variable
    // holding an object, the object at +0x1C.
    constexpr uint32_t Name = 8, Members = 0x18, Storage = 0x18, StorageCount = 8, StorageItems = 0x14, Number = 0x20,
                       Held = 0x1C;

    bool Ok(uint32_t a) { return a >= 0x10000 && (a & 3) == 0 && uint64_t(a) + 64 <= 0xE0000000ull; }
    uint32_t W(uint32_t a) { return Ok(a) ? g_memory.Read<uint32_t>(a) : 0; }
    void Put(uint32_t a, uint32_t v)
    {
        if (Ok(a))
            g_memory.Write<uint32_t>(a, v);
    }

    std::string_view Text(uint32_t p)
    {
        if (!Ok(p))
            return {};
        const char* c = static_cast<const char*>(g_memory.Translate(p));
        const size_t n = strnlen(c, 64);
        return n < 64 ? std::string_view(c, n) : std::string_view();
    }
    bool Is(uint32_t o, uint32_t vtable, std::string_view name)
    {
        return Ok(o) && W(o) == vtable && Text(W(o + Name)) == name;
    }

    uint32_t Count(uint32_t list) { return W(W(list + Storage) + StorageCount); }
    uint32_t Item(uint32_t list, uint32_t i) { return W(W(W(list + Storage) + StorageItems) + 4 * i); }
    uint32_t Member(uint32_t s, std::string_view name)
    {
        for (uint32_t i = 0, n = W(W(s + Members) + StorageCount); i < n && i < 128; i++)
            if (const uint32_t m = W(W(W(s + Members) + StorageItems) + 4 * i); Text(W(m + Name)) == name)
                return m;
        return 0;
    }
    uint32_t Num(uint32_t s, std::string_view name) { return W(Member(s, name) + Number); }
    void SetNum(uint32_t s, std::string_view name, uint32_t v)
    {
        if (const uint32_t m = Member(s, name))
            Put(m + Number, v);
    }

    // The save's objects, found by a scan of the physical heap (where the script keeps them; a few tens of ms) and
    // checked again on every use.
    struct Save
    {
        uint32_t console = 0; // 'console save params': the save params and the two word lists
        uint32_t story = 0, adventures = 0; // 'story adventures' (the 16 chapters), 'adventure data' (the slot's order)
        uint32_t toys = 0; // 'toy data': the figures' lists
    };
    Save g_save;
    // The request of the slot read in progress (GAME_HOOK_SaveContent_Open, then _Close).
    std::atomic<uint32_t> g_slotRead{ 0 };

    bool Valid()
    {
        return Is(g_save.console, game::ScriptStructureVtable, "console save params") &&
               Is(g_save.story, game::ScriptListVtable, "story adventures") &&
               Is(g_save.adventures, game::ScriptListVtable, "adventure data") &&
               Is(g_save.toys, game::ScriptStructureVtable, "toy data");
    }
    bool Find()
    {
        if (Valid())
            return true;
        g_save = {};
        g_physicalHeap.ForEachAllocation([](uint32_t heapBase, uint32_t size) {
            const uint32_t begin = 0xA0000000u | heapBase;
            for (uint32_t o = begin; o + 0x24 <= begin + size; o += 4)
            {
                const uint32_t vtable = W(o);
                if (vtable == game::ScriptStructureVtable && Is(o, vtable, "console save params"))
                    g_save.console = o;
                else if (vtable == game::ScriptListVtable && Is(o, vtable, "story adventures"))
                    g_save.story = o;
                else if (vtable == game::ScriptListVtable && Is(o, vtable, "adventure data"))
                    g_save.adventures = o;
                else if (vtable == game::ScriptStructureVtable && Is(o, vtable, "toy data"))
                    g_save.toys = o;
            }
        });
        return Valid();
    }

    giants::SaveParam Param(std::string_view name)
    {
        const uint32_t p = Member(g_save.console, name);
        return { Num(p, "bit index"), Num(p, "num bits"), Num(p, "fields total") };
    }
    // A word list: 'save val set' (the slot) or 'header save val set' (the header), each word a number.
    uint32_t Words(std::string_view name) { return W(Member(g_save.console, name) + Held); }
    uint32_t WordAt(uint32_t words, uint32_t bit) { return Item(words, giants::SaveWord(bit)) + Number; }
    bool BitSet(uint32_t words, uint32_t bit) { return (W(WordAt(words, bit)) & giants::SaveMask(bit)) != 0; }
    void SetBit(uint32_t words, uint32_t bit)
    {
        Put(WordAt(words, bit), W(WordAt(words, bit)) | giants::SaveMask(bit));
    }
    // A field's bits (all ones: every value the action writes is), when the param fits the slot's words.
    bool SetField(uint32_t words, giants::SaveParam param, uint32_t field, uint32_t bits)
    {
        if (!giants::FieldFits(param, Count(words)) || field >= param.fields)
            return false;
        for (uint32_t k = 0; k < bits && k < param.bits; k++)
            SetBit(words, giants::FieldBit(param, field) + k);
        return true;
    }

    // Every figure of every Skylander on the Skylanders page: each character and its own toys (the 2012 Legendaries,
    // Dark Spyro), the Series 2 ones, the Lightcores and the special editions ('subtype lookup - legendary': Polar
    // Whirlwind, Legendary Ignitor, Gnarly Tree Rex...).
    uint32_t CollectFigures(uint32_t slot)
    {
        const giants::SaveParam toys = Param("collection - toys");
        uint32_t found = 0;
        const auto set = [&](uint32_t hint, const char* variant) {
            if (giants::IsFigure(Num(hint, "item code")))
                found +=
                    SetField(slot, toys, giants::FigureField(Num(hint, "save offset"), Num(g_save.toys, variant)), 1)
                        ? 1
                        : 0;
        };
        const auto each = [&](const char* list, auto&& f) {
            const uint32_t l = Member(g_save.toys, list);
            for (uint32_t i = 0; i < Count(l); i++)
                f(Item(l, i));
        };
        each("character level loads", [&](uint32_t h) { set(h, "subtype mapping - normal"); });
        each("sky1 characters with repose", [&](uint32_t h) { set(h, "subtype mapping - series 2"); });
        each("display as lightcore", [&](uint32_t h) { set(h, "subtype mapping - light core"); });
        each("subtype lookup - legendary",
            [&](uint32_t e) { set(W(Member(e, "normal") + Held), "subtype mapping - special edition"); });
        return found;
    }

    // The shared collection (host/shared_collection.h): each figure of the collection played in another game gets its
    // bit in the slot's 'collection - toys', as 'Save - Toy Collection - Collect Toy' sets it when the figure comes on
    // the portal. The game saves the slot at its next save.
    // Whether the toy data's list `name` holds the hint (itself or by reference).
    bool Lists(std::string_view name, uint32_t hint)
    {
        const uint32_t list = Member(g_save.toys, name);
        for (uint32_t i = 0; list != 0 && i < Count(list) && i < 1024; i++)
            if (const uint32_t e = Item(list, i); e == hint || W(e + Held) == hint)
                return true;
        return false;
    }

    void ShareFigures()
    {
        const uint32_t slot = Words("save val set");
        const giants::SaveParam toys = Param("collection - toys");
        const uint32_t characters = Member(g_save.toys, "character level loads"),
                       lookups = Member(g_save.toys, "subtype lookup - legendary");
        int added = 0;
        for (const collection::Figure& figure : sharedcollection::Figures())
        {
            uint32_t hint = 0;
            for (uint32_t i = 0; i < Count(characters) && hint == 0; i++)
                if (Num(Item(characters, i), "item code") == figure.type)
                    hint = Item(characters, i);
            if (hint == 0 || !giants::IsFigure(figure.type))
                continue;
            giants::FigureToy toy{ Lists("display as lightcore", hint), Lists("sky1 characters with repose", hint),
                Lists("giant loads", hint) };
            for (uint32_t i = 0; i < Count(lookups) && !toy.legendary; i++)
                toy.legendary = W(Member(Item(lookups, i), "normal") + Held) == hint &&
                                Num(Item(lookups, i), "match deco id") == (figure.variant & 0xFFu);
            const std::string mapping = "subtype mapping - " + std::string(giants::FigureSubtype(figure.variant, toy));
            const uint32_t field = giants::FigureField(Num(hint, "save offset"), Num(g_save.toys, mapping));
            if (Member(g_save.toys, mapping) == 0 || !giants::FieldFits(toys, Count(slot)) || field >= toys.fields ||
                BitSet(slot, giants::FieldBit(toys, field)))
                continue;
            SetBit(slot, giants::FieldBit(toys, field));
            added++;
        }
        sharedcollection::Report(added);
    }

    uint32_t AdventureIndex(uint32_t adventure)
    {
        uint32_t i = 0;
        while (i < Count(g_save.adventures) && Item(g_save.adventures, i) != adventure)
            i++;
        return i;
    }
    uint32_t ChapterBit(uint32_t chapter)
    {
        return giants::LevelCompletedBit(Param("level flags"), AdventureIndex(Item(g_save.story, chapter)));
    }

    bool LayoutKnown()
    {
        return Count(g_save.story) == giants::StoryChapters &&
               giants::SaveLayoutKnown(Param("level flags"), Count(g_save.adventures), Count(Words("save val set")),
                   Param("header - options flags"), Count(Words("header save val set")));
    }

    uint32_t ChaptersDone()
    {
        uint32_t done = 0;
        for (uint32_t c = 0; c < giants::StoryChapters; c++)
            done += BitSet(Words("save val set"), ChapterBit(c)) ? 1 : 0;
        return done;
    }

    // Writes the completion into the save the game holds; `loading`: the slot was just read (the game fills its
    // adventures from it), else it is in play (they are given what such a load gives them).
    void Complete(bool loading)
    {
        // Before the writes: a chapter's end can unlock an achievement.
        completesave::Completed();
        const uint32_t slot = Words("save val set");
        const giants::SaveParam flags = Param("level flags"), areas = Param("level flags - areas"),
                                objectives = Param("level flags - objectives");
        uint32_t found = 0;
        for (uint32_t c = 0; c < giants::StoryChapters; c++)
        {
            const uint32_t adventure = Item(g_save.story, c), index = AdventureIndex(adventure);
            SetField(slot, flags, index, giants::ChapterStarFlags);
            found += SetField(slot, areas, index, areas.bits) ? 1 : 0;
            found += SetField(slot, objectives, index, objectives.bits) ? 1 : 0;
            found += SetField(slot, Param("collection - story tablets"), index, 1) ? 1 : 0;
            found += SetField(slot, Param("collection - fairy tokens"), index, 1) ? 1 : 0;
            if (!loading)
            {
                SetNum(adventure, "complete", 1);
                SetNum(adventure, "unlocked", 1);
            }
        }
        // Every field of these: each one a find of the game's (a hat by its id, a Skystone, ...).
        for (const char* name : { "collection - legendary treasure", "collection - cards", "collection - charms",
                 "collection - upgrade widgets", "collection - movies", "collection - upgrade slots",
                 "collection - hats" })
        {
            const giants::SaveParam param = Param(name);
            const bool hats = std::string_view(name) == "collection - hats";
            for (uint32_t i = 0; i < param.fields; i++)
                if (!hats || giants::HatGiven(i))
                    found += SetField(slot, param, i, param.bits) ? 1 : 0;
        }
        // The soul gems ('collection - upgrade tokens'), the accolades, the Heroic Challenges bought, the Skylanders
        // ('collection - minions', which opens each one's Heroic Challenge): the game reads only the fields of its own
        // lists, the rest stay unread.
        for (const char* name : { "collection - upgrade tokens", "collection - accolades",
                 "heroic challenges purchased", "collection - minions" })
        {
            const giants::SaveParam param = Param(name);
            for (uint32_t i = 0; i < param.fields; i++)
                found += SetField(slot, param, i, param.bits) ? 1 : 0;
        }
        found += CollectFigures(slot);
        const giants::SaveParam arena = Param("arena progress");
        for (uint32_t i = 0; i < arena.fields; i++)
            found += SetField(slot, arena, i, giants::ArenaChallenges) ? 1 : 0;
        SetBit(Words("header save val set"), Param("header - options flags").bit + giants::StoryBeatenFlag);
        fprintf(stderr,
            "[complete] the save is completed%s: %u of %u story chapters done with their three stars, %u finds, the "
            "story's end set; the game writes it at its %s\n",
            loading ? " as the slot loads" : "", ChaptersDone(), giants::StoryChapters, found,
            loading ? "arrival in the hub" : "next save");
    }
}

// Each frame on the game's thread: a "Complete this save" asked for runs here, in any level, out of the menus (a
// chapter's end only adds its flags: 'Save - Get/Adjust Level Saved Flags').
PPC_FUNC_IMPL(GAME_IMP(CompleteSave_Frame));
PPC_FUNC(GAME_HOOK(CompleteSave_Frame))
{
    GAME_IMP(CompleteSave_Frame)(ctx, base);
    // ARKEYAN_COMPLETE_SAVE=1 asks at start; =check only says, once in the hub, how many story chapters the save has done.
    static bool check = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_COMPLETE_SAVE");
        const std::string_view asked = value != nullptr ? value : "";
        if (asked == "1")
            completesave::Request();
        return asked == "check";
    }();
    char level[64];
    game::CopyCurrentLevel(level, sizeof(level));
    // The shared collection's turn in the first level after the title (a slot loaded or a new game), once the save is
    // found.
    static bool share = false;
    static uint32_t shareWait = 0;
    if (!giants::InLevel(level))
        share = true;
    else if (share && sharedcollection::Enabled() && !giants::MenuOpen() && (shareWait == 0 || --shareWait == 0))
    {
        if (Find() && LayoutKnown())
        {
            share = false;
            ShareFigures();
        }
        else
            shareWait = 30;
    }
    static uint32_t wait = 0;
    if ((!completesave::Requested() && !check) || (wait > 0 && --wait > 0))
        return;
    if (giants::MenuOpen() || !(check ? giants::IsHub(level) : giants::InLevel(level)))
        return;
    if (!Find())
    {
        wait = 30; // not loaded yet: look again in a second
        return;
    }
    if (!LayoutKnown())
    {
        fprintf(stderr, "[complete] this disc's save is not laid out as known: nothing changed\n");
        completesave::TakeRequest();
        check = false;
        return;
    }
    if (check)
    {
        check = false;
        fprintf(stderr,
            "[complete] in the hub, the save has %u of %u story chapters done (ARKEYAN_COMPLETE_SAVE=check)\n",
            ChaptersDone(), giants::StoryChapters);
    }
    if (completesave::TakeRequest())
    {
        Complete(false);
        // Until the game saves it: the window may close first.
        completesave::MarkPending();
    }
}

// A slot's file opened to be read or written: marked for the kernel (host/complete_save.h). A slot written while its
// first chapter is not done is a new game's: a completed slot it replaces loses its mark.
PPC_FUNC_IMPL(GAME_IMP(SaveContent_Open));
PPC_FUNC(GAME_HOOK(SaveContent_Open))
{
    const uint32_t request = ctx.r4.u32;
    const giants::SaveOpen open =
        giants::ClassifySaveOpen(W(request + game::SaveRequestMode), Text(W(request + game::SaveRequestPath)));
    if (open == giants::SaveOpen::Other)
    {
        GAME_IMP(SaveContent_Open)(ctx, base);
        return;
    }
    completesave::Scope scope = completesave::Scope::Load;
    if (open == giants::SaveOpen::SlotWrite)
    {
        const bool newGame = Find() && LayoutKnown() && !BitSet(Words("save val set"), ChapterBit(0));
        scope = newGame ? completesave::Scope::SaveNewGame : completesave::Scope::Save;
    }
    completesave::SlotScope slot(scope);
    GAME_IMP(SaveContent_Open)(ctx, base);
    if (open == giants::SaveOpen::SlotRead && ctx.r3.u32 == 0)
    {
        g_slotRead.store(request);
        recompachievements::SaveLoaded(gpu::FramesPresented());
    }
}

// A slot read closed: its words are in the script's list, which the script reads next. A slot completed and not saved
// (its folder's pending note) is completed again here, so the game's load gives every chapter done, the last hub and
// the save it makes there.
PPC_FUNC_IMPL(GAME_IMP(SaveContent_Close));
PPC_FUNC(GAME_HOOK(SaveContent_Close))
{
    const uint32_t request = ctx.r4.u32;
    GAME_IMP(SaveContent_Close)(ctx, base);
    uint32_t read = request;
    if (request == 0 || !g_slotRead.compare_exchange_strong(read, 0))
        return;
    if (!completesave::PendingInPlay())
        return;
    if (Find() && LayoutKnown())
        Complete(true);
    else
        fprintf(stderr, "[complete] a completed slot loads, but its save is not laid out as known: nothing changed\n");
}
#endif
