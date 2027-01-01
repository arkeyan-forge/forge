// Players 3 and 4 [TrapTeam] with [trapteam] four_players (games/trapteam/docs/players.md).
//
// The start-up script sets the player list's count to two, then gives each record its number and controller; its branches
// already cover controllers 3 and 4 and the sets keep room for four. Asked for four records instead, the script makes them
// and the game lets pads 3 and 4 join like Player 2. The portal takes as many characters as players playing, capped by
// the mode's 'max minion tags' (2 in the story): the step raises that 2 to 4.
#include "extra_players.h"
#include "flight.h"
#include "d3d/place_swap.h"
#include "game_hooks.h"
#include "host/glyph_draw.h"
#include "host/settings.h"
#include "marker_digits.h"
#include "memory.h"
#include "netplay/clock.h"
#include "portal_prompt.h"
#include "script_objects.h"
#include <bit>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>
#include <ppc_config.h>
#include <ppc_context.h>
#include <string_view>
#include <utility>

bool trapteam::FourPlayers() { return ::FourPlayers() && !netplay::Enabled(); }

namespace
{
    uint32_t g_markerFor = 0; // 2 or 3: the 'player num' whose marker is being made as Player 1's or Player 2's
    // Players 3 and 4's marker numbers: after their colour, the macro spawns the marker, its glow, then its number.
    uint32_t g_markerSpawns = 0, g_markerSpawnFor = 0;
    uint32_t g_numberActor[2] = {};
    using namespace trapteam::script;
    constexpr std::string_view PlayerRecord = "Portal - Player Data";

    Global g_interface("portal player interface");
    // The streams' area for Skylanders: its 'slots available' (trapteam::CharacterSlots).
    Global g_charArea("stream load area - char");

    // The player records, in the order of the list ('players').
    uint32_t Record(uint32_t iface, uint32_t index) { return Item(Member(iface, "players"), index); }

    // A panel's root sprite: 'hud data'.'hud main container', a placement whose object is at +0x1C. Its anchor byte is
    // the screen point and the panel's own point, a nibble each, 0 to 8 across then down (0x66 bottom left, 0x88 bottom
    // right); the height from the anchor (up) is a float.
    constexpr uint32_t SpriteVtable = 0x820F1F78, SpriteAnchor = 0xAA, SpriteHeight = 0xC0;
    uint32_t PanelRoot(uint32_t record)
    {
        const uint32_t sprite = W(Member(Target(Member(record, "hud data")), "hud main container") + 0x1C);
        return W(sprite) == SpriteVtable ? sprite : 0;
    }

    // Players 3 and 4's panels, made as Player 1's and Player 2's, go to the top corners: the anchor's row turns from
    // bottom to top and the height turns down by as much. The step moves a panel again when the game laid it out again.
    struct Placed
    {
        uint32_t root = 0, height = 0, bottom = 0; // the height written, the game's
    };
    Placed g_placed[2], g_prompt;

    // A sprite anchored at the bottom moved to the top row at `anchor`'s column; its height turned once per layout.
    void PlaceTop(uint32_t root, uint8_t anchor, Placed& p)
    {
        if (const uint8_t top = trapteam::TopAnchor(anchor); g_memory.Read<uint8_t>(root + SpriteAnchor) != top)
            g_memory.Write<uint8_t>(root + SpriteAnchor, top);
        const uint32_t height = W(root + SpriteHeight);
        if (p.root == root && height == p.height)
            return;
        p = { root, std::bit_cast<uint32_t>(trapteam::TopHeight(std::bit_cast<float>(height))), height };
        g_memory.Write<uint32_t>(root + SpriteHeight, p.height);
    }

    void PlacePanel(uint32_t record, int extra)
    {
        if (const uint32_t root = PanelRoot(record); root != 0)
            PlaceTop(root, g_memory.Read<uint8_t>(root + SpriteAnchor), g_placed[extra]);
    }

    // A player's character: 'minion data'.'minion', a placement whose object is at +0x1C; its place at +0x3C.
    constexpr uint32_t ActorPosition = 0x3C;
    uint32_t Character(uint32_t record) { return W(Member(Target(Member(record, "minion data")), "minion") + 0x1C); }

    trapteam::Spot At(uint32_t actor)
    {
        return { std::bit_cast<float>(W(actor + ActorPosition)), std::bit_cast<float>(W(actor + ActorPosition + 4)),
            std::bit_cast<float>(W(actor + ActorPosition + 8)) };
    }

    // When each player's character last came into the world (a join, a figure swap, a warp's return).
    uint32_t g_entered[4];
    std::chrono::steady_clock::time_point g_enteredAt[4];
    void NoteEntries(uint32_t iface)
    {
        for (uint32_t k = 0; k < 4; k++)
            if (const uint32_t c = Character(Record(iface, k)); c != g_entered[k])
            {
                g_entered[k] = c;
                g_enteredAt[k] = std::chrono::steady_clock::now();
            }
    }

    // Players 3 and 4's characters held to Player 1's (trapteam::Leash).
    void Hold(int extra, uint32_t actor, uint32_t anchor, bool anchorSettled)
    {
        static trapteam::Spot last[2];
        static uint32_t known[2]; // the character last[extra] is of
        static trapteam::Flight flight[2];
        static std::chrono::steady_clock::time_point lastAt[2];
        const auto at = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(at - lastAt[extra]).count();
        lastAt[extra] = at;
        if (actor == 0 || anchor == 0 || actor == anchor || W(actor) != W(anchor))
        {
            known[extra] = 0;
            return;
        }
        const trapteam::Spot a = At(anchor), p = At(actor);
        bool warped = false;
        if (known[extra] != actor)
            flight[extra] = {};
        const bool flying = known[extra] == actor && dt > 0 && dt < 0.5 &&
                            trapteam::Flying(flight[extra], float((p.y - last[extra].y) / dt), dt);
        trapteam::Spot to = trapteam::Leash(a, p, known[extra] == actor && !flying ? &last[extra] : nullptr, warped);
        const bool waited = warped && !anchorSettled;
        if (waited)
        {
            to = p;
            warped = false;
        }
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
    // The marker picture with a 3 and a 4 in place of its 1 and 2 (marker_digits.h). The game keeps it upside down.
    bool RepaintMarker(std::vector<uint32_t>& rgba, uint32_t width, uint32_t height)
    {
        const auto numbers = trapteam::markers::Numbers(rgba, width, height);
        if (!numbers || !glyphs::draw::FontLoaded())
            return false;
        // The 1's quad shows a cell half as wide as it is tall: the 3 gets that much, no more.
        const trapteam::markers::Box boxes[2] = { trapteam::markers::Widened(
                                                      numbers->first, numbers->first.height / 2, width),
            trapteam::markers::Widened(numbers->second, numbers->second.height / 2, width) };
        for (uint32_t k = 0; k < 2; k++)
        {
            const trapteam::markers::Box& box = boxes[k];
            std::vector<float> coverage = glyphs::draw::TextCoverage(box.width, box.height, k == 0 ? "3" : "4",
                float(box.width) / 2.0f, float(box.height) / 2.0f, float(box.width), float(box.height));
            for (uint32_t y = 0; y < box.height / 2; y++)
                std::swap_ranges(coverage.begin() + y * box.width, coverage.begin() + (y + 1) * box.width,
                    coverage.begin() + (box.height - 1 - y) * box.width);
            trapteam::markers::Paint(rgba, width, height, box, coverage, 3);
        }
        fprintf(stderr, "[players] marker numbers 3 and 4 drawn (%ux%u at %u,%u and %ux%u at %u,%u)\n", boxes[0].width,
            boxes[0].height, boxes[0].x, boxes[0].y, boxes[1].width, boxes[1].height, boxes[1].x, boxes[1].y);
        return true;
    }

    // Where Players 3 and 4's marker numbers stand (the actor's place, +0x3C, three floats), for the renderer.
    constexpr uint32_t ActorVtable = 0x820F0430, ActorPlace = 0x3C;
    void MarkerPlaces()
    {
        static bool ruled = false;
        if (!ruled)
        {
            // The marker's parts are drawn with their place in vertex shader constant 4; the number stands 1.2 from
            // it. Close enough to keep another player's marker, a body away, out.
            d3d::placeswap::SetRule(
                { .positionConstant = 4, .radius = 1.6f, .maxSize = 128, .repaint = RepaintMarker });
            ruled = true;
        }
        float places[2][3];
        uint32_t count = 0;
        const uint32_t iface = g_interface.Get(), playing = iface != 0 ? Member(iface, "players playing") : 0;
        for (uint32_t k = 0; k < 2; k++)
        {
            bool in = false;
            for (uint32_t i = 0; i < 4 && playing != 0; i++)
                in |= Item(playing, i) != 0 && Item(playing, i) == Record(iface, 2 + k);
            if (!in || g_numberActor[k] == 0 || W(g_numberActor[k]) != ActorVtable)
            {
                g_numberActor[k] = in ? g_numberActor[k] : 0;
                continue;
            }
            for (uint32_t c = 0; c < 3; c++)
                places[count][c] = g_memory.Read<float>(g_numberActor[k] + ActorPlace + 4 * c);
            count++;
        }
        d3d::placeswap::SetPlaces(places, count);
    }

    void SwitchStep();
    void LineStep();

    // trapteam::Along: a warp of Player 1's that Players 3 and 4 follow, once Player 1 is back.
    struct
    {
        bool pending = false, own[2] = {};
        std::chrono::steady_clock::time_point at;
        trapteam::Spot from;
        uint32_t character = 0;
    } g_follow;
    std::chrono::steady_clock::time_point
        g_badGroundAt; // the last 'use' of a macro putting a player back from bad ground

    void FollowStep(uint32_t iface, bool settled, double dt)
    {
        const auto now = std::chrono::steady_clock::now();
        { // A cutscene can also put Player 1 somewhere in one frame (level 313's traptanium talk writes 'Minion - Player
            // 1''s place): the same follow, from where it stood.
            static uint32_t lastCharacter = 0;
            static trapteam::Spot lastSpot;
            const uint32_t c = Character(Record(iface, 0));
            const trapteam::Spot q = c != 0 ? At(c) : trapteam::Spot{};
            if (c != 0 && c == lastCharacter && !g_follow.pending && trapteam::Jumped(lastSpot, q, dt) &&
                now - g_badGroundAt > std::chrono::seconds(3))
            {
                g_follow = { true, { false, false }, now - std::chrono::seconds(1), lastSpot, c };
            }
            lastCharacter = c;
            lastSpot = q;
        }
        if (!g_follow.pending)
            return;
        if (now - g_follow.at > std::chrono::seconds(10))
        {
            g_follow.pending = false;
            return;
        }
        const uint32_t first = Character(Record(iface, 0));
        if (first == 0)
            return;
        const trapteam::Spot a = At(first);
        const bool entered = g_enteredAt[0] > g_follow.at && now - g_enteredAt[0] > std::chrono::milliseconds(300);
        const bool moved = first == g_follow.character &&
                           std::hypot(a.x - g_follow.from.x, a.z - g_follow.from.z) > trapteam::FollowJump;
        if ((!entered && !moved) || !settled)
            return;
        g_follow.pending = false;
        for (uint32_t extra = 0; extra < 2; extra++)
        {
            const uint32_t c = Character(Record(iface, 2 + extra));
            if (c == 0 || c == first || g_follow.own[extra] || W(c) != W(first))
                continue;
            const trapteam::Spot p = At(c);
            const trapteam::Spot to = trapteam::Along(a, g_follow.from, p);
            g_memory.Write<uint32_t>(c + ActorPosition, std::bit_cast<uint32_t>(to.x));
            g_memory.Write<uint32_t>(c + ActorPosition + 4, std::bit_cast<uint32_t>(to.y));
            g_memory.Write<uint32_t>(c + ActorPosition + 8, std::bit_cast<uint32_t>(to.z));
            static std::once_flag logged;
            std::call_once(logged, [] { fprintf(stderr, "[players] Players 3 and 4 follow Player 1's warp\n"); });
        }
    }

    // The level's purple pads ('JumpPad_Long', 'JumpPad_Long(n)'), the ones that take every player on them; the blue
    // ones ('PvP_JumpPad_NORMAL(n)') throw only whoever steps on them. Found by a heap scan, again once one goes stale.
    constexpr uint32_t PadVtable = 0x820F0430u;
    std::atomic<uint32_t> g_longPads[16], g_longPadCount{ 0 };
    std::atomic<bool> g_padSearching{ false };
    bool IsLongPad(uint32_t o) { return W(o) == PadVtable && NameOf(o).starts_with("JumpPad_Long"); }
    bool OnLongPad(trapteam::Spot at)
    {
        const uint32_t n = g_longPadCount.load();
        bool stale = n == 0, on = false;
        for (uint32_t k = 0; k < n && !stale; k++)
        {
            const uint32_t o = g_longPads[k].load();
            stale = !IsLongPad(o);
            on = on || (!stale && trapteam::OnPadWith(At(o), at));
        }
        if (stale && !g_padSearching.exchange(true))
            std::thread([] {
                uint32_t found = 0;
                g_physicalHeap.ForEachAllocation([&](uint32_t b, uint32_t size) {
                    const uint32_t begin = 0xA0000000u | b;
                    for (uint32_t off = 0; found < std::size(g_longPads) && off + 0x48 <= size; off += 4)
                        if (IsLongPad(begin + off))
                            g_longPads[found++] = begin + off;
                });
                g_longPadCount = found;
                if (found == 0) // not loaded yet, or a level without one
                    std::this_thread::sleep_for(std::chrono::seconds(5));
                g_padSearching = false;
            }).detach();
        return on && !stale;
    }

    // trapteam::OnPadWith: the characters a purple pad leaves on it ride with the first one it launches.
    std::chrono::steady_clock::time_point g_launchAt; // the last 'use' of 'Movement - Set Velocity'
    void RideStep(uint32_t iface, double dt)
    {
        static trapteam::Spot last[4];
        static uint32_t known[4];
        static trapteam::Flight flight[4];
        static int leader = -1;
        static bool confirmed = false;
        static trapteam::Spot start;
        static uint32_t riders[4];
        static trapteam::Spot offset[4];
        uint32_t c[4];
        trapteam::Spot p[4];
        bool started[4] = {}, on[4] = {};
        for (uint32_t k = 0; k < 4; k++)
        {
            c[k] = Character(Record(iface, k));
            p[k] = c[k] != 0 ? At(c[k]) : trapteam::Spot{};
            if (c[k] != known[k])
                flight[k] = {};
            const bool was = flight[k].on;
            on[k] = c[k] != 0 && c[k] == known[k] && dt > 0 &&
                    trapteam::Flying(flight[k], float((p[k].y - last[k].y) / dt), dt);
            started[k] = on[k] && !was;
        }
        const bool launched = std::chrono::steady_clock::now() - g_launchAt < std::chrono::milliseconds(500);
        const bool purple = c[0] != 0 && OnLongPad(last[0]); // also keeps the pad list current before a launch
        if (leader < 0 && launched)
            for (int k = 0; k < 4 && leader < 0; k++)
                if (started[k] && (k == 0 ? purple : OnLongPad(last[k])))
                {
                    leader = k;
                    confirmed = false;
                    start = last[k];
                    for (uint32_t j = 0; j < 4; j++)
                    {
                        riders[j] = 0;
                        if (int(j) != k && c[j] != 0 && W(c[j]) == W(c[k]) && !started[j] && c[j] == known[j] &&
                            trapteam::OnPadWith(last[k], last[j]))
                        {
                            riders[j] = c[j];
                            offset[j] = trapteam::RideOffset(last[k], last[j]);
                        }
                    }
                }
        if (leader >= 0 && (c[leader] != known[leader] || !on[leader]))
        {
            leader = -1;
        }
        if (leader >= 0 && !confirmed && p[leader].y - start.y > trapteam::RideRise)
        {
            confirmed = true;
            for (uint32_t j = 0; j < 4; j++)
            {
                if (riders[j] != 0 && on[j] && flight[j].since > 0.1) // launched by the pad itself
                    riders[j] = 0;
            }
        }
        for (uint32_t j = 0; j < 4 && leader >= 0 && confirmed; j++)
            if (riders[j] != 0 && riders[j] == c[j])
            {
                p[j] = { p[leader].x + offset[j].x, p[leader].y, p[leader].z + offset[j].z };
                g_memory.Write<uint32_t>(c[j] + ActorPosition, std::bit_cast<uint32_t>(p[j].x));
                g_memory.Write<uint32_t>(c[j] + ActorPosition + 4, std::bit_cast<uint32_t>(p[j].y));
                g_memory.Write<uint32_t>(c[j] + ActorPosition + 8, std::bit_cast<uint32_t>(p[j].z));
                static std::once_flag logged;
                std::call_once(logged, [] { fprintf(stderr, "[players] a bounce pad takes every player on it\n"); });
            }
        for (uint32_t k = 0; k < 4; k++)
        {
            last[k] = p[k];
            known[k] = c[k];
        }
    }

    // trapteam::HeldBy: a walk that takes anyone past the stop from Player 3 or 4 is undone. Not the game's moves (a
    // jump to a mark, a warp), a pad's flight, nor a character that came in less than 2 s ago.
    void Tether(uint32_t iface, double dt)
    {
        static trapteam::Spot last[4];
        static uint32_t known[4];
        static trapteam::Flight flight[4];
        const auto now = std::chrono::steady_clock::now();
        uint32_t c[4];
        trapteam::Spot p[4];
        bool in[4] = {}, exempt[4] = {};
        const uint32_t first = Character(Record(iface, 0));
        for (uint32_t k = 0; k < 4; k++)
        {
            c[k] = Character(Record(iface, k));
            p[k] = c[k] != 0 ? At(c[k]) : trapteam::Spot{};
            in[k] = c[k] != 0 && first != 0 && W(c[k]) == W(first) && now - g_enteredAt[k] > std::chrono::seconds(2);
            if (c[k] != known[k])
                flight[k] = {};
            const bool same = in[k] && c[k] == known[k] && dt > 0;
            const bool flying = same && trapteam::Flying(flight[k], float((p[k].y - last[k].y) / dt), dt);
            exempt[k] = !same || flying || trapteam::Jumped(last[k], p[k], dt);
        }
        for (int k = 0; k < 4; k++)
            if (!exempt[k] && trapteam::HeldBy(p, in, k, last[k]) >= 0)
            {
                p[k] = { last[k].x, p[k].y, last[k].z };
                g_memory.Write<uint32_t>(c[k] + ActorPosition, std::bit_cast<uint32_t>(p[k].x));
                g_memory.Write<uint32_t>(c[k] + ActorPosition + 8, std::bit_cast<uint32_t>(p[k].z));
                static std::once_flag logged;
                std::call_once(logged, [] { fprintf(stderr, "[players] the four are held together\n"); });
            }
        for (uint32_t k = 0; k < 4; k++)
        {
            last[k] = p[k];
            known[k] = c[k];
        }
    }

    void Step()
    {
        SwitchStep();
        LineStep();
        trapteam::CaptionNameStep();
        trapteam::PortalCaption();
        MarkerPlaces();
        const uint32_t iface = g_interface.Get();
        if (iface == 0)
            return;
        const uint32_t cap = Member(Member(iface, "operation params"), "max minion tags");
        if (W(cap) == NumberVtable && trapteam::CharacterCap(Value(cap)) != Value(cap))
        {
            g_memory.Write<uint32_t>(cap + NumberValue, trapteam::CharacterCap(Value(cap)));
            static std::once_flag logged;
            std::call_once(logged, [] { fprintf(stderr, "[players] the portal takes up to 4 characters\n"); });
        }
        if (const uint32_t slots = Member(g_charArea.Get(), "slots available"); W(slots) == NumberVtable)
            if (const uint32_t raised = trapteam::CharacterSlots(Value(slots), true); raised != Value(slots))
            {
                g_memory.Write<uint32_t>(slots + NumberValue, raised);
                static std::once_flag once;
                std::call_once(once, [] { fprintf(stderr, "[players] the script streams 6 Skylanders\n"); });
            }
        NoteEntries(iface);
        const uint32_t first = Character(Record(iface, 0));
        static trapteam::Settle settle;
        static std::chrono::steady_clock::time_point lastStep;
        const auto stepAt = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(stepAt - lastStep).count();
        lastStep = stepAt;
        const bool settled = first != 0 && trapteam::Settled(settle, first, At(first), dt < 0.5 ? dt : 0);
        FollowStep(iface, settled, dt < 0.5 ? dt : 0);
        Tether(iface, dt < 0.5 ? dt : 0);
        for (int extra = 0; extra < 2; extra++)
            if (const uint32_t record = Record(iface, 2 + extra); record != 0)
            {
                PlacePanel(record, extra);
                Hold(extra, Character(record), first, settled);
            }
        RideStep(iface, dt < 0.5 ? dt : 0);
    }

    // 'check value' ops on a HUD macro's player number ('player.player', 'input player.player'): the path is the macro's
    // parameter (+0x38 its macro) then the record's member 'player' (a variable: its name at +0x1C). Remembered per op.
    constexpr uint32_t PathVtable = 0x82107C80, ParameterVtable = 0x8210B0E0, ParameterMacro = 0x38;
    constexpr uint32_t VariableVtable = 0x821098A0, VariableName = 0x1C;
    bool HudCheck(uint32_t op)
    {
        static uint32_t seen[4096], hud[4096];
        const uint32_t slot = (op >> 2) & 4095;
        if (seen[slot] == op)
            return hud[slot] != 0;
        const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
        const uint32_t parameter = W(items), member = W(items + 4);
        const bool is = W(path) == PathVtable && W(path + ListCount) == 2 && W(parameter) == ParameterVtable &&
                        W(member) == VariableVtable && NameAt(member, VariableName) == "player" &&
                        trapteam::HudMacro(NameOf(W(parameter + ParameterMacro)));
        seen[slot] = op;
        hud[slot] = is;
        return is;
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

namespace
{
    void ShareReportButtons(uint32_t user, uint32_t state, bool read);
}

PPC_FUNC_IMPL(GAME_IMP(Players_PadRead));
PPC_FUNC(GAME_HOOK(Players_PadRead))
{
    if (trapteam::FourPlayers())
        Step();
    const uint32_t user = ctx.r3.u32, state = ctx.r4.u32;
    GAME_IMP(Players_PadRead)(ctx, base);
    if (trapteam::FourPlayers())
        ShareReportButtons(user, state, ctx.r3.u32 == 0);
}

namespace
{
    // The join prompt's check: 'Portal UI - Join Prompt - Check Visibility' runs 'Portal - Player Interface - Check if
    // Join Allowed', then checks the players playing. A macro's body runs after its 'use macro' returns, so the
    // macros used in a row tell where the script is: 2 once both were used, 0 at any other macro.
    int g_joinCheck = 0;

    void JoinStep(uint32_t op)
    {
        static uint32_t seen[1024], kind[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
            const bool one = W(path + ListCount) == 1 && W(macro) == MacroVtable;
            seen[slot] = op;
            kind[slot] = !one                                                                   ? 0
                         : NameOf(macro) == "Portal UI - Join Prompt - Check Visibility"        ? 1
                         : NameOf(macro) == "Portal - Player Interface - Check if Join Allowed" ? 2
                                                                                                : 0;
        }
        g_joinCheck = kind[slot] == 1 ? 1 : kind[slot] == 2 && g_joinCheck == 1 ? 2 : 0;
    }

    // The script's program counter, which a check that fails moves past its branch, and the value the last check
    // read ('check value' sub_82285C88).
    constexpr uint32_t ScriptPc = 0x8284E2F4, ScriptCheckedNumber = 0x8284DFC0;
    constexpr uint32_t CheckValueVtable = 0x8210B9D8;

    // 'Minion - Create Player Marker' picks its marker by 'player num': 1 for its check against 0 (Player 1's), 2 for
    // the next against 1 (Player 2's), else 0.
    int MarkerCheck(uint32_t op)
    {
        static uint32_t first = 0, second = 0;
        if (op == first || op == second)
            return op == first ? 1 : 2;
        const uint32_t path = W(op + 0x1C);
        if (W(path) != PathVtable || W(path + ListCount) != 1)
            return 0;
        const uint32_t item = W(W(path + ListItems));
        if (first == 0 && W(item) == ParameterVtable && NameAt(item, VariableName) == "player num" &&
            NameOf(W(item + ParameterMacro)) == "Minion - Create Player Marker")
            return first = op, 1;
        if (first != 0 && item == first && W(item) == CheckValueVtable)
            return second = op, 2;
        return 0;
    }

    // The marker's colour set in 'Minion - Create Player Marker' ('C_Scratch 1').
    bool MarkerColourSet(uint32_t op)
    {
        const uint32_t path = W(op + 0x1C);
        return W(path) == PathVtable && W(path + ListCount) == 1 && NameOf(W(W(path + ListItems))) == "C_Scratch 1";
    }

    // 'Portal - Warp Management' brings a warped player back when the delay is over ('combat control data'.'game timer'
    // checked) and 'Minions'.count is at most 1 (the next check). Where that count is kept for that check, else 0.
    constexpr uint32_t SetVtable = 0x82109B48, SetCountVtable = 0x82108410;
    uint32_t WarpMinionsCheck(uint32_t op)
    {
        static uint32_t timerCheck = 0; // the last check run, if it was of the game timer
        static uint32_t seen[1024];
        static uint8_t kind[1024]; // 1 the game timer, 2 'Minions'.count
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
            const uint32_t first = W(items), second = W(items + 4);
            const bool two = W(path) == PathVtable && W(path + ListCount) == 2;
            seen[slot] = op;
            kind[slot] = two && W(first) == ReferenceVtable && NameOf(first) == "combat control data" &&
                                 W(second) == VariableVtable && NameAt(second, VariableName) == "game timer"
                             ? 1
                         : two && W(first) == SetVtable && NameOf(first) == "Minions" && W(second) == SetCountVtable
                             ? 2
                             : 0;
        }
        const bool after = kind[slot] == 2 && timerCheck != 0 && op > timerCheck && op - timerCheck < 0x100;
        timerCheck = kind[slot] == 1 ? op : 0;
        const uint32_t storage = after ? W(W(W(W(op + 0x1C) + ListItems)) + SetStorage) : 0;
        return storage != 0 ? storage + ListCount : 0;
    }

    // A check of 'portal player interface'.'players playing'.count: where that count is kept, else 0.
    uint32_t PlayingCountCheck(uint32_t op)
    {
        const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
        if (W(path) != PathVtable || W(path + ListCount) != 3 ||
            NameAt(W(items + 4), VariableName) != "players playing")
            return 0;
        const uint32_t storage = W(Member(g_interface.Get(), "players playing") + SetStorage);
        return storage != 0 ? storage + ListCount : 0;
    }
}

namespace
{
    constexpr uint32_t PlacementVtable = 0x82109610, PlacementObject = 0x1C;

    // A Trap Master's power switch at a villain fight turns on or off the power of the characters behind these two
    // placements only; the power code that ran it then checks its own 'master switch' (trapteam::NextSwitchForExtras).
    trapteam::script::Global g_minionPlacement[2] = { trapteam::script::Global("Minion - Player 1", PlacementVtable),
        trapteam::script::Global("Minion - Player 2", PlacementVtable) };
    struct
    {
        uint32_t op = 0; // the switch running, until its caller's check
        uint32_t placement[2] = {}, was[2] = {}; // the placements given Players 3 and 4's characters, and theirs before
    } g_switch;
    uint32_t g_extraSwitches[16]; // the switch uses whose next run is for Players 3 and 4

    // A 'use macro' putting a player back on firm ground: its warp is not one Players 3 and 4 follow.
    bool BadGroundWarp(uint32_t op)
    {
        static uint32_t seen[256], is[256];
        const uint32_t slot = (op >> 2) & 255;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
            seen[slot] = op;
            const std::string_view name = W(path + ListCount) == 1 ? NameOf(macro) : std::string_view();
            is[slot] =
                name.find("Bad Ground") != std::string_view::npos || name.find("Bad Surface") != std::string_view::npos;
        }
        return is[slot] != 0;
    }

    // A 'use macro' of 'Movement - Set Velocity' (a bounce pad's launch).
    bool SetsVelocity(uint32_t op)
    {
        static uint32_t seen[256], is[256];
        const uint32_t slot = (op >> 2) & 255;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
            seen[slot] = op;
            is[slot] = W(path + ListCount) == 1 && NameOf(macro) == "Movement - Set Velocity";
        }
        return is[slot] != 0;
    }

    // A hat's or a soul gem's report opens with 'UI - Theatrical Report - <what> - Create'; once its confirmation page
    // is answered the camera fades out.
    std::chrono::steady_clock::time_point g_reportUntil;
    void ReportStep(uint32_t op)
    {
        static uint32_t seen[256], is[256];
        const uint32_t slot = (op >> 2) & 255;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
            seen[slot] = op;
            const std::string_view name = W(path + ListCount) == 1 ? NameOf(macro) : std::string_view();
            constexpr std::string_view report = "UI - Theatrical Report - ", create = " - Create";
            is[slot] = name.size() > report.size() && name.substr(0, report.size()) == report &&
                               name.substr(name.size() - create.size()) == create
                           ? 1
                       : name == "Camera - Layer - Fade Out" ? 2
                                                             : 0;
        }
        const auto now = std::chrono::steady_clock::now();
        if (is[slot] == 1)
            g_reportUntil = now + std::chrono::seconds(60);
        else if (is[slot] == 2 && now < g_reportUntil)
        {
            g_reportUntil = now;
        }
    }

    // A report's buttons (trapteam::ReportButtons): sub_82591450's state is XINPUT_STATE (packet, then the buttons).
    void ShareReportButtons(uint32_t user, uint32_t state, bool read)
    {
        static uint16_t buttons[4];
        static uint32_t packets[4];
        if (user >= 4 || state == 0)
            return;
        buttons[user] = read ? g_memory.Read<uint16_t>(state + 4) : 0;
        packets[user] = read ? g_memory.Read<uint32_t>(state) : 0;
        if (user != 0 || !read || std::chrono::steady_clock::now() >= g_reportUntil)
            return;
        const uint16_t shared = trapteam::ReportButtons(buttons[0], buttons[1] | buttons[2] | buttons[3]);
        if (shared == buttons[0])
            return;
        g_memory.Write<uint16_t>(state + 4, shared);
        g_memory.Write<uint32_t>(state, packets[0] + packets[1] + packets[2] + packets[3]);
        static std::once_flag logged;
        std::call_once(logged, [] { fprintf(stderr, "[players] any player answers a hat's or soul gem's report\n"); });
    }

    bool PowerSwitch(uint32_t op)
    {
        static uint32_t seen[256], is[256];
        const uint32_t slot = (op >> 2) & 255;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
            seen[slot] = op;
            is[slot] = W(path + ListCount) == 1 && W(macro) == MacroVtable &&
                       NameOf(macro) == "Minion - Guardian Crystal Power - Switch";
        }
        return is[slot] != 0;
    }

    // 'check value [guardian crystal powerup data ref.master switch]'.
    bool MasterSwitchCheck(uint32_t op)
    {
        static uint32_t seen[256], is[256];
        const uint32_t slot = (op >> 2) & 255;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
            const uint32_t data = W(items), member = W(items + 4);
            seen[slot] = op;
            is[slot] = W(path) == PathVtable && W(path + ListCount) == 2 && W(data) == VariableVtable &&
                       NameAt(data, VariableName) == "guardian crystal powerup data ref" &&
                       W(member) == VariableVtable && NameAt(member, VariableName) == "master switch";
        }
        return is[slot] != 0;
    }

    bool ForExtras(uint32_t op) { return std::ranges::find(g_extraSwitches, op) != std::end(g_extraSwitches); }
    void SetForExtras(uint32_t op, bool extras)
    {
        uint32_t* at = std::ranges::find(g_extraSwitches, extras ? 0u : op);
        if (at != std::end(g_extraSwitches))
            *at = extras ? op : 0;
    }

    // Player `index`'s character while that player plays, else 0.
    uint32_t PlayingCharacter(uint32_t iface, uint32_t index)
    {
        const uint32_t record = Record(iface, index);
        for (uint32_t i = 0; record != 0 && i < 4; i++)
            if (Item(Member(iface, "players playing"), i) == record)
                return Character(record);
        return 0;
    }

    void SwitchRestore()
    {
        for (uint32_t k = 0; k < 2; k++)
            if (const uint32_t placement = std::exchange(g_switch.placement[k], 0); placement != 0)
                g_memory.Write<uint32_t>(placement + PlacementObject, g_switch.was[k]);
    }

    // Each frame: the placements back if a switch's check never came, and their search started before a fight.
    void SwitchStep()
    {
        SwitchRestore();
        for (trapteam::script::Global& placement : g_minionPlacement)
            placement.Get();
    }

    void SwitchStart(uint32_t op)
    {
        SwitchRestore();
        g_switch.op = op;
        const uint32_t iface = g_interface.Get();
        const trapteam::SwitchCharacters to =
            trapteam::ExtraSwitchCharacters(PlayingCharacter(iface, 2), PlayingCharacter(iface, 3));
        const uint32_t placement[2] = { g_minionPlacement[0].Get(), g_minionPlacement[1].Get() };
        if (!ForExtras(op) || to.first == 0 || placement[0] == 0 || placement[1] == 0)
            return;
        for (uint32_t k = 0; k < 2; k++)
        {
            g_switch.placement[k] = placement[k];
            g_switch.was[k] = W(placement[k] + PlacementObject);
            g_memory.Write<uint32_t>(placement[k] + PlacementObject, k == 0 ? to.first : to.second);
        }
        static std::once_flag logged;
        std::call_once(logged, [] { fprintf(stderr, "[players] a Trap Master's power reaches Players 3 and 4\n"); });
    }

    void SwitchChecked(bool passed)
    {
        const uint32_t op = std::exchange(g_switch.op, 0);
        SetForExtras(op, trapteam::NextSwitchForExtras(ForExtras(op), passed));
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_CheckValue));
PPC_FUNC(GAME_HOOK(Players_CheckValue))
{
    struct SwitchCheck // after the switch's body: its placements back, then the check's result
    {
        bool is;
        uint32_t pc;
        ~SwitchCheck()
        {
            if (is)
                SwitchChecked(W(ScriptPc) == pc);
        }
    } switchCheck{ g_switch.op != 0 && MasterSwitchCheck(ctx.r3.u32), W(ScriptPc) };
    if (switchCheck.is)
        SwitchRestore();
    if (g_joinCheck == 2 && trapteam::FourPlayers())
        if (const uint32_t count = PlayingCountCheck(ctx.r3.u32); count != 0)
        {
            g_joinCheck = 0;
            // The prompt shows while one player plays: with four players, while one to three play.
            const uint32_t playing = W(count);
            g_memory.Write<uint32_t>(count, trapteam::JoinPromptPlayers(playing));
            GAME_IMP(Players_CheckValue)(ctx, base);
            g_memory.Write<uint32_t>(count, playing);
            return;
        }
    if (const uint32_t count = trapteam::FourPlayers() ? WarpMinionsCheck(ctx.r3.u32) : 0; count != 0)
    {
        const uint32_t minions = W(count);
        g_memory.Write<uint32_t>(count, trapteam::WarpEntryMinions(minions));
        GAME_IMP(Players_CheckValue)(ctx, base);
        g_memory.Write<uint32_t>(count, minions);
        if (minions > 1)
        {
            static std::once_flag logged;
            std::call_once(logged, [] { fprintf(stderr, "[players] a warped player comes back with four players\n"); });
        }
        return;
    }
    if (const int check = trapteam::FourPlayers() ? MarkerCheck(ctx.r3.u32) : 0; check != 0)
    {
        // Players 3 and 4 ('player num' 2 and 3) match neither check: the check that would have been theirs is made to
        // pass, so Player 3's marker is made as Player 1's and Player 4's as Player 2's, in a colour of their own.
        const uint32_t pc = W(ScriptPc);
        GAME_IMP(Players_CheckValue)(ctx, base);
        const uint32_t player = W(ScriptCheckedNumber);
        if (check == 1)
            g_markerFor = player == 2 || player == 3 ? player : 0;
        if (W(ScriptPc) != pc && g_markerFor == uint32_t(check + 1))
            g_memory.Write<uint32_t>(ScriptPc, pc);
        return;
    }
    uint32_t numbers[2] = {}, saved[2] = {};
    const uint32_t iface = trapteam::FourPlayers() && HudCheck(ctx.r3.u32) ? g_interface.Get() : 0;
    for (uint32_t extra = 0; iface != 0 && extra < 2; extra++)
        if (const uint32_t n = Member(Record(iface, 2 + extra), "player"); W(n) == NumberVtable)
        {
            numbers[extra] = n;
            saved[extra] = Value(n);
            g_memory.Write<uint32_t>(n + NumberValue, trapteam::HudPlayer(saved[extra]));
        }
    GAME_IMP(Players_CheckValue)(ctx, base);
    for (uint32_t extra = 0; extra < 2; extra++)
        if (numbers[extra] != 0)
            g_memory.Write<uint32_t>(numbers[extra] + NumberValue, saved[extra]);
}

namespace
{
    // The script's controllers (vtable 0x821094C0, 0x1C bytes each, in a row: 'controller 1' to 'controller 4'); the
    // name at +8 points to its text.
    constexpr uint32_t ControllerVtable = 0x821094C0, ControllerSize = 0x1C, MembershipPath = 0x24;
    std::string_view ControllerName(uint32_t controller)
    {
        // Unlike a script object's name, a controller's points to the start of its text.
        const uint32_t text = W(controller) == ControllerVtable ? W(controller + 8) : 0;
        if (text < 0x40000000u || text >= 0xE0000000u)
            return {};
        const char* s = static_cast<const char*>(g_memory.Translate(text));
        return std::string_view(s, strnlen(s, 16));
    }

    // Sets of controllers the game fills with 'controller 1' and 'controller 2' only (an 'add to set' op each):
    // 'Menu - Draw Menu Page' for a page shown for no controller in particular ('active controllers'), and a chest
    // that opens ('Controllers', the pads whose presses open it). Returns where the 'controller 2' item is kept, 0
    // for any other op. Remembered per op.
    enum class ControllerSet
    {
        None,
        Menu,
        Chest
    };
    ControllerSet SetOf(uint32_t to)
    {
        const uint32_t vt = W(to);
        if (vt != ParameterVtable && vt != VariableVtable)
            return ControllerSet::None;
        const std::string_view name = NameAt(to, VariableName);
        return name == "active controllers" ? ControllerSet::Menu
               : name == "Controllers"      ? ControllerSet::Chest
                                            : ControllerSet::None;
    }
    uint32_t SecondController(uint32_t op, ControllerSet& kind)
    {
        static uint32_t seen[1024], slot2[1024];
        static ControllerSet kinds[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] != op)
        {
            const uint32_t set = W(op + 0x1C), item = W(op + MembershipPath);
            const uint32_t to = W(set + ListItems), at = W(item + ListItems);
            const ControllerSet k =
                W(set + ListCount) == 1 && W(item + ListCount) == 1 && ControllerName(W(at)) == "controller 2"
                    ? SetOf(W(to))
                    : ControllerSet::None;
            seen[slot] = op;
            slot2[slot] = k != ControllerSet::None ? at : 0;
            kinds[slot] = k;
        }
        kind = kinds[slot];
        return slot2[slot];
    }
}

namespace
{
    Global g_entryControl("portal entry control");

    // A warp just asked for ('Portal - Warp Player to Location' adds its 'Player Warp Control' to 'portal entry
    // control'.'player warp controls', then runs 'Portal - Warp Management'): true to drop it (trapteam::WarpHeld).
    bool DropWarp(uint32_t control)
    {
        const uint32_t iface = g_interface.Get(), data = Member(control, "player data");
        for (uint32_t k = 0; iface != 0 && data != 0 && k < 4; k++)
        {
            const uint32_t record = Record(iface, k);
            if (record == 0 || (Target(data) != record && data != record))
                continue;
            const auto now = std::chrono::steady_clock::now();
            const double since = std::chrono::duration<double>(now - g_enteredAt[k]).count();
            const bool drop = Character(record) == g_entered[k] && trapteam::WarpHeld(since);
            const bool badGround = now - g_badGroundAt < std::chrono::milliseconds(200);
            if (k >= 2)
                g_follow.own[k - 2] = true;
            else if (k == 0 && !drop && !badGround)
            {
                const uint32_t c = Character(record);
                g_follow = { true, { false, false }, now, c != 0 ? At(c) : trapteam::Spot{}, c };
            }
            if (drop)
            {
                static std::once_flag logged;
                std::call_once(
                    logged, [] { fprintf(stderr, "[players] a player just back from a warp is not warped again\n"); });
            }
            return drop;
        }
        return false;
    }

    // Before 'Portal - Warp Management' runs from a 'use macro': the warps added since the last time, dropped from
    // 'player warp controls' when DropWarp says so.
    void PruneWarps(uint32_t op)
    {
        static uint32_t seen[1024];
        static bool manage[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C);
            seen[slot] = op;
            manage[slot] = W(path + ListCount) == 1 && NameOf(W(W(path + ListItems))) == "Portal - Warp Management";
        }
        if (!manage[slot])
            return;
        // shortcut: a control at an address seen before is not checked again; fine while warps are few at a time.
        static uint32_t known[16];
        static uint32_t knownAt = 0;
        const uint32_t storage = W(Member(g_entryControl.Get(), "player warp controls") + SetStorage);
        const uint32_t items = W(storage + ListItems), n = W(storage + ListCount);
        uint32_t kept = 0;
        for (uint32_t i = 0; i < n && i < 64; i++)
        {
            const uint32_t control = W(items + 4 * i);
            const bool fresh = std::find(std::begin(known), std::end(known), control) == std::end(known);
            if (fresh)
                known[knownAt++ % 16] = control;
            if (fresh && DropWarp(control))
                continue;
            g_memory.Write<uint32_t>(items + 4 * kept++, control);
        }
        if (kept != n && n <= 64)
            g_memory.Write<uint32_t>(storage + ListCount, kept);
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_ChangeMembership));
PPC_FUNC(GAME_HOOK(Players_ChangeMembership))
{
    const uint32_t op = ctx.r3.u32;
    GAME_IMP(Players_ChangeMembership)(ctx, base);
    ControllerSet kind = ControllerSet::None;
    const uint32_t at = trapteam::FourPlayers() ? SecondController(op, kind) : 0;
    if (at == 0)
        return;
    const uint32_t second = W(at);
    for (uint32_t k = 1; k <= 2; k++)
    {
        const uint32_t next = second + k * ControllerSize;
        if (ControllerName(next) != (k == 1 ? "controller 3" : "controller 4"))
            break;
        g_memory.Write<uint32_t>(at, next);
        ctx.r3.u32 = op;
        GAME_IMP(Players_ChangeMembership)(ctx, base);
    }
    g_memory.Write<uint32_t>(at, second);
    static std::once_flag menus, chests;
    std::call_once(kind == ControllerSet::Menu ? menus : chests, [kind] {
        fprintf(stderr, kind == ControllerSet::Menu ? "[players] menus for any player take controllers 3 and 4\n"
                                                    : "[players] chests open with Players 3 and 4's presses too\n");
    });
}

PPC_FUNC_IMPL(GAME_IMP(Players_StreamTypes));
PPC_FUNC(GAME_HOOK(Players_StreamTypes))
{
    const uint32_t listAt = ctx.r3.u32;
    GAME_IMP(Players_StreamTypes)(ctx, base);
    if (!trapteam::FourPlayers())
        return;
    constexpr uint32_t TypeName = 8, TypeSlots = 0x24;
    const uint32_t list = W(listAt), items = W(list + ListItems);
    for (uint32_t i = 0, n = W(list + ListCount); i < n && i < 16; i++)
    {
        const uint32_t type = W(items + 4 * i), text = W(type + TypeName);
        if (text == 0 || strcmp(static_cast<const char*>(g_memory.Translate(text)), "character") != 0)
            continue;
        const uint32_t slots = W(type + TypeSlots), raised = trapteam::CharacterSlots(slots, true);
        g_memory.Write<uint32_t>(type + TypeSlots, raised);
        fprintf(stderr, "[players] the character stream keeps %u Skylanders (was %u)\n", raised, slots);
    }
}

namespace
{
    // The co-op line ('Camera - Tether - Update', from the camera's update each frame) joins the characters behind the
    // placements 'Minion - Player 1' and '2' when they drift apart, and keeps its line, glows, warning and timers in
    // the camera control. With Player 3 or 4 in, it runs first once for each other pair (trapteam::LinePairs): the pair
    // in the two placements, its own line and timers in the camera control; then the game's own run. A macro returns
    // past its 'use macro' block (sub_82267B10: the entry's pc, plus that op's block, plus one): a pair's entry is
    // moved back to an op whose block ends right before the 'use macro', so the script comes back to it.
    constexpr uint32_t CurrentScript = 0x8284DFF8, ReturnCount = 0x8288CAE4, ReturnEntries = 0x8288CAEC;
    constexpr uint32_t OpBlock = 26; // u16: the ops in the op's block
    constexpr std::string_view LineMembers[] = { "tether", "CoOp connector minion 1", "CoOp connector minion 2",
        "CoOp connector minion 1 glow", "CoOp connector minion 2 glow", "warning mark", "container",
        "tether warning state", "tether warn delay time", "warp check timer", "warp warn timer" };
    constexpr size_t ObjectWords = 7; // the members holding an object the line spawned
    constexpr std::string_view LineStates[] = { "player tether state", "player airborn state" };
    constexpr size_t CameraWords = std::size(LineMembers), LineWords = CameraWords + 2 * std::size(LineStates);
    trapteam::script::Global g_camera("camera control");

    struct
    {
        uint32_t op = 0; // the line's 'use macro' while a pair's run is out, else 0
        int run = -1, count = 0;
        trapteam::Pair pairs[5];
        bool retire[5] = {}; // a pair one of whose players left: run at no distance until its objects are gone
        uint32_t camera = 0, words[LineWords] = {}; // where each value is: the camera's, then the pair's two states
        uint32_t placement[2] = {}, was[2] = {}, game[LineWords] = {};
        uint32_t own[4][4][LineWords] = {}; // each pair's, by its two players
        uint32_t ownVtable[4][4][ObjectWords] = {}, retireRuns[4][4] = {};
    } g_line;

    bool LineObjects(int a, int b)
    {
        for (size_t k = 0; k < ObjectWords; k++)
            if (g_line.own[a][b][k] != 0)
                return true;
        return false;
    }

    // This frame's pairs: those in play, then those to clear.
    void LinePairsNow(uint32_t iface)
    {
        bool in[4] = {};
        for (uint32_t k = 0; k < 4; k++)
            in[k] = PlayingCharacter(iface, k) != 0;
        g_line.count = iface != 0 && in[0] ? trapteam::LinePairs(in, g_line.pairs) : 0;
        std::fill(std::begin(g_line.retire), std::end(g_line.retire), false);
        for (int q = 2; iface != 0 && in[0] && q < 4; q++)
            for (int p = 0; p < q; p++)
                if (!(in[p] && in[q]) && LineObjects(p, q))
                {
                    g_line.retire[g_line.count] = true;
                    g_line.pairs[g_line.count++] = { p, q };
                }
    }

    // 1 for the line's 'use macro', 2 for one its other pairs' runs skip, else 0.
    int LineOp(uint32_t op)
    {
        static uint32_t seen[256], is[256];
        const uint32_t slot = (op >> 2) & 255;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), macro = W(W(path + ListItems));
            const std::string_view name =
                W(path + ListCount) == 1 && W(macro) == MacroVtable ? NameOf(macro) : std::string_view();
            seen[slot] = op;
            is[slot] = name == "Camera - Tether - Update" ? 1 : trapteam::LineSkips(name) ? 2 : 0;
        }
        return int(is[slot]);
    }

    uint32_t OpAt(uint32_t index) { return W(W(W(W(CurrentScript) + 0x14) + 0x14) + 4 * index); }
    uint32_t Block(uint32_t op) { return g_memory.Read<uint16_t>(op + OpBlock); }

    bool LineWordsFound()
    {
        const uint32_t camera = g_camera.Get();
        if (camera == 0 || camera == g_line.camera)
            return camera != 0;
        for (size_t k = 0; k < CameraWords; k++)
        {
            const uint32_t member = Member(camera, LineMembers[k]);
            if (member == 0)
                return false;
            g_line.words[k] = member + (W(member) == NumberVtable ? NumberValue : ReferenceTarget);
        }
        g_line.camera = camera;
        return true;
    }

    // Pair `run` in the placements and the camera control, the game's kept.
    void LineEnter(int run)
    {
        const trapteam::Pair pair = g_line.pairs[run];
        const uint32_t iface = g_interface.Get(), first = PlayingCharacter(iface, 0);
        const uint32_t to[2] = { g_line.retire[run] ? first : PlayingCharacter(iface, uint32_t(pair.first)),
            g_line.retire[run] ? first : PlayingCharacter(iface, uint32_t(pair.second)) };
        for (uint32_t k = 0; k < 2; k++)
        {
            g_line.placement[k] = g_minionPlacement[k].Get();
            g_line.was[k] = W(g_line.placement[k] + PlacementObject);
            g_memory.Write<uint32_t>(g_line.placement[k] + PlacementObject, to[k]);
        }
        // Each player's tether and airborne states ('player cam control data ref'), the pair's own too.
        for (size_t k = 0; k < 2 * std::size(LineStates); k++)
        {
            uint32_t data =
                Member(Record(iface, uint32_t(k < 2 ? pair.first : pair.second)), "player cam control data ref");
            data = W(data) == ReferenceVtable ? Target(data) : data;
            const uint32_t state = Member(data, LineStates[k % 2]);
            g_line.words[CameraWords + k] = W(state) == NumberVtable ? state + NumberValue : 0;
        }
        uint32_t (&own)[LineWords] = g_line.own[pair.first][pair.second];
        // An object gone with its level (another one in its place): forgotten.
        for (size_t k = 0; k < ObjectWords; k++)
            if (own[k] != 0 && W(own[k]) != g_line.ownVtable[pair.first][pair.second][k])
                own[k] = 0;
        for (size_t k = 0; k < LineWords; k++)
            if (g_line.words[k] != 0)
            {
                g_line.game[k] = W(g_line.words[k]);
                g_memory.Write<uint32_t>(g_line.words[k], own[k]);
            }
        g_line.run = run;
    }

    void LineLeave()
    {
        if (g_line.run < 0)
            return;
        const trapteam::Pair pair = g_line.pairs[g_line.run];
        uint32_t (&own)[LineWords] = g_line.own[pair.first][pair.second];
        for (size_t k = 0; k < LineWords; k++)
            if (g_line.words[k] != 0)
            {
                own[k] = W(g_line.words[k]);
                g_memory.Write<uint32_t>(g_line.words[k], g_line.game[k]);
            }
        for (size_t k = 0; k < ObjectWords; k++)
            g_line.ownVtable[pair.first][pair.second][k] = W(own[k]);
        // A pair cleared in a few runs at no distance; past that its objects are left to the level.
        uint32_t& runs = g_line.retireRuns[pair.first][pair.second];
        runs = g_line.retire[g_line.run] ? runs + 1 : 0;
        if (runs > 90)
            std::fill(std::begin(own), std::begin(own) + ObjectWords, 0u);
        for (uint32_t k = 0; k < 2; k++)
            g_memory.Write<uint32_t>(g_line.placement[k] + PlacementObject, g_line.was[k]);
        g_line.run = -1;
        g_line.op = 0;
    }

    // Before a pair's run (the script's pc one past the 'use macro'): an earlier op whose block ends right before it,
    // the pc to return from; 0 if none.
    uint32_t LineReturnFrom(uint32_t op)
    {
        const uint32_t pc = W(ScriptPc), use = pc - 1;
        if (pc < 2 || OpAt(use) != op)
            return 0;
        for (uint32_t back = 1; back <= 64 && back <= use; back++)
            if (const uint32_t at = OpAt(use - back); at != 0 && Block(at) + 1 == back)
                return use - back;
        return 0;
    }

    // After the pair's 'use macro' ran: its return entry (script, pc, op) on top, moved back to `from`.
    bool LineReturnHere(uint32_t op, uint32_t from)
    {
        const uint32_t count = W(ReturnCount), entry = count != 0 ? W(ReturnEntries) + 12 * (count - 1) : 0;
        if (entry == 0 || W(entry) != W(CurrentScript) || W(entry + 8) != op)
            return false;
        g_memory.Write<uint32_t>(entry + 4, from);
        return true;
    }

    // Each frame: the game's line back if a pair's run never came back to its 'use macro'.
    void LineStep()
    {
        if (g_line.op == 0)
            return;
        LineLeave();
        static std::once_flag logged;
        std::call_once(logged, [] { fprintf(stderr, "[players] a co-op line run did not come back\n"); });
    }
}

namespace
{
    // A 'remove' of one of the camera control's line objects ([camera control.<member>]) outside the line's macro: the
    // member's index, else -1. Remembered per op.
    int LineRemoveOf(uint32_t op)
    {
        static uint32_t seen[256];
        static int is[256];
        const uint32_t slot = (op >> 2) & 255;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
            const uint32_t parameter = W(items), member = W(items + 4);
            seen[slot] = op;
            is[slot] = -1;
            if (W(path) == PathVtable && W(path + ListCount) == 2 && W(parameter) == ParameterVtable &&
                NameOf(W(parameter + ParameterMacro)) != "Camera - Tether - Update" && W(member) == VariableVtable)
                for (size_t k = 0; k < ObjectWords; k++)
                    if (NameAt(member, VariableName) == LineMembers[k])
                        is[slot] = int(k);
        }
        return is[slot];
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_Remove));
PPC_FUNC(GAME_HOOK(Players_Remove))
{
    const PPCContext before = ctx;
    GAME_IMP(Players_Remove)(ctx, base);
    const int k = trapteam::FourPlayers() && g_line.op == 0 && g_line.camera != 0 ? LineRemoveOf(before.r3.u32) : -1;
    if (k < 0)
        return;
    const PPCContext after = ctx;
    const uint32_t word = g_line.words[k], game = W(word);
    for (auto& first : g_line.own)
        for (auto& own : first)
            if (own[k] != 0)
            {
                g_memory.Write<uint32_t>(word, own[k]);
                ctx = before;
                GAME_IMP(Players_Remove)(ctx, base);
                own[k] = 0;
            }
    g_memory.Write<uint32_t>(word, game);
    ctx = after;
}

PPC_FUNC_IMPL(GAME_IMP(Players_UseMacro));
PPC_FUNC(GAME_HOOK(Players_UseMacro))
{
    trapteam::ScaleFlightPull(ctx.r3.u32);
    if (trapteam::FourPlayers())
    {
        const uint32_t op = ctx.r3.u32;
        const int line = LineOp(op);
        if (line == 2 && g_line.op != 0)
        {
            // Not for another pair: the block skipped as a 'use macro' that does not run skips it.
            g_memory.Write<uint32_t>(ScriptPc, W(ScriptPc) + Block(op));
            return;
        }
        if (line == 1)
        {
            int next = 0;
            if (g_line.op == op)
            {
                next = g_line.run + 1;
                LineLeave();
            }
            else
            {
                LineLeave();
                LinePairsNow(g_interface.Get());
            }
            const uint32_t from = next < g_line.count && LineWordsFound() && g_minionPlacement[0].Get() != 0 &&
                                          g_minionPlacement[1].Get() != 0
                                      ? LineReturnFrom(op)
                                      : 0;
            if (from != 0)
            {
                LineEnter(next);
                GAME_IMP(Players_UseMacro)(ctx, base);
                if (LineReturnHere(op, from))
                {
                    g_line.op = op;
                    static std::once_flag logged;
                    std::call_once(logged, [] { fprintf(stderr, "[players] the co-op line joins Players 3 and 4\n"); });
                }
                else
                    LineLeave(); // it did not run: no more pairs this frame
                return;
            }
        }
    }
    if (trapteam::FourPlayers())
    {
        ctx.r3.u64 = trapteam::CaptionNameOp(ctx.r3.u32);
        JoinStep(ctx.r3.u32);
        if (BadGroundWarp(ctx.r3.u32))
            g_badGroundAt = std::chrono::steady_clock::now();
        if (SetsVelocity(ctx.r3.u32))
            g_launchAt = std::chrono::steady_clock::now();
        ReportStep(ctx.r3.u32);
        PruneWarps(ctx.r3.u32);
        if (PowerSwitch(ctx.r3.u32))
            SwitchStart(ctx.r3.u32);
    }
    GAME_IMP(Players_UseMacro)(ctx, base);
}

namespace
{
    trapteam::script::Global g_portalUi("portal ui");

    // The join prompt's sprite: 'portal ui'.'join prompt'.'prompt', a placement whose object is at +0x1C.
    uint32_t PromptSprite()
    {
        uint32_t prompt = Member(g_portalUi.Get(), "join prompt");
        if (W(prompt) == ReferenceVtable)
            prompt = Target(prompt);
        const uint32_t sprite = W(Member(prompt, "prompt") + 0x1C);
        return W(sprite) == SpriteVtable ? sprite : 0;
    }

    // The first of Players 3 and 4's records free while Players 1 and 2 play: 2 or 3, else 0.
    uint32_t FreeExtraRecord()
    {
        const uint32_t iface = g_interface.Get(), playing = Member(iface, "players playing");
        bool in[4] = {};
        for (uint32_t i = 0; i < 4; i++)
            for (uint32_t k = 0; k < 4; k++)
                if (const uint32_t record = Record(iface, k); record != 0 && Item(playing, i) == record)
                    in[k] = true;
        if (!in[0] || !in[1])
            return 0;
        return !in[2] ? 2 : !in[3] ? 3 : 0;
    }

    // 'set value' on the join prompt's sprite ('portal ui'.'join prompt'.'prompt'.<a member>). Remembered per op.
    bool PromptSet(uint32_t op)
    {
        static uint32_t seen[1024], is[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] != op)
        {
            const uint32_t path = W(op + 0x1C), items = W(path + ListItems);
            seen[slot] = op;
            is[slot] = W(path + ListCount) == 4 && NameAt(W(items + 4), VariableName) == "join prompt" &&
                       NameAt(W(items + 8), VariableName) == "prompt";
        }
        return is[slot] != 0;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_SetValue));
PPC_FUNC(GAME_HOOK(Players_SetValue))
{
    const uint32_t op = ctx.r3.u32;
    GAME_IMP(Players_SetValue)(ctx, base);
    if (g_markerFor != 0 && MarkerColourSet(op))
    {
        const uint32_t colour = W(W(op + 0x1C)) == PathVtable ? W(W(W(op + 0x1C) + ListItems)) : 0;
        for (uint32_t k = 0; colour != 0 && k < 16; k++)
            if (const uint32_t v = W(colour + 4 * k); v == trapteam::MarkerColour(0) || v == trapteam::MarkerColour(1))
                g_memory.Write<uint32_t>(colour + 4 * k, trapteam::MarkerColour(g_markerFor));
        g_markerSpawnFor = g_markerFor;
        g_markerSpawns = 0;
        g_markerFor = 0;
    }
    if (!trapteam::FourPlayers() || !PromptSet(op))
        return;
    // The game puts the prompt where Player 2's panel is; with Players 1 and 2 playing, it goes where the next
    // player's panel will be, at the top.
    const uint32_t sprite = PromptSprite();
    if (sprite == 0)
        return;
    if (const uint32_t record = FreeExtraRecord(); record != 0)
        PlaceTop(sprite, record == 2 ? 0x66 : 0x88, g_prompt);
    else if (g_prompt.root == sprite && W(sprite + SpriteHeight) == g_prompt.height)
    {
        g_memory.Write<uint32_t>(sprite + SpriteHeight, g_prompt.bottom);
        g_prompt = {};
    }
}

// 'clone' (OpSpawn): the clone made is at +0x1C after it runs.
PPC_FUNC_IMPL(GAME_IMP(Players_Spawn));
PPC_FUNC(GAME_HOOK(Players_Spawn))
{
    const uint32_t op = ctx.r3.u32;
    GAME_IMP(Players_Spawn)(ctx, base);
    if (g_markerSpawnFor != 0 && ++g_markerSpawns == 3)
    {
        g_numberActor[g_markerSpawnFor - 2] = W(op + 0x1C);
        g_markerSpawnFor = 0;
    }
}

namespace
{
    // 'Prompt Internal - Update' (a chest, a cannon, any button prompt) goes through the characters near the prompt:
    // it sets the placement 'Actor Scratch G1' to one, then 'controller ref' to 'controller 1' if that is Player 1's
    // character, else to 'controller 2', and reads the button there. The set of 'controller ref' to 'controller 2' right
    // after a set of 'Actor Scratch G1' is that choice.
    enum class RefSet : uint8_t
    {
        Other,
        Scratch,
        PromptController
    };
    RefSet KindOf(uint32_t op)
    {
        static uint32_t seen[1024];
        static RefSet kind[1024];
        const uint32_t slot = (op >> 2) & 1023;
        if (seen[slot] == op)
            return kind[slot];
        const uint32_t to = W(op + 0x1C), from = W(op + 0x20);
        const uint32_t target = W(to + ListCount) == 1 ? W(W(to + ListItems)) : 0;
        const uint32_t source = W(from + ListCount) == 1 ? W(W(from + ListItems)) : 0;
        RefSet k = RefSet::Other;
        if (W(target) == PlacementVtable && NameOf(target) == "Actor Scratch G1")
            k = RefSet::Scratch;
        else if (W(target) == VariableVtable && NameAt(target, VariableName) == "controller ref" &&
                 ControllerName(source) == "controller 2")
            k = RefSet::PromptController;
        seen[slot] = op;
        kind[slot] = k;
        return k;
    }

    // 0 or 1 for Players 3 and 4's character, else -1.
    int ExtraOf(uint32_t actor)
    {
        const uint32_t iface = g_interface.Get();
        for (int extra = 0; actor != 0 && iface != 0 && extra < 2; extra++)
            if (Character(Record(iface, 2 + uint32_t(extra))) == actor)
                return extra;
        return -1;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_SetReference));
PPC_FUNC(GAME_HOOK(Players_SetReference))
{
    static uint32_t scratch = 0; // 'Actor Scratch G1' when the last 'set reference' run was its own, else 0
    const uint32_t op = ctx.r3.u32;
    const RefSet kind = trapteam::FourPlayers() ? KindOf(op) : RefSet::Other;
    const int extra = kind == RefSet::PromptController && scratch != 0 ? ExtraOf(W(scratch + PlacementObject)) : -1;
    scratch = 0;
    const uint32_t at = extra >= 0 ? W(op + 0x20) : 0, slot = at != 0 ? W(at + ListItems) : 0;
    const uint32_t second = slot != 0 ? W(slot) : 0, own = second + uint32_t(1 + extra) * ControllerSize;
    if (extra >= 0 && ControllerName(own) == (extra == 0 ? "controller 3" : "controller 4"))
    {
        // The game's own op, run with Player 3's or 4's controller in place of 'controller 2'.
        g_memory.Write<uint32_t>(slot, own);
        GAME_IMP(Players_SetReference)(ctx, base);
        g_memory.Write<uint32_t>(slot, second);
        static std::once_flag logged;
        std::call_once(logged, [] { fprintf(stderr, "[players] prompts take Players 3 and 4's own buttons\n"); });
        return;
    }
    GAME_IMP(Players_SetReference)(ctx, base);
    if (trapteam::FourPlayers())
        trapteam::CaptionNameSet(op);
    if (kind == RefSet::Scratch)
        scratch = W(W(op + 0x1C) + ListItems) != 0 ? W(W(W(op + 0x1C) + ListItems)) : 0;
}
