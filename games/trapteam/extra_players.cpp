// Players 3 and 4 [TrapTeam] with [trapteam] four_players (games/trapteam/docs/players.md).
//
// The start-up script sets the player list's count to two, then gives each record its number and controller; its branches
// already cover controllers 3 and 4 and the sets keep room for four. Asked for four records instead, the script makes them
// and the game lets pads 3 and 4 join like Player 2. The portal takes as many characters as players playing, capped by
// the mode's 'max minion tags' (2 in the story): the step raises that 2 to 4.
#include "extra_players.h"
#include "game_hooks.h"
#include "host/settings.h"
#include "memory.h"
#include "netplay/clock.h"
#include <atomic>
#include <bit>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <ppc_config.h>
#include <ppc_context.h>
#include <string_view>
#include <thread>

bool trapteam::FourPlayers() { return ::FourPlayers() && !netplay::Enabled(); }

namespace
{
    constexpr uint32_t ListCount = 8, ListItems = 0x14, ListDefinition = 0x18; // a script list's storage
    constexpr uint32_t StructureVtable = 0x8210B5F0, StructureDefinitionVtable = 0x8210B510, NumberVtable = 0x82109360;
    constexpr uint32_t StructureMembers = 0x18, NumberValue = 0x20;
    constexpr std::string_view PlayerRecord = "Portal - Player Data";

    uint32_t W(uint32_t a) { return a >= 0x40000000u && a < 0xE0000000u ? g_memory.Read<uint32_t>(a) : 0; }

    // A script object's name (its pointer is one character into the text), empty if none.
    std::string_view NameOf(uint32_t object)
    {
        const uint32_t text = W(object + 8);
        if (text < 0x40000001u || text >= 0xE0000000u)
            return {};
        const char* s = static_cast<const char*>(g_memory.Translate(text - 1));
        return std::string_view(s, strnlen(s, 64));
    }

    uint32_t Member(uint32_t structure, std::string_view name)
    {
        const uint32_t members = W(structure + StructureMembers), items = W(members + ListItems);
        for (uint32_t i = 0, n = W(members + ListCount); i < n && i < 64; i++)
            if (const uint32_t m = W(items + 4 * i); NameOf(m) == name)
                return m;
        return 0;
    }

    // The global script's 'portal player interface': found once by a heap scan on a thread of its own, checked again
    // by the step.
    std::atomic<uint32_t> g_interface{ 0 };
    std::atomic<bool> g_searching{ false };

    bool InterfaceAt(uint32_t s) { return W(s) == StructureVtable && NameOf(s) == "portal player interface"; }

    void FindInterface()
    {
        while (true)
        {
            uint32_t found = 0;
            g_physicalHeap.ForEachAllocation([&](uint32_t b, uint32_t size) {
                const uint32_t begin = 0xA0000000u | b;
                for (uint32_t off = 0; found == 0 && off + 0x24 <= size; off += 4)
                    if (InterfaceAt(begin + off))
                        found = begin + off;
            });
            if (found != 0)
            {
                g_interface = found;
                g_searching = false;
                return;
            }
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
    }

    // A reference's target, a number's value.
    uint32_t Target(uint32_t reference) { return W(reference + 0x1C); }
    uint32_t Value(uint32_t number) { return W(number + NumberValue); }

    // The player records, in the order of the list ('players').
    uint32_t Record(uint32_t iface, uint32_t index)
    {
        const uint32_t storage = W(Member(iface, "players") + 0x18);
        return index < W(storage + ListCount) ? W(W(storage + ListItems) + 4 * index) : 0;
    }

    // A panel's root sprite: 'hud data'.'hud main container', a placement whose object is at +0x1C. The anchor is the
    // screen corner (0x66 bottom left, 0x88 bottom right); the height above it is a float.
    constexpr uint32_t SpriteVtable = 0x820F1F78, SpriteAnchor = 0xAA, SpriteHeight = 0xC0;
    constexpr uint8_t BottomRight = 0x88;
    uint32_t PanelRoot(uint32_t record)
    {
        const uint32_t sprite = W(Member(Target(Member(record, "hud data")), "hud main container") + 0x1C);
        return W(sprite) == SpriteVtable ? sprite : 0;
    }

    // Players 3 and 4's panels are made as Player 1's (bottom left): they go up by a panel and its portrait, Player 4's
    // to the bottom right. The step moves a panel again when its height is not the one it set (the game laid it out).
    struct Placed
    {
        uint32_t root = 0, height = 0;
    };
    Placed g_placed[2];

    void PlacePanel(uint32_t record, int extra)
    {
        const uint32_t root = PanelRoot(record);
        Placed& p = g_placed[extra];
        if (root == 0)
            return;
        if (extra == 1 && g_memory.Read<uint8_t>(root + SpriteAnchor) != BottomRight)
            g_memory.Write<uint8_t>(root + SpriteAnchor, BottomRight);
        const uint32_t height = W(root + SpriteHeight);
        if (p.root == root && height == p.height)
            return;
        p = { root, std::bit_cast<uint32_t>(trapteam::RaisedPanel(std::bit_cast<float>(height))) };
        g_memory.Write<uint32_t>(root + SpriteHeight, p.height);
    }

    // A player's character: 'minion data'.'minion', a placement whose object is at +0x1C; its place at +0x3C.
    constexpr uint32_t ActorPosition = 0x3C;
    uint32_t Character(uint32_t record) { return W(Member(Member(record, "minion data"), "minion") + 0x1C); }

    trapteam::Spot At(uint32_t actor)
    {
        return { std::bit_cast<float>(W(actor + ActorPosition)), std::bit_cast<float>(W(actor + ActorPosition + 4)),
            std::bit_cast<float>(W(actor + ActorPosition + 8)) };
    }

    // Players 3 and 4's characters held to Player 1's (trapteam::Leash).
    void Hold(int extra, uint32_t actor, uint32_t anchor)
    {
        static trapteam::Spot last[2];
        static uint32_t known[2]; // the character last[extra] is of
        if (actor == 0 || anchor == 0 || actor == anchor || W(actor) != W(anchor))
        {
            known[extra] = 0;
            return;
        }
        const trapteam::Spot a = At(anchor), p = At(actor);
        bool warped = false;
        const trapteam::Spot to = trapteam::Leash(a, p, known[extra] == actor ? &last[extra] : nullptr, warped);
        if (warped)
            fprintf(stderr, "[players] Player %d warped to Player 1 (%.0f units away)\n", extra + 3,
                std::hypot(p.x - a.x, p.z - a.z));
        const float from[3] = { p.x, p.y, p.z }, put[3] = { to.x, to.y, to.z };
        for (uint32_t i = 0; i < 3; i++)
            if (put[i] != from[i])
                g_memory.Write<uint32_t>(actor + ActorPosition + 4 * i, std::bit_cast<uint32_t>(put[i]));
        last[extra] = to;
        known[extra] = actor;
    }

    // Each frame: the mode's cap of 2 characters becomes 4; Players 3 and 4's panels.
    void Step()
    {
        const uint32_t iface = g_interface.load();
        if (iface == 0 || !InterfaceAt(iface))
        {
            g_interface = 0;
            if (!g_searching.exchange(true))
                std::thread(FindInterface).detach();
            return;
        }
        const uint32_t cap = Member(Member(iface, "operation params"), "max minion tags");
        if (W(cap) == NumberVtable && trapteam::CharacterCap(Value(cap)) != Value(cap))
        {
            g_memory.Write<uint32_t>(cap + NumberValue, trapteam::CharacterCap(Value(cap)));
            static std::once_flag logged;
            std::call_once(logged, [] { fprintf(stderr, "[players] the portal takes up to 4 characters\n"); });
        }
        const uint32_t first = Character(Record(iface, 0));
        for (int extra = 0; extra < 2; extra++)
            if (const uint32_t record = Record(iface, 2 + extra); record != 0)
            {
                PlacePanel(record, extra);
                Hold(extra, Character(record), first);
            }
    }

    // Script names point one character into their text.
    bool Named(uint8_t* base, uint32_t object, std::string_view name)
    {
        const uint32_t text = PPC_LOAD_U32(object + 8);
        if (text < 0x40000001u)
            return false;
        const char* s = reinterpret_cast<const char*>(base + text - 1);
        return strncmp(s, name.data(), name.size()) == 0 && s[name.size()] == 0;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_ListResize));
PPC_FUNC(GAME_HOOK(Players_ListResize))
{
    const uint32_t countAt = ctx.r3.u32, list = PPC_LOAD_U32(ctx.r4.u32), asked = PPC_LOAD_U32(countAt);
    uint32_t records = asked;
    if (asked == 2 && list != 0 && trapteam::FourPlayers())
    {
        const uint32_t definition = PPC_LOAD_U32(list + ListDefinition);
        const bool playerRecord = definition != 0 && PPC_LOAD_U32(definition) == StructureDefinitionVtable &&
                                  Named(base, definition, PlayerRecord);
        records = trapteam::PlayerRecords(asked, PPC_LOAD_U32(list + ListCount), playerRecord, true);
    }
    if (records == asked)
        return GAME_IMP(Players_ListResize)(ctx, base);
    // The count is the script's constant 2, shared with other lines: it is put back once the list has grown.
    PPC_STORE_U32(countAt, records);
    GAME_IMP(Players_ListResize)(ctx, base);
    PPC_STORE_U32(countAt, asked);
    fprintf(stderr, "[players] %u player records (Players 3 and 4 on)\n", records);
}

PPC_FUNC_IMPL(GAME_IMP(Players_PadRead));
PPC_FUNC(GAME_HOOK(Players_PadRead))
{
    if (trapteam::FourPlayers())
        Step();
    GAME_IMP(Players_PadRead)(ctx, base);
}
