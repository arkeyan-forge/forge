// Players 3 and 4 [SwapForce] with [swapforce] four_players (games/swapforce/docs/players.md).
//
// The game knows two players. A third or fourth controller presses A while Players 1 and 2 play: the next new figure
// on the portal becomes that player's (its portal entry's owner 2 or 3), its character loads into a character manager
// slot of the player's own and spawns by Player 1 through the game's spawn. Its hero handle is kept here instead of
// the game's two-entry table; the game's per-player lookups (controller, heroes, character name) answer for players 2
// and 3 from here. At a level change the game drops its players' heroes as player 1 does; at the next level's start
// they spawn again. Lifting the figure drops the player.
#include "extra_players.h"
#include "d3d/place_swap.h"
#include "host/collection/catalogue.h"
#include "host/collection/collection.h"
#include "addresses.h"
#include "game_hooks.h"
#include "host/input.h"
#include "host/player_panels.h"
#include "host/settings.h"
#include "juice_menu.h"
#include "memory.h"
#include "netplay/clock.h"
#include "thread.h"
#include <bit>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <limits>
#include <ppc_config.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <ppc_context.h>
#include <string>
#include <vector>

static std::atomic<int> g_waitingPlayer{ 0 };
int sfplayers::WaitingPlayer() { return g_waitingPlayer.load(std::memory_order_relaxed); }
// The portal screen run for Player 3 or 4 (-1: none). It keeps two players' worth of state of its own, so it runs as
// Player 2's, and its calls that pass that player on (ScreenCode) get Player 3's or 4's.
static std::atomic<int> g_screenFor{ -1 };
uint32_t sfplayers::ScreenPlayer(uint32_t player)
{
    const int e = g_screenFor.load(std::memory_order_relaxed);
    return e >= 0 && player == 1 ? uint32_t(2 + e) : player;
}

bool sfplayers::FourPlayers()
{
    static const bool on = ::FourPlayers() && !netplay::Enabled();
    return on;
}

namespace
{
    using namespace sfplayers;

    uint32_t W(uint32_t a) { return g_memory.Read<uint32_t>(a); }
    float F(uint32_t a) { return std::bit_cast<float>(W(a)); }
    void SetF(uint32_t a, float v) { g_memory.Write<uint32_t>(a, std::bit_cast<uint32_t>(v)); }
    Spot SpotAt(uint32_t a) { return { F(a), F(a + 4), F(a + 8) }; }

    std::string GuestString(uint32_t a, uint32_t max = 64)
    {
        std::string out;
        if (a < 0x80000000u || a >= 0xA0000000u)
            a &= ~1u;
        for (uint32_t i = 0; a != 0 && i < max; i++)
        {
            const char c = char(g_memory.Read<uint8_t>(a + i));
            if (c == 0)
                break;
            out += c;
        }
        return out;
    }
    bool SameName(const std::string& a, const std::string& b)
    {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); i++)
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                return false;
        return true;
    }

    // Player 3 (0) and Player 4 (1).
    struct Extra
    {
        int pad = -1;        // the controller (user), -1: not joined
        double joinedAt = 0; // when A was pressed
        double askAt = 0;    // the Toy Box is asked for its figure from then (A again: asked again)
        uint32_t entry = 0;  // its portal entry, 0 while waiting for a figure
        std::string name;    // its character
        std::string shown;   // its panel's name: a swapper's as the Toy Box gives it (its entry says "Shapeshifter")
        bool spawnDue = false;
        bool askAgain = false; // its figure was lifted: the portal screen asks for one again
        double downAt = 0;     // when its Skylander was found out of health
        uint32_t handle = 0, hero = 0;
        double spawnedAt = 0;
        bool watchLanding = false; // just arrived: it may fall through the floor
        float lastZ = 0;
        int putBack = 0; // times put back after falling through on arrival
        uint32_t nameBuf = 0, nameWord = 0; // the name as a C string and as the game's interned word
        std::string nameMade;
        uint32_t hat = 0;  // a hat the game asked to put on, until it is on
        uint32_t worn = 0; // the hat it put on this hero
    };
    Extra g_extra[2];
    uint32_t g_portalStatus = 0; // CPortalStatus, from the tag hooks
    double g_tagChangedAt = 0;

    double Now()
    {
        static const auto start = std::chrono::steady_clock::now();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    }

    // The character manager's two players' state, swapped for an extra player's own while the game registers or
    // releases one of its characters.
    constexpr uint32_t StateLo = 0x1AC, StateHi = 0x1DC;
    struct Slot
    {
        int refs = 0; // its characters registered (hero, halves)
        uint8_t state[StateHi - StateLo] = {};
        uint32_t buffers[5] = {};
    };
    Slot g_slots[2];
    uint8_t g_real[StateHi - StateLo];
    int g_inside = -1;  // the slot swapped in
    int g_forcing = -1; // the extra player whose character loads now
    bool g_dropping = false;

    // The portal screen's functions that read its player (start, end): their calls pass that player on.
    struct Range
    {
        uint32_t begin, end;
    };
    constexpr Range ScreenCode[] = { { 0x829AA2C8, 0x829AA5A0 }, { 0x829AA6C0, 0x829AA858 }, { 0x829AAA98, 0x829AB218 },
        { 0x829ADEC8, 0x829ADFCC }, { 0x829AE028, 0x829AE784 }, { 0x829B8C10, 0x829B9278 }, { 0x829B95C0, 0x829B9878 },
        { 0x829B9A08, 0x829B9E08 }, { 0x829BDD08, 0x829BE140 }, { 0x829BE268, 0x829BE940 }, { 0x829BF6E8, 0x829BF9B8 },
        { 0x829BFA10, 0x829BFFC8 }, { 0x829C0190, 0x829C0284 }, { 0x829C03F8, 0x829C0620 }, { 0x829C34B8, 0x829C39F8 },
        { 0x829C3A70, 0x829C3B10 }, { 0x829C43B0, 0x829C4A98 }, { 0x829C4C08, 0x829C4EF0 }, { 0x829C8CE0, 0x829C8F00 },
        { 0x829C9970, 0x829CA008 } };
    uint32_t ScreenPlayer(uint32_t player, uint32_t lr)
    {
        const int e = g_screenFor.load(std::memory_order_relaxed);
        if (e < 0 || player != 1)
            return player;
        for (const Range& r : ScreenCode)
            if (lr >= r.begin && lr < r.end)
                return uint32_t(2 + e);
        return player;
    }

    void Put32(uint8_t* p, uint32_t v)
    {
        p[0] = uint8_t(v >> 24);
        p[1] = uint8_t(v >> 16);
        p[2] = uint8_t(v >> 8);
        p[3] = uint8_t(v);
    }

    void Enter(uint32_t manager, int e)
    {
        Slot& s = g_slots[e];
        for (uint32_t o = StateLo; o < StateHi; o++)
            g_real[o - StateLo] = g_memory.Read<uint8_t>(manager + o);
        if (s.buffers[0] == 0)
        {
            const uint32_t sizes[5] = { W(game::PlayersHeroBufferSize), W(game::PlayersHalfBufferSizes + 8),
                W(game::PlayersHalfBufferSizes + 12), W(game::PlayersHalfBufferSizes),
                W(game::PlayersHalfBufferSizes + 4) };
            for (int i = 0; i < 5; i++)
                s.buffers[i] = PhysicalAlloc(sizes[i], 0x1000, 0xA0000000u);
            fprintf(stderr, "[players] Player %d's character slot: %.1f MB\n", e + 3,
                (sizes[0] + sizes[1] + sizes[2] + sizes[3] + sizes[4]) / 1048576.0);
        }
        if (s.refs == 0)
        {
            std::memset(s.state, 0, sizeof(s.state));
            s.state[0] = s.state[1] = s.state[2] = 1; // one hero, one sub of each half
            for (int i = 0; i < 5; i++)
                Put32(s.state + 0x1B4 - StateLo + 8 * uint32_t(i), s.buffers[i]);
        }
        for (uint32_t o = StateLo; o < StateHi; o++)
            g_memory.Write<uint8_t>(manager + o, s.state[o - StateLo]);
        g_inside = e;
    }
    void Leave(uint32_t manager, int e)
    {
        for (uint32_t o = StateLo; o < StateHi; o++)
        {
            g_slots[e].state[o - StateLo] = g_memory.Read<uint8_t>(manager + o);
            g_memory.Write<uint8_t>(manager + o, g_real[o - StateLo]);
        }
        g_inside = -1;
    }
    uint32_t ToSpare(uint32_t id) { return g_inside >= 0 ? SpareOf(g_inside, id) : id; }
    // A spare id of an extra player whose slot holds characters, else -1 (the ids are the game's own otherwise).
    int InUse(uint32_t id)
    {
        const int e = SpareOwner(id);
        return e >= 0 && g_slots[e].refs > 0 ? e : -1;
    }

    // The character's id in the manager (a spare id for an extra player's), outside any swap.
    uint32_t CharacterId(const PPCContext& ctx, uint32_t manager, uint32_t name, uint32_t half)
    {
        PPCContext c = ctx;
        c.r3.u64 = manager;
        c.r4.u64 = name;
        c.r5.u64 = half;
        CallGuest(c, game::PlayersCharacterIdOf);
        return c.r3.u32;
    }

    // name fits: a 64-byte buffer of ours, or the game's own key rewritten at its length.
    void WriteName(uint32_t buf, const std::string& name)
    {
        for (size_t i = 0; i <= name.size(); i++)
            g_memory.Write<uint8_t>(buf + uint32_t(i), uint8_t(name.c_str()[i]));
    }
    // The extra player's character name as the game's interned word (made again after the game's drop resets it).
    uint32_t NameWord(PPCContext& ctx, Extra& x)
    {
        if (x.nameBuf == 0)
        {
            x.nameBuf = PhysicalAlloc(64, 16, 0xA0000000u);
            x.nameWord = PhysicalAlloc(16, 16, 0xA0000000u);
            g_memory.Write<uint32_t>(x.nameWord, 0u);
        }
        if (W(x.nameWord) == 0)
            x.nameMade.clear();
        if (x.nameMade != x.name)
        {
            WriteName(x.nameBuf, x.name);
            PPCContext c = ctx;
            c.r3.u64 = x.nameWord;
            c.r4.u64 = x.nameBuf;
            CallGuest(c, game::PlayersStringAssign);
            x.nameMade = x.name;
        }
        return x.nameWord;
    }

    // Drops the extra player's hero: the game's drop runs as player 1, with this hero and name in player 1's entries.
    void Drop(PPCContext& ctx, int e)
    {
        Extra& x = g_extra[e];
        if (x.handle == 0)
            return;
        const uint32_t sys = game::PlayersSystem, word = NameWord(ctx, x);
        const uint32_t savedHandle = W(sys + 0x98), savedName = W(sys + 0xC);
        g_memory.Write<uint32_t>(sys + 0x98, x.handle);
        g_memory.Write<uint32_t>(sys + 0xC, W(word));
        g_memory.Write<uint32_t>(word, 0u); // handed over: the drop's own name reset releases it
        if (x.hero != 0)
            g_memory.Write<uint32_t>(x.hero + 0x408, 1u);
        x.handle = 0;
        g_dropping = true;
        PPCContext d = ctx;
        d.r3.u64 = sys;
        d.r4.u64 = game::PlayersEmptyName;
        d.r5.u64 = 1;
        d.r6.u64 = 0;
        d.r7.u64 = 0;
        CallGuest(d, game::PlayersSetCharacterFn);
        g_dropping = false;
        g_memory.Write<uint32_t>(sys + 0x98, savedHandle);
        g_memory.Write<uint32_t>(sys + 0xC, savedName);
        x.hero = 0;
        fprintf(stderr, "[players] Player %d's %s dropped\n", e + 3, x.name.c_str());
    }

    // An upright rotation facing yaw, for the game's spawn and placement.
    uint32_t Upright(float yaw)
    {
        static uint32_t rot = 0;
        if (rot == 0)
            rot = PhysicalAlloc(16, 16, 0xA0000000u);
        g_memory.Write<uint32_t>(rot, 0u);
        g_memory.Write<uint32_t>(rot + 4, 0u);
        SetF(rot + 8, yaw);
        return rot;
    }
    // Places a hero as the game does (vtable +0x7C: position, then rotation), upright and facing yaw. The rotation
    // setter alone (+0x78) given a position left the hero tilted at the world's origin, under the level.
    void PlaceHero(const PPCContext& ctx, uint32_t hero, uint32_t pos, float yaw)
    {
        PPCContext t = ctx;
        t.r3.u64 = hero;
        t.r4.u64 = pos;
        t.r5.u64 = Upright(yaw);
        CallGuest(t, W(W(hero) + 0x7C));
    }

    // Loads the extra player's character into its slot and spawns it (pos: 3 floats, 0: the level's start).
    void Spawn(PPCContext& ctx, int e, uint32_t pos, float yaw)
    {
        Extra& x = g_extra[e];
        NameWord(ctx, x);
        WriteName(x.nameBuf, x.name);
        // Its per-player counters (CGameState +16 holds four; the game fills Players 1 and 2's, 0x3E0 bytes apart).
        const uint32_t blocks = W(W(W(game::PlayersGameState) + 16) + 16);
        if (W(blocks + 4 * uint32_t(2 + e)) == 0)
        {
            const uint32_t size = W(blocks + 4) - W(blocks);
            const uint32_t block = PhysicalAlloc(size, 16, 0xA0000000u);
            for (uint32_t o = 0; o < size; o += 4)
                g_memory.Write<uint32_t>(block + o, 0u);
            g_memory.Write<uint32_t>(blocks + 4 * uint32_t(2 + e), block);
        }
        g_forcing = e;
        PPCContext c = ctx;
        CallGuest(c, game::PlayersRefs);
        c.r4.u64 = x.nameBuf;
        c.r5.u64 = 0x65;
        CallGuest(c, game::PlayersRefUp);
        PPCContext s = ctx;
        s.r3.u64 = game::PlayersSystem;
        s.r4.u64 = x.nameBuf;
        s.r5.u64 = uint32_t(2 + e);
        s.r6.u64 = uint32_t(2 + e);
        // As set-character spawns a figure swapped in: at its place (0: the level's start), then placed there.
        s.r7.u64 = pos;
        s.r8.u64 = pos != 0 ? Upright(yaw) : 0;
        CallGuest(s, game::PlayersSpawn);
        g_forcing = -1;
        x.hero = s.r3.u32;
        x.spawnedAt = Now();
        x.worn = 0;
        x.watchLanding = true;
        x.putBack = 0;
        if (x.hero != 0)
        {
            PPCContext a = ctx;
            a.r3.u64 = x.hero + 0x10;
            CallGuest(a, game::PlayersActivate);
            if (pos != 0)
            {
                PlaceHero(ctx, x.hero, pos, yaw);
                PPCContext d = ctx;
                d.r3.u64 = x.hero + 0x10;
                d.r4.u64 = 0;
                CallGuest(d, game::PlayersPlaced);
            }
        }
        fprintf(stderr, "[players] Player %d's %s in (hero %08X, handle %08X, controller %d)\n", e + 3, x.name.c_str(),
            x.hero, x.handle, x.pad + 1);
    }

    // Where a hero arrives by Player 1's hero `one` (extra_players.h's Behind), written to a guest buffer of ours.
    uint32_t BehindOne(uint32_t one)
    {
        static uint32_t where = 0;
        if (where == 0)
            where = PhysicalAlloc(16, 16, 0xA0000000u);
        const Spot at = Behind(SpotAt(one + 0x28), F(one + 0x3C));
        SetF(where, at.x);
        SetF(where + 4, at.y);
        SetF(where + 8, at.z);
        return where;
    }

    // Behind Player 1, facing its way.
    void SpawnByPlayerOne(PPCContext& ctx, int e)
    {
        PPCContext f = ctx;
        f.r3.u64 = game::PlayersSystem;
        f.r4.u64 = 0;
        CallGuest(f, game::PlayersHeroOf);
        const uint32_t one = f.r3.u32;
        Spawn(ctx, e, one != 0 ? BehindOne(one) : 0, one != 0 ? F(one + 0x3C) : 0);
    }

    bool Playing(int e) { return g_extra[e].handle != 0; }
    // While Player 3's or 4's HUD copy opens or updates, its player behaviours' player is still the copied one's (0 for
    // Player 1's HUD, 1 for Player 2's) or, once set, theirs: both stand for that player then.
    thread_local int t_hudFor = -1;
    int ExtraOfPlayer(uint32_t player)
    {
        if (player == 2 || player == 3)
            return int(player) - 2;
        return t_hudFor >= 0 && player == uint32_t(t_hudFor) ? t_hudFor : -1;
    }

    // The portal's character entries of Players 3 and 4 are taken out of the list while the game counts or pairs:
    // it knows two players, and a swapper's halves pair only while the list holds fewer than two entries.
    struct Hidden
    {
        uint32_t status = 0, list = 0, count = 0, units = 0;
        std::vector<uint32_t> all, out;
    };
    bool JoinWaiting()
    {
        return (g_extra[0].pad >= 0 && g_extra[0].entry == 0) || (g_extra[1].pad >= 0 && g_extra[1].entry == 0);
    }
    // all: Players 1 and 2's entries too (a join waiting for its figure pairs halves as if no one played).
    Hidden Hide(uint32_t status, bool units, bool all = false)
    {
        Hidden h;
        h.status = status;
        h.list = W(status + 0xC);
        h.count = W(h.list + 8);
        const uint32_t items = W(h.list + 0x14);
        uint32_t kept = 0;
        for (uint32_t i = 0; i < h.count && i < 64; i++)
        {
            const uint32_t it = W(items + 4 * i);
            h.all.push_back(it);
            if (it != 0 && int32_t(W(it + 0x14)) >= (all ? 0 : 2))
                h.out.push_back(it);
            else
                g_memory.Write<uint32_t>(items + 4 * kept++, it);
        }
        if (h.out.empty())
            return h;
        g_memory.Write<uint32_t>(h.list + 8, kept);
        if (units)
        {
            h.units = W(status + 0x14);
            g_memory.Write<uint32_t>(status + 0x14, h.units - 2 * uint32_t(h.out.size()));
        }
        return h;
    }
    // Puts the whole list back as it was (the game changed nothing in it).
    void Restore(const Hidden& h)
    {
        if (h.out.empty())
            return;
        const uint32_t items = W(h.list + 0x14);
        for (size_t i = 0; i < h.all.size(); i++)
            g_memory.Write<uint32_t>(items + 4 * uint32_t(i), h.all[i]);
        g_memory.Write<uint32_t>(h.list + 8, h.count);
        if (h.units != 0)
            g_memory.Write<uint32_t>(h.status + 0x14, h.units);
    }
    // The pairing finds a swapper's halves among the portal's tags that are in no listed entry: the hidden entries' tags
    // go out of the tag list with them, or it would pair Players 1 and 2's halves again into an entry of nobody's.
    struct HiddenTags
    {
        uint32_t list = 0, count = 0;
        std::vector<uint32_t> all;
    };
    HiddenTags HideTags(uint32_t status, const Hidden& h)
    {
        HiddenTags t;
        if (h.out.empty())
            return t;
        t.list = W(status + 8);
        t.count = W(t.list + 8);
        const uint32_t items = W(t.list + 0x14);
        auto inHidden = [&](uint32_t tag) {
            for (uint32_t entry : h.out)
            {
                const uint32_t tags = W(entry + 0x10), n = tags != 0 ? W(tags + 8) : 0;
                for (uint32_t k = 0; k < n; k++)
                    if (W(W(tags + 0x14) + 4 * k) == tag)
                        return true;
            }
            return false;
        };
        uint32_t kept = 0;
        for (uint32_t i = 0; i < t.count && i < 64; i++)
        {
            const uint32_t tag = W(items + 4 * i);
            t.all.push_back(tag);
            if (!inHidden(tag))
                g_memory.Write<uint32_t>(items + 4 * kept++, tag);
        }
        g_memory.Write<uint32_t>(t.list + 8, kept);
        return t;
    }
    void RestoreTags(const HiddenTags& t)
    {
        if (t.list == 0)
            return;
        const uint32_t items = W(t.list + 0x14);
        for (size_t i = 0; i < t.all.size(); i++)
            g_memory.Write<uint32_t>(items + 4 * uint32_t(i), t.all[i]);
        g_memory.Write<uint32_t>(t.list + 8, t.count);
    }
    // Puts the hidden entries back at the end (the game may have added one).
    void Append(PPCContext& ctx, const Hidden& h)
    {
        for (uint32_t it : h.out)
        {
            const uint32_t n = W(h.list + 8), cap = W(h.list + 0xC);
            if (n < cap)
            {
                g_memory.Write<uint32_t>(W(h.list + 0x14) + 4 * n, it);
                g_memory.Write<uint32_t>(h.list + 8, n + 1);
                continue;
            }
            PPCContext c = ctx;
            c.r3.u64 = h.list;
            c.r4.u64 = it;
            CallGuest(c, game::PlayersListPush);
            g_memory.Write<uint32_t>(it + 4, W(it + 4) - 1); // the push took a reference
        }
    }

    // A swapper entry's name from its two tags' toy types (tag +8: its data, +0xC the type), empty for one figure.
    std::string SwapperShown(uint32_t entry)
    {
        const uint32_t tags = W(entry + 0x10);
        if (tags == 0 || W(tags + 8) != 2)
            return {};
        std::string top, bottom;
        for (uint32_t k = 0; k < 2; k++)
        {
            const uint32_t data = W(W(W(tags + 0x14) + 4 * k) + 8);
            const collection::Toy* toy =
                data != 0 ? collection::Catalogue::Get().Find(uint16_t(W(data + 0xC))) : nullptr;
            if (toy == nullptr)
                return {};
            (toy->name.ends_with(" (top)") ? top : bottom) = toy->name;
        }
        return top.empty() || bottom.empty() ? std::string() : collection::SwapperName(top, bottom);
    }
    // A join waiting for its figure takes the first character entry nobody owns.
    void Claim(PPCContext& ctx, uint32_t status)
    {
        for (int e = 0; e < 2; e++)
        {
            Extra& x = g_extra[e];
            if (x.pad < 0 || x.entry != 0)
                continue;
            const uint32_t list = W(status + 0xC), n = W(list + 8), items = W(list + 0x14);
            for (uint32_t i = 0; i < n; i++)
            {
                const uint32_t it = W(items + 4 * i);
                if (it == 0 || W(it + 0x14) != 0xFFFFFFFFu)
                    continue;
                PPCContext c = ctx;
                c.r3.u64 = it;
                c.r4.u64 = uint32_t(2 + e);
                CallGuest(c, game::PlayersClaim);
                x.entry = it;
                x.name = GuestString(W(it + 8), 63);
                x.shown = SwapperShown(it);
                x.spawnDue = true;
                fprintf(stderr, "[players] Player %d's figure: %s\n", e + 3, x.name.c_str());
                return;
            }
        }
    }
    bool InList(uint32_t status, uint32_t entry)
    {
        const uint32_t list = W(status + 0xC), n = W(list + 8), items = W(list + 0x14);
        for (uint32_t i = 0; i < n; i++)
            if (W(items + 4 * i) == entry)
                return true;
        return false;
    }

    // Its Skylander out, the figure kept: the portal screen asks the player for a figure again.
    void AskAgain(PPCContext& ctx, int e)
    {
        Drop(ctx, e);
        g_extra[e].entry = 0;
        g_extra[e].downAt = 0;
        g_extra[e].name.clear();
        g_extra[e].shown.clear();
        g_extra[e].askAgain = true;
    }

    void Quit(PPCContext& ctx, int e, const char* why)
    {
        Drop(ctx, e);
        fprintf(stderr, "[players] Player %d leaves (%s)\n", e + 3, why);
        g_extra[e].pad = -1;
        g_extra[e].entry = 0;
        g_extra[e].spawnDue = false;
        g_extra[e].askAgain = false;
        g_extra[e].name.clear();
        g_extra[e].shown.clear();
    }

    // A hero that arrived (the portal screen, a level's start) may first fall through a moving floor (the tutorial ship's
    // deck) into what is below: standing still there, far below Players 1 and 2, it is put behind Player 1 again, where it
    // now stands.
    void CheckLanding(PPCContext& ctx, double now)
    {
        uint32_t heroes[2] = {};
        float lower = std::numeric_limits<float>::max();
        for (uint32_t p = 0; p < 2; p++)
        {
            PPCContext f = ctx;
            f.r3.u64 = game::PlayersSystem;
            f.r4.u64 = p;
            CallGuest(f, game::PlayersHeroOf);
            heroes[p] = f.r3.u32;
            if (heroes[p] != 0)
                lower = std::min(lower, F(heroes[p] + 0x30));
        }
        if (heroes[0] == 0)
            return;
        for (int e = 0; e < 2; e++)
        {
            Extra& x = g_extra[e];
            if (x.hero == 0 || W(x.hero + 0x10C) != x.handle || !x.watchLanding)
                continue;
            const float z = F(x.hero + 0x30);
            const bool still = std::fabs(z - x.lastZ) < 1;
            x.lastZ = z;
            if (now - x.spawnedAt > LandingWatch || x.putBack >= LandingTries)
                x.watchLanding = false;
            else if (still && now - x.spawnedAt >= LeashAfterSpawn && FellThrough(lower, z) &&
                     int32_t(W(x.hero + 0x478)) <= 0)
            {
                PlaceHero(ctx, x.hero, BehindOne(heroes[0]), F(heroes[0] + 0x3C));
                x.putBack++;
                fprintf(stderr, "[players] Player %d fell through on arrival (%.0f below): put behind Player 1\n",
                    e + 3, lower - z);
            }
        }
    }

    double g_padTouchedAt[MaxUsers] = {};
    bool Touched(const GamepadState& s)
    {
        constexpr int Dead = 8000;
        return s.buttons != 0 || s.leftTrigger > 30 || s.rightTrigger > 30 || std::abs(s.thumbLX) > Dead ||
               std::abs(s.thumbLY) > Dead || std::abs(s.thumbRX) > Dead || std::abs(s.thumbRY) > Dead;
    }

    // The tether between the four players (extra_players.h, HeldBy).
    void HoldNear(PPCContext& ctx)
    {
        static uint32_t buffer = 0;
        static Spot last[4];
        static uint32_t known[4] = {};
        static double holdingSince[4] = {};
        static Flight flights[4];
        static double lastAt = 0, menuUntil = 0;
        const double now = Now(), dt = now - lastAt;
        lastAt = now;
        // A menu (the Skylander screen) may stand the hero somewhere else: no tether until a moment after it closes.
        if (juicemenu::MenuOpen())
            menuUntil = now + 1;
        uint32_t heroes[4] = {};
        for (int p = 0; p < 2; p++)
        {
            PPCContext f = ctx;
            f.r3.u64 = game::PlayersSystem;
            f.r4.u64 = uint64_t(p);
            CallGuest(f, game::PlayersHeroOf);
            heroes[p] = f.r3.u32;
        }
        for (int e = 0; e < 2; e++)
            if (const Extra& x = g_extra[e];
                x.hero != 0 && W(x.hero + 0x10C) == x.handle && now - x.spawnedAt >= LeashAfterSpawn)
                heroes[e + 2] = x.hero;
        bool in[4] = {}, gameHolds = heroes[0] == 0;
        Spot at[4];
        for (int p = 0; p < 4; p++)
            if (heroes[p] != 0)
            {
                in[p] = true;
                at[p] = SpotAt(heroes[p] + 0x28);
                // +0x478 above 0: the game holds the hero (scenes, some flying states; its position setter refuses).
                gameHolds = gameHolds || int32_t(W(heroes[p] + 0x478)) > 0;
            }
        if (gameHolds || now < menuUntil)
        {
            std::fill(std::begin(known), std::end(known), 0u);
            std::fill(std::begin(holdingSince), std::end(holdingSince), 0.0);
            return;
        }
        if (buffer == 0)
            buffer = PhysicalAlloc(16, 16, 0xA0000000u);
        auto place = [&](int p, Spot to) {
            g_memory.Write<uint32_t>(buffer, std::bit_cast<uint32_t>(to.x));
            g_memory.Write<uint32_t>(buffer + 4, std::bit_cast<uint32_t>(to.y));
            g_memory.Write<uint32_t>(buffer + 8, std::bit_cast<uint32_t>(to.z));
            PlaceHero(ctx, heroes[p], buffer, F(heroes[p] + 0x3C));
            at[p] = to;
        };
        // Moved by the game or flying: neither held nor holding another back.
        bool warped[4] = {}, steady[4] = {}, anyFlying = false;
        for (int p = 0; p < 4; p++)
        {
            const bool seen = in[p] && known[p] == heroes[p];
            warped[p] = seen && Warped(last[p], at[p], dt);
            if (!seen || warped[p])
                flights[p] = {};
            const bool flying = seen && !warped[p] && Flying(flights[p], at[p].z, at[p].z - last[p].z, dt, now);
            anyFlying = anyFlying || flying;
            steady[p] = in[p] && !warped[p] && !flying;
        }
        const bool movedOne[2] = { warped[0], warped[1] };
        bool holding[4] = {};
        int heldOf[4] = { -1, -1, -1, -1 };
        for (int p = 0; p < 4; p++)
        {
            if (!steady[p])
                continue;
            if (const int to = p >= 2 ? FollowWarp(at, in, movedOne, last, p) : -1; to >= 0)
            {
                fprintf(stderr, "[players] Player %d follows Player %d, moved by the game (%.0f across)\n", p + 1,
                    to + 1, Across(at[p], at[to]));
                place(p, Beside(at[to], at[p]));
            }
            else if (const int nearest = p >= 2 && !anyFlying ? LostFrom(at, in, p) : -1; nearest >= 0)
            {
                fprintf(stderr, "[players] Player %d lost (%.0f across, %.0f up from Player %d): put back\n", p + 1,
                    Across(at[p], at[nearest]), at[p].z - at[nearest].z, nearest + 1);
                place(p, Beside(at[nearest], at[p]));
            }
            else if (const int by = known[p] == heroes[p] ? HeldBy(at, steady, p, last[p]) : -1; by >= 0)
            {
                place(p, { last[p].x, last[p].y, at[p].z });
                holding[by] = true;
                heldOf[by] = p;
            }
        }
        for (int p = 0; p < 4; p++)
        {
            if (in[p])
                last[p] = at[p];
            known[p] = heroes[p];
            // Only a player left idle (or whose Skylander is stuck) is brought over: one who plays is never pulled.
            const int pad = p >= 2 ? g_extra[p - 2].pad : -1;
            const bool idle = pad >= 0 && pad < MaxUsers && now - g_padTouchedAt[pad] >= HoldFor;
            if (!holding[p] || !idle)
                holdingSince[p] = 0;
            else if (holdingSince[p] == 0)
                holdingSince[p] = now;
            else if (now - holdingSince[p] >= HoldFor)
            {
                const int q = heldOf[p];
                fprintf(stderr, "[players] Player %d held Player %d back %.0f s: put by them\n", p + 1, q + 1, HoldFor);
                place(p, Beside(at[q], at[p]));
                last[p] = at[p];
                holdingSince[p] = 0;
            }
        }
    }

    // Players 3 and 4's HUDs and join prompts are copies of the game's own Juice projects: Player 1's HUD for Player 3,
    // Player 2's for Player 4 (their player behaviours turned to players 2 and 3, Players_HudElement), and the "(A) JOIN"
    // prompt, each moved above Player 1's or 2's.
    struct Copy
    {
        uint32_t handle = 0; // a guest word: the game's handle to the project, cleared when the game ends it
        uint32_t project = 0;
        float x = 0, y = 0; // where it was put last; moved by the game since: put again
    };
    Copy g_huds[2], g_joins[2];
    std::atomic<uint32_t> g_hudProject[2] = {}, g_joinProject[2] = {};
    constexpr float JoinLeft = 903; // from Player 2's prompt to Player 1's (x 1008 and 105)
    constexpr float HudRaise = 495; // canvas units from Player 1's or 2's place (bottom) to the top of the screen

    uint32_t Manager(const PPCContext& ctx)
    {
        PPCContext m = ctx;
        CallGuest(m, game::GuiManager);
        return m.r3.u32;
    }

    // The project still open, as the game's own HUD code finds it through its handle.
    bool Live(const PPCContext& ctx, const Copy& c)
    {
        if (c.project == 0 || c.handle == 0 || W(c.handle) == 0)
            return false;
        const uint32_t h = W(c.handle);
        if ((W(h) & 0x03000000u) == 0)
            return W(h + 0x14) == c.project;
        PPCContext r = ctx;
        r.r3.u64 = c.handle;
        CallGuest(r, game::HandleResolve);
        return r.r3.u32 == c.project;
    }

    void Open(const PPCContext& ctx, Copy& c, uint32_t name, bool top, int hudFor)
    {
        static uint32_t params = 0;
        if (params == 0)
            params = PhysicalAlloc(32, 16, 0xA0000000u);
        if (c.handle == 0)
        {
            c.handle = PhysicalAlloc(16, 16, 0xA0000000u);
            g_memory.Write<uint32_t>(c.handle, 0);
        }
        // As the game opens its HUDs: priority 1, no layer, controller 2 (any), the rest 0.
        const uint32_t words[8] = { 0, 1, ~0u, 0, 0, 2, 0, 0 };
        for (uint32_t k = 0; k < 8; k++)
            g_memory.Write<uint32_t>(params + 4 * k, words[k]);
        PPCContext o = ctx;
        o.r3.u64 = Manager(ctx);
        o.r4.u64 = name;
        o.r5.u64 = params;
        o.r6.u64 = 0;
        t_hudFor = hudFor;
        CallGuest(o, top ? game::GuiOpenTop : game::GuiOpen);
        t_hudFor = -1;
        c.project = o.r3.u32;
        if (c.project == 0)
            return;
        PPCContext h = ctx;
        h.r3.u64 = c.handle;
        h.r4.u64 = c.project;
        CallGuest(h, game::HandleSet);
        c.x = c.y = std::numeric_limits<float>::quiet_NaN();
    }

    void Close(const PPCContext& ctx, Copy& c)
    {
        if (Live(ctx, c))
        {
            PPCContext k = ctx;
            k.r3.u64 = Manager(ctx);
            k.r4.u64 = 0;
            k.r5.u64 = 0;
            k.r6.u64 = c.project;
            CallGuest(k, game::GuiClose);
        }
        c.project = 0;
    }

    // Opens or closes the copy, then puts it at its place: the game's own place for it, moved by (dx, dy), and hidden
    // while the game's HUD is. A changed placeable is marked dirty, or its final visibility is not worked out again.
    void Keep(
        const PPCContext& ctx, Copy& c, bool want, uint32_t name, bool top, int hudFor, float dx, float dy, bool shown)
    {
        if (c.project != 0 && !Live(ctx, c))
            c.project = 0; // ended by the game: a level's end, or the prompt's own close
        if (want && c.project == 0)
            Open(ctx, c, name, top, hudFor);
        else if (!want && c.project != 0)
            Close(ctx, c);
        const uint32_t root = c.project != 0 ? W(c.project + 8) : 0;
        if (root == 0)
            return;
        const bool moved = F(root + 0x30) != c.x || F(root + 0x34) != c.y;
        if (moved)
        {
            c.x = F(root + 0x30) + dx;
            c.y = F(root + 0x34) + dy;
            SetF(root + 0x30, c.x);
            SetF(root + 0x34, c.y);
        }
        const uint32_t bits = W(root + 8);
        const uint32_t next = shown ? bits & ~game::PlaceableHidden : bits | game::PlaceableHidden;
        if (moved || next != bits)
            g_memory.Write<uint32_t>(root + 8, next | game::PlaceableDirty);
    }

    // Players 3 and 4 on screen: a free controller's "(A) JOIN", a joined player's figure prompt (a panel of ours),
    // then the game's HUD with that player's Skylander.
    void ShowPanels(PPCContext& ctx, bool inLevel, bool shown, int seat0, int seat1)
    {
        if (shown)
        {
            PPCContext f = ctx;
            f.r3.u64 = game::PlayersSystem;
            f.r4.u64 = 0;
            CallGuest(f, game::PlayersHeroOf);
            shown = f.r3.u32 != 0 && int32_t(W(f.r3.u32 + 0x478)) <= 0; // held: a cutscene
        }
        // The prompt once Player 2's Skylander is in, not at its seat's press: the game's own prompt is still closing.
        PPCContext two = ctx;
        two.r3.u64 = game::PlayersSystem;
        two.r4.u64 = 1;
        CallGuest(two, game::PlayersHeroOf);
        bool freePad = false;
        for (int pad = 0; pad < MaxUsers && !freePad && two.r3.u32 != 0; pad++)
            freePad = GamepadConnected(pad) && MayJoin(pad, seat0, seat1, g_extra[0].pad, g_extra[1].pad);
        const int next = FreeExtra(g_extra[0].pad >= 0, g_extra[1].pad >= 0);
        for (int e = 0; e < 2; e++)
        {
            const Extra& x = g_extra[e];
            const bool playing = x.hero != 0 && W(x.hero + 0x10C) == x.handle;
            const bool join = !playing && x.pad < 0 && e == next && freePad;
            Keep(ctx, g_huds[e], playing && inLevel, e == 0 ? game::Player1HudName : game::Player2HudName, false, e, 0,
                -HudRaise, shown);
            g_hudProject[e].store(g_huds[e].project, std::memory_order_relaxed);
            Keep(ctx, g_joins[e], join && inLevel, game::JoinName, true, -1, e == 0 ? -JoinLeft : 0, -HudRaise, shown);
            g_joinProject[e].store(g_joins[e].project, std::memory_order_relaxed);
            if (g_joins[e].project != 0)
                g_memory.Write<uint32_t>(g_joins[e].project + 0x20, 0); // it takes no controller: the step joins
            playerpanels::Panel p;
            if (shown && !playing && x.pad >= 0)
                p.state = playerpanels::State::Waiting;
            playerpanels::Set(e, p);
        }
    }

    // Players 3 and 4's controllers have seats 2 and 3 in the game's controller-to-seat table (Players_PadOfSeat
    // turns them back into controllers): the game's own Start and Back, the pause menu and the Skylander screen, answer
    // them for their player.
    void Seat(int seat0, int seat1)
    {
        static int seated[2] = { -1, -1 };
        for (int e = 0; e < 2; e++)
        {
            const int pad = Playing(e) && g_extra[e].pad != seat0 && g_extra[e].pad != seat1 ? g_extra[e].pad : -1;
            if (seated[e] >= 0 && seated[e] != pad &&
                int32_t(W(game::PlayersSeatPads + 8 + 4 * uint32_t(seated[e]))) == 2 + e)
                g_memory.Write<uint32_t>(game::PlayersSeatPads + 8 + 4 * uint32_t(seated[e]), ~0u);
            seated[e] = pad;
            if (pad >= 0 && int32_t(W(game::PlayersSeatPads + 8 + 4 * uint32_t(pad))) != 2 + e)
                g_memory.Write<uint32_t>(game::PlayersSeatPads + 8 + 4 * uint32_t(pad), uint32_t(2 + e));
        }
    }

    // The extra player whose Start or Back opened the menu shown (-1: none, or Player 1's or 2's): the menu, given
    // controller 1 for any controller the game has no seat for, is theirs (Players_MenuSeat, Players_MenuPad).
    int g_menuOwner = -1;
    constexpr uint32_t MenuSeatCode = 15; // the seat the menu belongs to (the seats' +0x28)
    double g_menuAsked = 0;

    void FollowMenu(int pad, uint16_t pressed, double now, int seat0, int seat1)
    {
        if ((pressed & (Button::Start | Button::Back)) == 0 || juicemenu::MenuOpen())
            return;
        if (pad == seat0 || pad == seat1)
            g_menuOwner = -1;
        for (int e = 0; e < 2; e++)
            if (g_extra[e].pad == pad && Playing(e))
            {
                g_menuOwner = e;
                g_menuAsked = now;
            }
    }

    // Once a frame: a controller's A joins, B or the wait's end cancels a join without a figure, a claimed figure
    // spawns.
    void RingPlaces(PPCContext& ctx);
    void WearHats(PPCContext& ctx, double now);
    void Step(PPCContext& ctx)
    {
        // The loading screen's render thread polls the controllers too, but lacks the game's per-thread context
        // (thread-local slot 1, read by a hero's move): the step waits for the game's own thread.
        if (const uint32_t tls = W(ctx.r13.u32); tls == 0 || W(tls + 4) == 0)
            return;
        static uint16_t last[MaxUsers] = {};
        const double now = Now();
        const int seat0 = int32_t(W(game::PlayersSeatPads)), seat1 = int32_t(W(game::PlayersSeatPads + 4));
        const uint32_t mm = W(game::PlayersMagicMoment);
        const bool idle = mm == 0 || W(mm + 0x20) == 0;
        const bool inLevel = W(game::PlayersSystem + 0x94) != 0;
        const bool story = ModeTakesFour(W(game::PlayersSystem + game::GameModeOffset));
        for (int pad = 0; pad < MaxUsers; pad++)
        {
            uint32_t packet = 0;
            const GamepadState state = GamepadConnected(pad) ? GetGamepad(packet, pad) : GamepadState{};
            const uint16_t buttons = state.buttons;
            if (Touched(state))
                g_padTouchedAt[pad] = now;
            const uint16_t pressed = buttons & ~last[pad];
            last[pad] = buttons;
            FollowMenu(pad, pressed, now, seat0, seat1);
            if ((pressed & Button::A) != 0 && inLevel && idle && story &&
                MayJoin(pad, seat0, seat1, g_extra[0].pad, g_extra[1].pad))
            {
                const int e = FreeExtra(g_extra[0].pad >= 0, g_extra[1].pad >= 0);
                if (e >= 0)
                {
                    g_extra[e].pad = pad;
                    g_extra[e].joinedAt = g_extra[e].askAt = now;
                    fprintf(
                        stderr, "[players] controller %d joins as Player %d: waiting for a figure\n", pad + 1, e + 3);
                    g_extra[e].askAgain = true;
                }
            }
            for (int e = 0; e < 2; e++)
            {
                Extra& x = g_extra[e];
                if (x.pad != pad || x.entry != 0)
                    continue;
                if (g_screenFor.load(std::memory_order_relaxed) == e)
                {
                    // Their portal screen's "Unjoin Game" (X), or B: it listens to Player 2's controller.
                    if ((pressed & (Button::X | Button::B)) != 0 && mm != 0 && W(mm + 0x20) == 5)
                    {
                        PPCContext u = ctx;
                        u.r3.u64 = mm;
                        CallGuest(u, game::ScreenUnjoin);
                        // It keeps the player who left (+0x21C) to ask them back next: Player 2 here, still playing.
                        if (W(mm + 0x21C) == 1)
                            g_memory.Write<uint32_t>(mm + 0x21C, ~0u);
                    }
                }
                else if ((pressed & Button::B) != 0)
                    Quit(ctx, e, "B before a figure");
                else if ((pressed & Button::A) != 0 && now >= x.askAt)
                    x.askAt = now + 0.3; // long enough for the Toy Box to see the prompt go and come back
            }
        }
        // The game's own portal screen asks for their figure, at a join and when it was lifted.
        for (int e = 0; e < 2; e++)
            if (g_extra[e].askAgain && idle && inLevel && story && mm != 0 &&
                g_screenFor.load(std::memory_order_relaxed) < 0)
            {
                g_extra[e].askAgain = false;
                g_extra[e].joinedAt = now;
                g_screenFor.store(e, std::memory_order_relaxed);
                PPCContext q = ctx;
                q.r3.u64 = mm;
                q.r4.u64 = 0;
                q.r5.u64 = 1;
                CallGuest(q, game::PlayersMagicMomentAsk);
            }
        // The portal screen for Player 3 or 4 is over: without a figure, the join is.
        static bool screenOpen = false;
        if (const int e = g_screenFor.load(std::memory_order_relaxed); e >= 0 && !idle)
            screenOpen = true;
        else if (e >= 0 && screenOpen)
        {
            screenOpen = false;
            g_screenFor.store(-1, std::memory_order_relaxed);
            if (g_extra[e].pad >= 0 && g_extra[e].entry == 0)
                Quit(ctx, e, "portal screen closed");
        }
        if (g_portalStatus != 0 && inLevel && story && JoinWaiting() &&
            g_screenFor.load(std::memory_order_relaxed) < 0 && Settled(now, g_tagChangedAt))
            Claim(ctx, g_portalStatus);
        for (int e = 0; e < 2; e++)
        {
            Extra& x = g_extra[e];
            if (x.pad >= 0 && x.entry == 0 && now - x.joinedAt > JoinWait &&
                g_screenFor.load(std::memory_order_relaxed) != e)
                Quit(ctx, e, "no figure");
            if (!x.spawnDue || !inLevel || !story)
                continue;
            x.spawnDue = false;
            SpawnByPlayerOne(ctx, e);
            if (x.hero != 0) // no portal screen to show it
            {
                PPCContext h = ctx;
                h.r3.u64 = x.hero;
                h.r4.u64 = 1;
                CallGuest(h, game::PlayersShowHero);
            }
        }
        // Out of health (the game's test for Players 1 and 2, `sub_829C2888`): after its fall, they pick another figure.
        for (int e = 0; e < 2; e++)
        {
            Extra& x = g_extra[e];
            const bool down = x.hero != 0 && W(x.hero + 0x10C) == x.handle && inLevel && story &&
                              g_memory.Read<uint8_t>(x.hero + 0x2A1) == 0 && int32_t(W(x.hero + 0x324)) <= 0;
            if (!down)
                x.downAt = 0;
            else if (x.downAt == 0)
            {
                x.downAt = now;
                fprintf(stderr, "[players] Player %d's Skylander is out of health\n", e + 3);
            }
            else if (now - x.downAt > sfplayers::DownFor && idle)
                AskAgain(ctx, e);
        }
        RingPlaces(ctx);
        if (inLevel && idle && story)
            WearHats(ctx, now);
        if (inLevel && idle && story)
        {
            CheckLanding(ctx, now);
            HoldNear(ctx);
        }
        ShowPanels(ctx, inLevel && story, inLevel && idle && story, seat0, seat1);
        int waiting = 0;
        for (int e = 1; e >= 0; e--)
            if (g_extra[e].pad >= 0 && g_extra[e].entry == 0 && now >= g_extra[e].askAt && inLevel && story &&
                g_screenFor.load(std::memory_order_relaxed) < 0)
                waiting = e + 3;
        g_waitingPlayer.store(waiting, std::memory_order_relaxed);
        Seat(seat0, seat1);
        // A menu opening another (the Skylander screen's Upgrades) closes a moment in between: still theirs.
        static double closedSince = 0;
        if (juicemenu::MenuOpen())
            closedSince = 0;
        else if (closedSince == 0)
            closedSince = now;
        if (g_menuOwner >= 0 && closedSince != 0 && now - closedSince > sfplayers::MenuGap && now - g_menuAsked > 1.5)
            g_menuOwner = -1;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_Poll));
PPC_FUNC(GAME_HOOK(Players_Poll))
{
    GAME_IMP(Players_Poll)(ctx, base);
    if (sfplayers::FourPlayers())
        Step(ctx);
}

// Players 3 and 4's controller records.
PPC_FUNC_IMPL(GAME_IMP(Players_Pad));
PPC_FUNC(GAME_HOOK(Players_Pad))
{
    ctx.r4.u64 = ScreenPlayer(ctx.r4.u32, uint32_t(ctx.lr));
    const int e = ExtraOfPlayer(ctx.r4.u32);
    if (e >= 0 && g_extra[e].pad >= 0)
    {
        ctx.r3.u64 = ctx.r3.u32 + 0x30 + 0x2D8 * uint32_t(g_extra[e].pad);
        return;
    }
    GAME_IMP(Players_Pad)(ctx, base);
}

// Players 3 and 4's heroes.
// Players 3 and 4's HUD copies read their own player: their player behaviours' player (+8) is set to 2 or 3.
PPC_FUNC_IMPL(GAME_IMP(Players_HudElement));
PPC_FUNC(GAME_HOOK(Players_HudElement))
{
    const uint32_t huds[2] = { g_hudProject[0].load(std::memory_order_relaxed),
        g_hudProject[1].load(std::memory_order_relaxed) };
    const uint32_t joins[2] = { g_joinProject[0].load(std::memory_order_relaxed),
        g_joinProject[1].load(std::memory_order_relaxed) };
    const uint32_t element = ctx.r3.u32,
                   project = (huds[0] | huds[1] | joins[0] | joins[1]) != 0 ? W(element + 0x14) : 0;
    const uint32_t behavior = project != 0 ? W(element + 0xA4) : 0;
    if (behavior != 0 && (project == joins[0] || project == joins[1]) && W(behavior) == game::JoinBehavior)
    {
        // The project holds Player 1's prompt (bottom left, never drawn: Player 1 always plays) and Player 2's (+0x18:
        // the player), each shown by the game while its seat is free; the copies show Player 2's, Player 3's moved to
        // Player 1's side. A prompt's "seat taken" flag (+0x20) keeps it from closing the project while two players play
        // and from joining its seat on a press; the copy's prompt loops its blink (+0xC) from here, the other is hidden.
        static uint32_t looped[2] = {};
        const uint32_t j = project == joins[0] ? 0 : 1;
        g_memory.Write<uint8_t>(behavior + 0x20, 1);
        if (W(behavior + 0x18) != 1)
            SetF(element + 0xA0, 0);
        else if (looped[j] != behavior)
        {
            looped[j] = behavior;
            g_memory.Write<uint32_t>(behavior + 0x1C, 0);
            PPCContext a = ctx;
            a.r3.u64 = behavior;
            a.r4.u64 = W(behavior + 0xC);
            a.r5.u64 = element;
            a.r6.u64 = 1;
            CallGuest(a, game::JuiceAnimate);
        }
    }
    const int e = project == 0 ? -1 : project == huds[0] ? 0 : project == huds[1] ? 1 : -1;
    if (e < 0)
    {
        GAME_IMP(Players_HudElement)(ctx, base);
        return;
    }
    const int outer = t_hudFor;
    t_hudFor = e;
    GAME_IMP(Players_HudElement)(ctx, base);
    t_hudFor = outer;
    // After the call: a behaviour's start keeps its player only when it is 0 or 1.
    if (behavior != 0 && W(behavior + 8) != uint32_t(2 + e) &&
        std::ranges::find(game::HudPlayerBehaviors, W(behavior)) != std::end(game::HudPlayerBehaviors))
        g_memory.Write<uint32_t>(behavior + 8, uint32_t(2 + e));
}

PPC_FUNC_IMPL(GAME_IMP(Players_HeroesOf));
PPC_FUNC(GAME_HOOK(Players_HeroesOf))
{
    const uint32_t list = ctx.r4.u32, player = ctx.r5.u32;
    const int e = ExtraOfPlayer(player);
    GAME_IMP(Players_HeroesOf)(ctx, base);
    if (e >= 0 && g_extra[e].handle != 0 && (W(list + 8) == 0 || player < 2))
    {
        g_memory.Write<uint32_t>(list, g_extra[e].handle);
        g_memory.Write<uint32_t>(list + 8, 1u);
    }
}

// A seat's controller: Players 3 and 4's for seats 2 and 3 (Seat).
PPC_FUNC_IMPL(GAME_IMP(Players_PadOfSeat));
PPC_FUNC(GAME_HOOK(Players_PadOfSeat))
{
    const int e = ExtraOfPlayer(ctx.r4.u32);
    if (e >= 0 && sfplayers::FourPlayers() && Playing(e))
    {
        ctx.r3.u64 = uint32_t(g_extra[e].pad);
        return;
    }
    GAME_IMP(Players_PadOfSeat)(ctx, base);
}

// The controller of the seat a menu belongs to (the seats' +0x28): the pause menu opened by Player 3 or 4 is theirs.
PPC_FUNC_IMPL(GAME_IMP(Players_PadOfMenuSeat));
PPC_FUNC(GAME_HOOK(Players_PadOfMenuSeat))
{
    const int e = ExtraOfPlayer(W(ctx.r3.u32 + 0x28));
    if (e >= 0 && sfplayers::FourPlayers() && Playing(e))
    {
        ctx.r3.u64 = uint32_t(g_extra[e].pad);
        return;
    }
    GAME_IMP(Players_PadOfMenuSeat)(ctx, base);
}

// A menu Player 3 or 4 opened answers to them: its controller 1 and its own seat stand for their seat and controller.
PPC_FUNC_IMPL(GAME_IMP(Players_MenuSeat));
PPC_FUNC(GAME_HOOK(Players_MenuSeat))
{
    const uint32_t code = ctx.r3.u32;
    const uint32_t lr = uint32_t(ctx.lr);
    GAME_IMP(Players_MenuSeat)(ctx, base);
    // The portal screen's "Unjoin Game" pressed: run for Player 3 or 4, the screen is theirs, not Player 2's.
    if (const int e = g_screenFor.load(std::memory_order_relaxed); e >= 0 && lr == game::ScreenUnjoinPress)
    {
        ctx.r3.u64 = code == uint32_t(g_extra[e].pad + 1) ? 1u : ctx.r3.u32 == 1 ? ~0u : ctx.r3.u32;
        return;
    }
    if ((code == 1 || code == MenuSeatCode) && g_menuOwner >= 0 && Playing(g_menuOwner))
        ctx.r3.u64 = uint32_t(2 + g_menuOwner);
}

PPC_FUNC_IMPL(GAME_IMP(Players_MenuPad));
PPC_FUNC(GAME_HOOK(Players_MenuPad))
{
    const uint32_t code = ctx.r3.u32;
    GAME_IMP(Players_MenuPad)(ctx, base);
    if ((code == 1 || code == MenuSeatCode) && g_menuOwner >= 0 && Playing(g_menuOwner))
        ctx.r3.u64 = uint32_t(g_extra[g_menuOwner].pad);
}

// Players 3 and 4's figures: the part of the figure's update the game keeps for players 0..1 (from 0x82AA68E4), the
// same steps for players 2 and 3, whose counters are their own blocks (Spawn). It loads the figure's experience and
// gold into the counters and moves the figure to its save states.
PPC_FUNC_IMPL(GAME_IMP(Players_ToyUpdate));
PPC_FUNC(GAME_HOOK(Players_ToyUpdate))
{
    const uint32_t toy = ctx.r3.u32;
    const PPCContext in = ctx;
    GAME_IMP(Players_ToyUpdate)(ctx, base);
    const int e = ExtraOfPlayer(W(toy + 0x618));
    if (e < 0 || !sfplayers::FourPlayers() || !Playing(e))
        return;
    auto byte = [&](uint32_t o) { return g_memory.Read<uint8_t>(toy + o); };
    auto set = [&](uint32_t o, uint8_t v) { g_memory.Write<uint8_t>(toy + o, v); };
    auto step = [&](uint32_t fn) {
        PPCContext c = in;
        c.r3.u64 = toy;
        CallGuest(c, fn);
    };
    const uint32_t player = W(toy + 0x618);
    if (player != W(toy + 0x34))
    {
        set(0x31, 0);
        set(0x611, 0);
    }
    if (player != W(toy + 0x70))
    {
        set(0x6D, 0);
        set(0x611, 0);
    }
    if (byte(0x30) != 0 && byte(0x31) == 0)
        step(game::ToyLoadStats);
    if (byte(0x6C) != 0 && byte(0x6D) == 0)
        step(game::ToyLoadMore);
    if (byte(0x74) != 0 && byte(0x75) == 0)
        step(game::ToyLoadRest);
    if (W(toy + 0x78) == 0x11)
    {
        g_memory.Write<uint32_t>(toy + 0x620, 0u);
        // A request flag picks the next state: 0x612 -> 0xD, 0x613 -> 0xF, 0x615 -> 0x10, 0x614 -> 2.
        constexpr struct
        {
            uint32_t flag, state;
            bool busy;
        } Requests[] = { { 0x612, 0xD, true }, { 0x613, 0xF, true }, { 0x615, 0x10, true }, { 0x614, 2, false } };
        bool requested = false;
        for (const auto& r : Requests)
            if (!requested && byte(r.flag) != 0)
            {
                requested = true;
                g_memory.Write<uint32_t>(toy + 0x78, r.state);
                set(r.flag, 0);
                if (r.busy)
                    set(0x64D, 1);
            }
        if (!requested && byte(0x611) != 0)
            step(game::ToySave);
    }
    const uint32_t state = W(toy + 0x78);
    if (state != 0xC && state != 0xD && state != 0xF && state != 0x10)
        set(0x64D, 0);
}

// Experience, gold and healing taken in: the game gives each to every living hero of Players 1 and 2; Players 3 and 4,
// alive, get it with the first of them.
namespace
{
    // The game's own test: a hero whose +0x2A1 is set, or with health left.
    bool Alive(uint32_t hero) { return g_memory.Read<uint8_t>(hero + 0x2A1) != 0 || int32_t(W(hero + 0x324)) > 0; }

    // The player who gets a share first: Player 1, or Player 2 while Player 1 is down.
    uint32_t FirstShared(const PPCContext& ctx)
    {
        PPCContext h = ctx;
        h.r3.u64 = game::PlayersSystem;
        h.r4.u64 = 0;
        CallGuest(h, game::PlayersHeroOf);
        return h.r3.u32 != 0 && Alive(h.r3.u32) ? 0 : 1;
    }

    // Runs the share again for each living extra player: as their player (r5), or with their hero (r3).
    template <typename Imp>
    void ShareWithExtras(const PPCContext& in, uint8_t* base, bool asHero, Imp imp)
    {
        for (int e = 0; e < 2; e++)
        {
            const Extra& x = g_extra[e];
            if (x.hero == 0 || W(x.hero + 0x10C) != x.handle || !Alive(x.hero))
                continue;
            PPCContext c = in;
            if (asHero)
                c.r3.u64 = x.hero;
            else
                c.r5.u64 = uint32_t(2 + e);
            imp(c, base);
        }
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_StatAdd));
PPC_FUNC(GAME_HOOK(Players_StatAdd))
{
    const PPCContext in = ctx;
    GAME_IMP(Players_StatAdd)(ctx, base);
    if (uint32_t(in.lr) == game::OrbsAward && in.r4.u32 == game::ExperienceStat && sfplayers::FourPlayers() &&
        in.r5.u32 == FirstShared(in))
        ShareWithExtras(in, base, false, GAME_IMP(Players_StatAdd));
}

PPC_FUNC_IMPL(GAME_IMP(Players_StatAddCapped));
PPC_FUNC(GAME_HOOK(Players_StatAddCapped))
{
    const PPCContext in = ctx;
    GAME_IMP(Players_StatAddCapped)(ctx, base);
    if (uint32_t(in.lr) == game::PickupGold && in.r4.u32 == game::GoldStat && sfplayers::FourPlayers() &&
        in.r5.u32 == FirstShared(in))
        ShareWithExtras(in, base, false, GAME_IMP(Players_StatAddCapped));
}

PPC_FUNC_IMPL(GAME_IMP(Players_Heal));
PPC_FUNC(GAME_HOOK(Players_Heal))
{
    const PPCContext in = ctx;
    GAME_IMP(Players_Heal)(ctx, base);
    if (uint32_t(in.lr) == game::PickupHeal && sfplayers::FourPlayers() && W(in.r3.u32 + 0x408) == FirstShared(in))
        ShareWithExtras(in, base, true, GAME_IMP(Players_Heal));
}

// Interaction (talking to a character, a lever, a door's key) checks Players 1 and 2 only. When neither is in range, the
// range check runs again with Players 3 and 4's heroes in their place (Players_AllHeroes); the component's flags then
// stand for Players 3 and 4, and the checks that read them run with the same pair.
namespace
{
    thread_local bool g_otherPair = false;
    std::mutex g_pairMutex;
    std::array<uint32_t, 64> g_otherPairComponents{}; // components whose flags are Players 3 and 4's

    bool OtherPair(uint32_t component)
    {
        std::lock_guard lock(g_pairMutex);
        return std::find(g_otherPairComponents.begin(), g_otherPairComponents.end(), component) !=
               g_otherPairComponents.end();
    }

    void NoteOtherPair(uint32_t component, bool other)
    {
        std::lock_guard lock(g_pairMutex);
        auto it = std::find(g_otherPairComponents.begin(), g_otherPairComponents.end(), component);
        if (!other && it != g_otherPairComponents.end())
            *it = 0;
        if (other && it == g_otherPairComponents.end())
        {
            it = std::find(g_otherPairComponents.begin(), g_otherPairComponents.end(), 0u);
            *(it != g_otherPairComponents.end() ? it : g_otherPairComponents.begin()) = component;
        }
    }

    // The flags (+0x51, a byte per hero) each pair got at a component's last range check, 0 when out of range.
    struct PairFlags
    {
        uint32_t component = 0;
        uint16_t flags[2] = {};
    };
    std::array<PairFlags, 64> g_pairFlags{};
    size_t g_pairFlagsNext = 0;
    void NoteFlags(uint32_t component, uint16_t ones, uint16_t extras)
    {
        std::lock_guard lock(g_pairMutex);
        auto it = std::find_if(
            g_pairFlags.begin(), g_pairFlags.end(), [&](const PairFlags& p) { return p.component == component; });
        if (it == g_pairFlags.end())
        {
            it = g_pairFlags.begin() + g_pairFlagsNext;
            g_pairFlagsNext = (g_pairFlagsNext + 1) % g_pairFlags.size();
        }
        *it = { component, { ones, extras } };
    }
    uint16_t FlagsOf(uint32_t component, bool other)
    {
        std::lock_guard lock(g_pairMutex);
        for (const PairFlags& p : g_pairFlags)
            if (p.component == component)
                return p.flags[other ? 1 : 0];
        return 0;
    }

    bool AnyExtraHero()
    {
        for (const Extra& x : g_extra)
            if (x.hero != 0 && W(x.hero + 0x10C) == x.handle)
                return true;
        return false;
    }

    template <typename Original>
    void WithPair(PPCContext& ctx, uint8_t* base, bool other, Original original)
    {
        g_otherPair = other;
        original(ctx, base);
        g_otherPair = false;
    }

    // A check of a component (r3) by the pair its range check chose, then, when that fails, by the other pair in range
    // with the flags it got: an elemental gate refuses Players 1 and 2 near it but takes Player 3 of its element.
    template <typename Original>
    void EitherPair(PPCContext& ctx, uint8_t* base, Original original)
    {
        const uint32_t component = ctx.r3.u32;
        const bool other = OtherPair(component);
        const PPCContext in = ctx;
        WithPair(ctx, base, other, original);
        const uint16_t alt = ctx.r3.u8 == 0 && sfplayers::FourPlayers() ? FlagsOf(component, !other) : 0;
        if (alt == 0)
            return;
        const uint16_t kept = g_memory.Read<uint16_t>(component + 0x51);
        g_memory.Write<uint16_t>(component + 0x51, alt);
        PPCContext again = in;
        WithPair(again, base, !other, original);
        g_memory.Write<uint16_t>(component + 0x51, kept);
        if (again.r3.u8 != 0)
            ctx = again;
    }
}

PPC_FUNC_IMPL(GAME_IMP(Players_AllHeroes));
PPC_FUNC(GAME_HOOK(Players_AllHeroes))
{
    if (!g_otherPair)
    {
        GAME_IMP(Players_AllHeroes)(ctx, base);
        return;
    }
    for (int e = 0; e < 2; e++)
    {
        const Extra& x = g_extra[e];
        const bool wanted = ctx.r5.s32 == -1 || ctx.r5.s32 == 2 + e;
        g_memory.Write<uint32_t>(
            ctx.r4.u32 + 4 * e, wanted && x.hero != 0 && W(x.hero + 0x10C) == x.handle ? x.hero : 0u);
    }
    ctx.r3.u64 = 1;
}

// Pickups go to the nearest of Players 1 and 2 only: the scan runs again with Players 3 and 4's heroes in their place.
// What one of them picks up then takes effect as for Players 1 and 2 (the list the effect shares out), the hero it flies
// to being theirs.
PPC_FUNC_IMPL(GAME_IMP(Players_PickupScan));
PPC_FUNC(GAME_HOOK(Players_PickupScan))
{
    const PPCContext in = ctx;
    GAME_IMP(Players_PickupScan)(ctx, base);
    if (!sfplayers::FourPlayers() || g_otherPair || !AnyExtraHero())
        return;
    PPCContext again = in;
    WithPair(again, base, true, GAME_IMP(Players_PickupScan));
}

PPC_FUNC_IMPL(GAME_IMP(Players_PickupEffect));
PPC_FUNC(GAME_HOOK(Players_PickupEffect))
{
    if (!g_otherPair)
    {
        GAME_IMP(Players_PickupEffect)(ctx, base);
        return;
    }
    static uint32_t heroes = 0;
    if (heroes == 0)
        heroes = PhysicalAlloc(16, 16, 0xA0000000u);
    g_otherPair = false;
    PPCContext list = ctx;
    list.r3.u64 = game::PlayersSystem;
    list.r4.u64 = heroes;
    list.r5.u64 = uint32_t(-1);
    CallGuest(list, game::PlayersAllHeroes);
    for (uint32_t i = 0; i < 2; i++) // as the scan's own list: a hero that can pick up (+880)
        if (const uint32_t h = W(heroes + 4 * i); h != 0 && g_memory.Read<uint8_t>(h + 880) == 0)
            g_memory.Write<uint32_t>(heroes + 4 * i, 0u);
    ctx.r8.u64 = heroes;
    GAME_IMP(Players_PickupEffect)(ctx, base);
    g_otherPair = true;
}

PPC_FUNC_IMPL(GAME_IMP(Players_InteractRange));
PPC_FUNC(GAME_HOOK(Players_InteractRange))
{
    const uint32_t component = ctx.r3.u32;
    const PPCContext in = ctx;
    GAME_IMP(Players_InteractRange)(ctx, base);
    if (!sfplayers::FourPlayers() || !AnyExtraHero())
    {
        NoteOtherPair(component, false);
        return;
    }
    const bool ones = ctx.r3.u8 != 0;
    const uint16_t onesFlags = ones ? g_memory.Read<uint16_t>(component + 0x51) : 0;
    const float onesNear = F(component + 48); // the nearest hero's distance, squared
    PPCContext t = in;
    WithPair(t, base, true, GAME_IMP(Players_InteractRange));
    const bool extras = t.r3.u8 != 0;
    const uint16_t extrasFlags = extras ? g_memory.Read<uint16_t>(component + 0x51) : 0;
    const bool other = extras && (!ones || F(component + 48) < onesNear);
    if (other)
        ctx = t;
    else
    {
        ctx = in;
        GAME_IMP(Players_InteractRange)(ctx, base); // Players 1 and 2's flags and nearest hero back
    }
    NoteOtherPair(component, other);
    NoteFlags(component, onesFlags, extrasFlags);
}

PPC_FUNC_IMPL(GAME_IMP(Players_InteractCan));
PPC_FUNC(GAME_HOOK(Players_InteractCan)) { EitherPair(ctx, base, GAME_IMP(Players_InteractCan)); }

PPC_FUNC_IMPL(GAME_IMP(Players_InteractPress));
PPC_FUNC(GAME_HOOK(Players_InteractPress)) { EitherPair(ctx, base, GAME_IMP(Players_InteractPress)); }

// An interaction held or mashed checks Players 1 and 2's held buttons only: Players 3 and 4's count too, by the same
// test (the button's bit, or the left shoulder's for button 7).
PPC_FUNC_IMPL(GAME_IMP(Players_InteractHeld));
PPC_FUNC(GAME_HOOK(Players_InteractHeld))
{
    const uint32_t component = ctx.r3.u32;
    GAME_IMP(Players_InteractHeld)(ctx, base);
    if (ctx.r3.u8 != 0 || !sfplayers::FourPlayers())
        return;
    const uint32_t button = W(W(component + 12) + 84);
    for (const Extra& x : g_extra)
    {
        if (x.hero == 0 || W(x.hero + 0x10C) != x.handle)
            continue;
        const uint32_t input = W(x.hero + 0x45C), state = input != 0 ? W(input + 12) : 0;
        const uint32_t held = state != 0 ? W(state + 12) : 0;
        if ((held & (1u << (button & 31))) != 0 || ((held & 0x800) != 0 && button == 7))
        {
            ctx.r3.u64 = 1;
            return;
        }
    }
}

// The spawn stores a hero's handle by slot: Players 3 and 4's are kept here.
PPC_FUNC_IMPL(GAME_IMP(Players_StoreHandle));
PPC_FUNC(GAME_HOOK(Players_StoreHandle))
{
    const int e = ExtraOfPlayer(ctx.r5.u32);
    if (e >= 0)
    {
        g_extra[e].handle = W(ctx.r4.u32);
        return;
    }
    GAME_IMP(Players_StoreHandle)(ctx, base);
}

// The level change drops the players' heroes (lr PlayersTransitionDrop, players 0 then 1): Players 3 and 4's go just
// before player 1's own drop, so the game's drop has the last word on player 1's state.
PPC_FUNC_IMPL(GAME_IMP(Players_SetCharacter));
PPC_FUNC(GAME_HOOK(Players_SetCharacter))
{
    ctx.r5.u64 = ScreenPlayer(ctx.r5.u32, uint32_t(ctx.lr));
    if (sfplayers::FourPlayers() && !g_dropping && uint32_t(ctx.lr) == game::PlayersTransitionDrop && ctx.r5.u32 == 1)
    {
        PPCContext saved = ctx;
        for (int e = 0; e < 2; e++)
            if (Playing(e))
            {
                Drop(saved, e);
                g_extra[e].spawnDue = false;
            }
    }
    if (sfplayers::FourPlayers() && !g_dropping && (ctx.r5.u32 == 2 || ctx.r5.u32 == 3))
    {
        // The portal screen brings Player 3 or 4 in: the game's own set-character takes players 0 and 1 only.
        const int e = int(ctx.r5.u32) - 2;
        Extra& x = g_extra[e];
        const std::string name = ctx.r4.u32 != 0 ? GuestString(ctx.r4.u32, 63) : std::string();
        if (Playing(e))
            Drop(ctx, e);
        if (!name.empty() && x.pad >= 0 && g_portalStatus != 0)
        {
            const uint32_t list = W(g_portalStatus + 0xC), n = W(list + 8), items = W(list + 0x14);
            for (uint32_t i = 0; i < n && x.entry == 0; i++)
            {
                const uint32_t it = W(items + 4 * i);
                if (it != 0 && W(it + 0x14) == ctx.r5.u32)
                {
                    x.entry = it;
                    x.name = GuestString(W(it + 8), 63);
                    x.shown = SwapperShown(it);
                }
            }
            if (x.entry != 0)
                SpawnByPlayerOne(ctx, e);
        }
        return;
    }
    GAME_IMP(Players_SetCharacter)(ctx, base);
}

// The portal screen's calls that pass its player on: Player 2's index becomes Player 3's or 4's while it runs for them.
#define SF_SCREEN_CALL(name, reg)                                                                                      \
    PPC_FUNC_IMPL(GAME_IMP(name));                                                                                     \
    PPC_FUNC(GAME_HOOK(name))                                                                                          \
    {                                                                                                                  \
        ctx.reg.u64 = ScreenPlayer(ctx.reg.u32, uint32_t(ctx.lr));                                                     \
        GAME_IMP(name)(ctx, base);                                                                                     \
    }
// The portal screen run for Player 3 or 4 asks for their hero.
SF_SCREEN_CALL(Players_HeroOf, r4)

// A level starts: after Players 1 and 2, Players 3 and 4 spawn at the level's start.
PPC_FUNC_IMPL(GAME_IMP(Players_LevelStart));
PPC_FUNC(GAME_HOOK(Players_LevelStart))
{
    GAME_IMP(Players_LevelStart)(ctx, base);
    if (!sfplayers::FourPlayers())
        return;
    for (int e = 0; e < 2; e++)
        if (g_extra[e].entry != 0 && !g_extra[e].name.empty() && g_extra[e].handle == 0)
            g_extra[e].spawnDue = true; // the step spawns it, by Player 1, off the loading thread
}

PPC_FUNC_IMPL(GAME_IMP(Players_Name));
PPC_FUNC(GAME_HOOK(Players_Name))
{
    const int e = ExtraOfPlayer(ctx.r4.u32);
    if (e >= 0 && !g_extra[e].name.empty())
    {
        ctx.r3.u64 = NameWord(ctx, g_extra[e]);
        return;
    }
    GAME_IMP(Players_Name)(ctx, base);
}

// The game loads a character only for a player's name (sys +8/+C): Players 3 and 4's, and any part of theirs while
// it loads (a swapper's halves).
PPC_FUNC_IMPL(GAME_IMP(Players_IsPlayersCharacter));
PPC_FUNC(GAME_HOOK(Players_IsPlayersCharacter))
{
    const uint32_t name = ctx.r4.u32;
    GAME_IMP(Players_IsPlayersCharacter)(ctx, base);
    if ((ctx.r3.u32 & 0xFF) != 0 || !sfplayers::FourPlayers())
        return;
    if (g_forcing >= 0)
    {
        ctx.r3.u64 = 1;
        return;
    }
    const std::string n = GuestString(name);
    for (const Extra& x : g_extra)
        if (!x.name.empty() && SameName(n, x.name))
            ctx.r3.u64 = 1;
}

// The drop as player 1 leaves player 1's own per-player state alone.
PPC_FUNC_IMPL(GAME_IMP(Players_ResourceReset));
PPC_FUNC(GAME_HOOK(Players_ResourceReset))
{
    if (g_dropping && ctx.r4.u32 == 1)
        return;
    GAME_IMP(Players_ResourceReset)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Players_TagAdd));
PPC_FUNC(GAME_HOOK(Players_TagAdd))
{
    if (!sfplayers::FourPlayers())
    {
        GAME_IMP(Players_TagAdd)(ctx, base);
        return;
    }
    PPCContext saved = ctx;
    const Hidden h = Hide(ctx.r3.u32, false, JoinWaiting());
    const HiddenTags tags = HideTags(ctx.r3.u32, h); // the tag's entry may be made by pairing halves
    GAME_IMP(Players_TagAdd)(ctx, base);
    RestoreTags(tags);
    Append(saved, h);
    g_portalStatus = saved.r3.u32;
    g_tagChangedAt = Now();
}

PPC_FUNC_IMPL(GAME_IMP(Players_HalfPair));
PPC_FUNC(GAME_HOOK(Players_HalfPair))
{
    if (!sfplayers::FourPlayers())
    {
        GAME_IMP(Players_HalfPair)(ctx, base);
        return;
    }
    PPCContext saved = ctx;
    const Hidden h = Hide(ctx.r3.u32, false, JoinWaiting());
    const HiddenTags tags = HideTags(ctx.r3.u32, h);
    GAME_IMP(Players_HalfPair)(ctx, base);
    RestoreTags(tags);
    Append(saved, h);
}

// A lifted figure: its player is asked for one again.
PPC_FUNC_IMPL(GAME_IMP(Players_TagRemove));
PPC_FUNC(GAME_HOOK(Players_TagRemove))
{
    PPCContext saved = ctx;
    GAME_IMP(Players_TagRemove)(ctx, base);
    if (!sfplayers::FourPlayers())
        return;
    g_tagChangedAt = Now();
    for (int e = 0; e < 2; e++)
        if (g_extra[e].entry != 0 && !InList(saved.r3.u32, g_extra[e].entry))
        {
            AskAgain(saved, e);
            fprintf(stderr, "[players] Player %d's figure lifted: asked again\n", e + 3);
        }
}

PPC_FUNC_IMPL(GAME_IMP(Players_ToyRoom));
PPC_FUNC(GAME_HOOK(Players_ToyRoom))
{
    ctx.r4.u64 = ScreenPlayer(ctx.r4.u32, uint32_t(ctx.lr));
    const Hidden h = sfplayers::FourPlayers() ? Hide(ctx.r3.u32, true) : Hidden{};
    GAME_IMP(Players_ToyRoom)(ctx, base);
    Restore(h);
}

PPC_FUNC_IMPL(GAME_IMP(Players_ToyCount));
PPC_FUNC(GAME_HOOK(Players_ToyCount))
{
    const Hidden h = sfplayers::FourPlayers() ? Hide(ctx.r3.u32, true) : Hidden{};
    if (sfplayers::FourPlayers() && JoinWaiting())
        ctx.r4.u64 = ctx.r4.u32 + 1; // the joining player's figure, not yet theirs
    GAME_IMP(Players_ToyCount)(ctx, base);
    Restore(h);
}

// While an extra player's slot is swapped in, the slot ids name its spare heaps.
PPC_FUNC_IMPL(GAME_IMP(Players_HeapOfId));
PPC_FUNC(GAME_HOOK(Players_HeapOfId))
{
    ctx.r3.u64 = ToSpare(ctx.r3.u32);
    GAME_IMP(Players_HeapOfId)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_HeapById));
PPC_FUNC(GAME_HOOK(Players_HeapById))
{
    ctx.r5.u64 = ToSpare(ctx.r5.u32);
    GAME_IMP(Players_HeapById)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_ActorHeap));
PPC_FUNC(GAME_HOOK(Players_ActorHeap))
{
    ctx.r4.u64 = ToSpare(ctx.r4.u32);
    GAME_IMP(Players_ActorHeap)(ctx, base);
}
// Only the registrations' own inserts: the name map re-inserts its entries through the same function.
PPC_FUNC_IMPL(GAME_IMP(Players_TableInsert));
PPC_FUNC(GAME_HOOK(Players_TableInsert))
{
    if (g_inside >= 0 && (uint32_t(ctx.lr) == game::PlayersInsertHero || uint32_t(ctx.lr) == game::PlayersInsertHalf))
        g_memory.Write<uint32_t>(ctx.r5.u32, ToSpare(W(ctx.r5.u32)));
    GAME_IMP(Players_TableInsert)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_CharacterId));
PPC_FUNC(GAME_HOOK(Players_CharacterId))
{
    GAME_IMP(Players_CharacterId)(ctx, base);
    if (g_inside >= 0 && SpareOwner(ctx.r3.u32) == g_inside)
        ctx.r3.u64 = SlotIdOf(ctx.r3.u32);
}

PPC_FUNC_IMPL(GAME_IMP(Players_RegisterHero));
PPC_FUNC(GAME_HOOK(Players_RegisterHero))
{
    const int e = g_forcing;
    if (e < 0)
    {
        GAME_IMP(Players_RegisterHero)(ctx, base);
        return;
    }
    const uint32_t manager = ctx.r3.u32;
    Enter(manager, e);
    GAME_IMP(Players_RegisterHero)(ctx, base);
    Leave(manager, e);
    g_slots[e].refs++;
}
PPC_FUNC_IMPL(GAME_IMP(Players_RegisterHalf));
PPC_FUNC(GAME_HOOK(Players_RegisterHalf))
{
    const int e = g_forcing;
    if (e < 0)
    {
        GAME_IMP(Players_RegisterHalf)(ctx, base);
        return;
    }
    const uint32_t manager = ctx.r3.u32;
    Enter(manager, e);
    GAME_IMP(Players_RegisterHalf)(ctx, base);
    Leave(manager, e);
    g_slots[e].refs++;
}
PPC_FUNC_IMPL(GAME_IMP(Players_ReleaseHero));
PPC_FUNC(GAME_HOOK(Players_ReleaseHero))
{
    const int e = InUse(CharacterId(ctx, ctx.r3.u32, ctx.r4.u32, 0));
    if (e < 0)
    {
        GAME_IMP(Players_ReleaseHero)(ctx, base);
        return;
    }
    const uint32_t manager = ctx.r3.u32;
    Enter(manager, e);
    GAME_IMP(Players_ReleaseHero)(ctx, base);
    Leave(manager, e);
    g_slots[e].refs--;
}
PPC_FUNC_IMPL(GAME_IMP(Players_ReleaseHalf));
PPC_FUNC(GAME_HOOK(Players_ReleaseHalf))
{
    const int e = InUse(CharacterId(ctx, ctx.r3.u32, ctx.r4.u32, 1));
    if (e < 0)
    {
        GAME_IMP(Players_ReleaseHalf)(ctx, base);
        return;
    }
    const uint32_t manager = ctx.r3.u32;
    Enter(manager, e);
    GAME_IMP(Players_ReleaseHalf)(ctx, base);
    Leave(manager, e);
    g_slots[e].refs--;
}
// Its id range check skips a spare id's unload: the half would stay in the ref map and never load again.
PPC_FUNC_IMPL(GAME_IMP(Players_HalfUnload));
PPC_FUNC(GAME_HOOK(Players_HalfUnload))
{
    const PPCContext saved = ctx;
    GAME_IMP(Players_HalfUnload)(ctx, base);
    if (SpareOwner(saved.r4.u32) < 0 || !sfplayers::FourPlayers() || (ctx.r3.u32 & 0xFF) == 0)
        return;
    PPCContext c = saved;
    CallGuest(c, game::PlayersHeapManager);
    c.r4.u64 = saved.r4.u32;
    CallGuest(c, game::PlayersHeapFree);
    c = saved;
    CallGuest(c, game::PlayersRefs);
    c.r4.u64 = saved.r5.u32;
    c.r5.u64 = saved.r4.u32;
    c.r6.u64 = 1;
    CallGuest(c, game::PlayersUnload);
}
// Character checks by id range: a spare id answers as the slot id it stands for.
PPC_FUNC_IMPL(GAME_IMP(Players_HeroHeapCheck));
PPC_FUNC(GAME_HOOK(Players_HeroHeapCheck))
{
    if (InUse(ctx.r3.u32) >= 0)
        ctx.r3.u64 = SlotIdOf(ctx.r3.u32);
    GAME_IMP(Players_HeroHeapCheck)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_HeroHeapCheck2));
PPC_FUNC(GAME_HOOK(Players_HeroHeapCheck2))
{
    if (InUse(ctx.r3.u32) >= 0)
        ctx.r3.u64 = SlotIdOf(ctx.r3.u32);
    GAME_IMP(Players_HeroHeapCheck2)(ctx, base);
}
// Players 3 and 4's heroes live in heaps of their own: the game's player tests are given Player 2's heap ids instead.
PPC_FUNC_IMPL(GAME_IMP(Players_HeapIdOfPool));
PPC_FUNC(GAME_HOOK(Players_HeapIdOfPool))
{
    const uint32_t lr = uint32_t(ctx.lr);
    GAME_IMP(Players_HeapIdOfPool)(ctx, base);
    if (!sfplayers::FourPlayers() ||
        std::find(std::begin(game::PlayersHeapTestReturns), std::end(game::PlayersHeapTestReturns), lr) ==
            std::end(game::PlayersHeapTestReturns))
        return;
    const uint32_t id = ctx.r3.u32;
    if (id == HeroHeaps[0] || id == HeroHeaps[1])
        ctx.r3.u64 = PlayerTwoHeroHeap;
    else if (SpareOwner(id) >= 0)
        ctx.r3.u64 = SlotIdOf(id);
}
// An asset missed under a slot id is tried again in the extra players' heaps.
PPC_FUNC_IMPL(GAME_IMP(Players_FindAsset));
PPC_FUNC(GAME_HOOK(Players_FindAsset))
{
    const PPCContext saved = ctx;
    GAME_IMP(Players_FindAsset)(ctx, base);
    if (ctx.r3.u32 != 0 || (g_slots[0].refs == 0 && g_slots[1].refs == 0))
        return;
    const uint32_t key = saved.r4.u32;
    const std::string text = GuestString(key, 255);
    for (int e = 0; e < 2; e++)
    {
        if (g_slots[e].refs == 0)
            continue;
        const std::string other = SpareKey(text, e);
        if (other.empty() || other.size() != text.size())
            continue;
        WriteName(key, other);
        PPCContext again = saved;
        GAME_IMP(Players_FindAsset)(again, base);
        WriteName(key, text);
        if (again.r3.u32 != 0)
        {
            ctx.r3.u64 = again.r3.u32;
            return;
        }
    }
}

// Players 3 and 4's hero heaps, made with Player 2's description right after it.
namespace
{
    bool g_heroHeaps = false;
}
PPC_FUNC_IMPL(GAME_IMP(Players_PoolSizes));
PPC_FUNC(GAME_HOOK(Players_PoolSizes))
{
    GAME_IMP(Players_PoolSizes)(ctx, base);
    if (!sfplayers::FourPlayers())
        return;
    g_memory.Write<uint32_t>(game::PoolMainBytes, W(game::PoolMainBytes) + ExtraSoundBytes);
}

// Players 3 and 4's figures load into the physical pool too: four swappers and a fifth figure ran it out (the green
// out-of-memory screen). With four players it is made larger, from the console's memory the game leaves unused.
PPC_FUNC_IMPL(GAME_IMP(Players_PhysicalPool));
PPC_FUNC(GAME_HOOK(Players_PhysicalPool))
{
    if (sfplayers::FourPlayers())
        ctx.r4.u64 = ctx.r4.u32 + ExtraPoolBytes;
    GAME_IMP(Players_PhysicalPool)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Players_MakeHeap));
PPC_FUNC(GAME_HOOK(Players_MakeHeap))
{
    const uint32_t desc = ctx.r3.u32;
    // The descriptor is the game's: its size is put back once the heap is made.
    const uint32_t soundBytes = sfplayers::FourPlayers() && W(desc) == SoundHeap ? W(desc + 4) : 0;
    if (soundBytes != 0)
        g_memory.Write<uint32_t>(desc + 4, soundBytes + ExtraSoundBytes);
    PPCContext saved = ctx;
    GAME_IMP(Players_MakeHeap)(ctx, base);
    if (soundBytes != 0)
    {
        g_memory.Write<uint32_t>(desc + 4, soundBytes);
        fprintf(stderr, "[players] sound heap: %u bytes (four players)\n", soundBytes + ExtraSoundBytes);
    }
    if (!sfplayers::FourPlayers() || g_heroHeaps || W(desc) != PlayerTwoHeroHeap)
        return;
    g_heroHeaps = true;
    const PPCContext result = ctx;
    const uint32_t copy = PhysicalAlloc(32, 16, 0xA0000000u);
    for (uint32_t id : HeroHeaps)
    {
        for (uint32_t o = 0; o < 24; o += 4)
            g_memory.Write<uint32_t>(copy + o, W(desc + o));
        g_memory.Write<uint32_t>(copy, id);
        PPCContext c = saved;
        c.r3.u64 = copy;
        CallGuest(c, 0x82B0E408u);
        fprintf(
            stderr, "[players] hero heap %X for Player %d: %u bytes\n", id, id == HeroHeaps[0] ? 3 : 4, W(copy + 4));
    }
    ctx = result;
}
PPC_FUNC_IMPL(GAME_IMP(Players_HeroHeap));
PPC_FUNC(GAME_HOOK(Players_HeroHeap))
{
    const int e = ExtraOfPlayer(ctx.r3.u32);
    if (e >= 0 && g_heroHeaps)
    {
        ctx.r3.u64 = HeroHeaps[e];
        return;
    }
    GAME_IMP(Players_HeroHeap)(ctx, base);
}

SF_SCREEN_CALL(Screen_Call1, r4)
SF_SCREEN_CALL(Screen_Call2, r4)
SF_SCREEN_CALL(Screen_Call3, r4)
SF_SCREEN_CALL(Screen_Call4, r4)
SF_SCREEN_CALL(Screen_Call5, r4)
SF_SCREEN_CALL(Screen_Call6, r4)
SF_SCREEN_CALL(Screen_Call8, r4)
SF_SCREEN_CALL(Screen_Call9, r4)
SF_SCREEN_CALL(Screen_Call10, r4)
SF_SCREEN_CALL(Screen_Call11, r4)
SF_SCREEN_CALL(Screen_Join, r4)
SF_SCREEN_CALL(Screen_Unjoin, r4)
SF_SCREEN_CALL(Screen_Text, r7)
SF_SCREEN_CALL(Screen_Call12, r6)
SF_SCREEN_CALL(Screen_Call13, r4)

// The portal screen's "Player N" label (players 1 and 2 only: the first player's seat or not): Player 3's or 4's.
PPC_FUNC_IMPL(GAME_IMP(Screen_PlayerLabel));
PPC_FUNC(GAME_HOOK(Screen_PlayerLabel))
{
    const uint32_t player = ScreenPlayer(ctx.r5.u32, uint32_t(ctx.lr));
    const uint32_t out = ctx.r3.u32;
    PPCContext keep = ctx;
    GAME_IMP(Screen_PlayerLabel)(ctx, base);
    if (player == keep.r5.u32 || player < 2)
        return;
    static uint32_t text = 0;
    if (text == 0)
        text = PhysicalAlloc(0x80, 16, 0xA0000000u);
    PPCContext t = keep;
    CallGuest(t, game::GameText);
    uint32_t format = W(t.r3.u32 + 0x44);
    if (format < 0x80000000u || format >= 0xA0000000u)
        format &= ~1u;
    t = keep;
    t.r3.u64 = text;
    t.r4.u64 = format;
    t.r5.u64 = player + 1;
    CallGuest(t, game::TextFormat);
    t = keep;
    t.r3.u64 = out;
    t.r4.u64 = W(text + 8);
    CallGuest(t, game::StringAssign);
    t = keep;
    t.r3.u64 = text;
    CallGuest(t, game::TextFree);
}

// A player's portal entry and counters, asked by the portal screen or by a HUD copy opening for Player 3 or 4.
PPC_FUNC_IMPL(GAME_IMP(Screen_Call7));
PPC_FUNC(GAME_HOOK(Screen_Call7))
{
    ctx.r4.u64 = ScreenPlayer(ctx.r4.u32, uint32_t(ctx.lr));
    if (const int e = t_hudFor >= 0 ? ExtraOfPlayer(ctx.r4.u32) : -1; e >= 0)
        ctx.r4.u64 = uint32_t(2 + e);
    GAME_IMP(Screen_Call7)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Players_StatGetInt));
PPC_FUNC(GAME_HOOK(Players_StatGetInt))
{
    if (const int e = t_hudFor >= 0 ? ExtraOfPlayer(ctx.r5.u32) : -1; e >= 0)
        ctx.r5.u64 = uint32_t(2 + e);
    GAME_IMP(Players_StatGetInt)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_StatGet));
PPC_FUNC(GAME_HOOK(Players_StatGet))
{
    if (const int e = t_hudFor >= 0 ? ExtraOfPlayer(ctx.r5.u32) : -1; e >= 0)
        ctx.r5.u64 = uint32_t(2 + e);
    GAME_IMP(Players_StatGet)(ctx, base);
}

// The camera aims at the average place of the heroes in a list of two (Players 1 and 2): Players 3 and 4 in play are
// counted in, but not in the state the game leaves out (13), nor while far from Players 1 and 2 (the leash brings them).
PPC_FUNC_IMPL(GAME_IMP(Players_CameraCentre));
PPC_FUNC(GAME_HOOK(Players_CameraCentre))
{
    const PPCContext keep = ctx;
    GAME_IMP(Players_CameraCentre)(ctx, base);
    if (!sfplayers::FourPlayers())
        return;
    const uint32_t avg = keep.r5.u32, count = keep.r6.u32;
    const int two = int32_t(W(count));
    if (two <= 0)
        return;
    const Spot centre = SpotAt(avg);
    int n = two;
    float sum[3] = { centre.x * float(n), centre.y * float(n), centre.z * float(n) };
    for (const Extra& x : g_extra)
    {
        if (x.hero == 0 || W(x.hero + 0x10C) != x.handle || !InFrame(centre, SpotAt(x.hero + 0x28)))
            continue;
        PPCContext q = ctx;
        q.r3.u64 = x.hero;
        q.r4.u64 = 13;
        CallGuest(q, game::HeroInState);
        if (q.r3.u8 != 0)
            continue;
        sum[0] += F(x.hero + 0x28);
        sum[1] += F(x.hero + 0x2C);
        sum[2] += F(x.hero + 0x30);
        n++;
    }
    if (n == two)
        return;
    // As the game's own: the count, the average, and the result the average over the count.
    g_memory.Write<uint32_t>(count, uint32_t(n));
    for (uint32_t i = 0; i < 3; i++)
    {
        SetF(avg + 4 * i, sum[i] / float(n));
        SetF(keep.r3.u32 + 4 * i, sum[i] / float(n) / float(n));
    }
}

// Rings for Players 3 and 4: on while either plays (the game shows them in co-op only for heroes alike), Player 3's
// from Player 1's ring and Player 4's from Player 2's.
PPC_FUNC_IMPL(GAME_IMP(Players_Rings));
PPC_FUNC(GAME_HOOK(Players_Rings))
{
    constexpr uint32_t RingFlags = 1124, RingsWanted = 0x40;
    const uint32_t system = ctx.r3.u32;
    const uint8_t flags = g_memory.Read<uint8_t>(system + RingFlags);
    const bool force = sfplayers::FourPlayers() && (Playing(0) || Playing(1));
    if (force)
        g_memory.Write<uint8_t>(system + RingFlags, flags | RingsWanted);
    GAME_IMP(Players_Rings)(ctx, base);
    if (force)
        g_memory.Write<uint8_t>(system + RingFlags, flags);
}
PPC_FUNC_IMPL(GAME_IMP(Players_RingOf));
PPC_FUNC(GAME_HOOK(Players_RingOf))
{
    const uint32_t hero = ctx.r4.u32;
    const bool four =
        sfplayers::FourPlayers() && hero != 0 && hero == g_extra[1].hero && W(hero + 0x10C) == g_extra[1].handle;
    if (four)
        g_memory.Write<uint32_t>(hero + 1032, 1);
    GAME_IMP(Players_RingOf)(ctx, base);
    if (four)
        g_memory.Write<uint32_t>(hero + 1032, 3);
}

namespace
{
    // The places of Players 3 and 4's rings, for the renderer's repainted copy of the ring's picture.
    void RingPlaces(PPCContext& ctx)
    {
        static bool ruled = false;
        if (!ruled)
        {
            // The ring's draws hold their place in vertex shader constant 4; a reshaped ring takes some 4 KB.
            constexpr uint32_t MeshBytes = 64 * 1024;
            d3d::placeswap::SetRule({ .positionConstant = 4,
                .radius = sfplayers::RingPlaceRadius,
                .upAxis = 2,
                .maxSize = sfplayers::RingPictureSize,
                .repaint = sfplayers::RepaintRing,
                .reshape = sfplayers::ReshapeRing,
                .meshSpace = PhysicalAlloc(MeshBytes, 32, 0xA0000000u),
                .meshBytes = MeshBytes });
            ruled = true;
        }
        // Places 0 and 1 are Player 3's and 4's (their numbers), swapped; 2 and 3 Players 1 and 2's, kept, so a ring
        // nearer to them stays theirs. One not in play stands far off.
        float places[4][3];
        for (auto& place : places)
            place[0] = place[1] = place[2] = 1e30f;
        auto put = [&](int i, uint32_t hero) {
            for (int k = 0; k < 3; k++)
                places[i][k] = F(hero + 0x28 + 4 * k);
        };
        bool any = false;
        for (int e = 0; e < 2; e++)
            if (const Extra& x = g_extra[e]; sfplayers::FourPlayers() && x.hero != 0 && W(x.hero + 0x10C) == x.handle)
            {
                put(e, x.hero);
                any = true;
            }
        for (int p = 0; any && p < 2; p++)
        {
            PPCContext f = ctx;
            f.r3.u64 = game::PlayersSystem;
            f.r4.u64 = uint64_t(p);
            CallGuest(f, game::PlayersHeroOf);
            if (f.r3.u32 != 0)
                put(p + 2, f.r3.u32);
        }
        d3d::placeswap::SetPlaces(places, any ? 4 : 0, 2);
    }
}

// Hats: the game keeps a pending hat and a hat record for players 0 and 1 only; Players 3 and 4's are kept here and put
// on by the game's own step, with records of their own and their own hat heaps.
PPC_FUNC_IMPL(GAME_IMP(Players_HatPending));
namespace
{
    thread_local int t_hatFor = -1;
}
PPC_FUNC(GAME_HOOK(Players_HatPending))
{
    const uint32_t player = ctx.r4.u32, hat = W(ctx.r6.u32);
    if (!sfplayers::FourPlayers() || (player != 2 && player != 3))
    {
        GAME_IMP(Players_HatPending)(ctx, base);
        return;
    }
    // Putting it on sets their hat stat again: that hat is on already.
    if (Extra& x = g_extra[player - 2]; hat != x.worn)
        x.hat = hat;
}
// While Player 3 or 4's hat goes on as player 0's or 1's, the game's stat calls are theirs.
PPC_FUNC_IMPL(GAME_IMP(Players_StatSet));
PPC_FUNC(GAME_HOOK(Players_StatSet))
{
    if (t_hatFor >= 0 && ctx.r5.u32 == uint32_t(t_hatFor))
        ctx.r5.u64 = uint32_t(2 + t_hatFor);
    GAME_IMP(Players_StatSet)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_StatSet2));
PPC_FUNC(GAME_HOOK(Players_StatSet2))
{
    if (t_hatFor >= 0 && ctx.r5.u32 == uint32_t(t_hatFor))
        ctx.r5.u64 = uint32_t(2 + t_hatFor);
    GAME_IMP(Players_StatSet2)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_HatHeap));
PPC_FUNC(GAME_HOOK(Players_HatHeap))
{
    if (t_hatFor >= 0)
    {
        ctx.r3.u64 = HatHeaps[t_hatFor];
        return;
    }
    GAME_IMP(Players_HatHeap)(ctx, base);
}
namespace
{
    // As the game's hats step for a player: their records stand as player 0's or 1's (as their HUD copies), in hats of
    // their own, so Players 1 and 2's are left as they are.
    void WearHats(PPCContext& ctx, double now)
    {
        static uint32_t hats[2] = {};
        for (int e = 0; e < 2; e++)
        {
            Extra& x = g_extra[e];
            if (x.hat == 0 || x.hero == 0 || W(x.hero + 0x10C) != x.handle || now - x.spawnedAt < LeashAfterSpawn)
                continue;
            if (hats[e] == 0)
            {
                hats[e] = PhysicalAlloc(64, 16, 0xA0000000u);
                for (uint32_t o = 0; o < 64; o += 4)
                    g_memory.Write<uint32_t>(hats[e] + o, 0u);
            }
            const uint32_t pending = hats[e] + 36 + 4 * uint32_t(e);
            g_memory.Write<uint32_t>(pending, x.hat);
            PPCContext c = ctx;
            c.r3.u64 = hats[e];
            c.r4.u64 = uint32_t(e);
            c.r5.u64 = x.hat;
            // It stamps the wearer's counter block (+336) by index: player 0's or 1's is put back.
            const uint32_t blocks = W(W(W(game::PlayersGameState) + 16) + 16),
                           stamp = W(blocks + 4 * uint32_t(e)) + 336;
            const uint32_t kept = W(stamp);
            const uint32_t wasWorn = x.worn;
            x.worn = x.hat; // its stat set again while it goes on is no new hat
            const int outerHud = t_hudFor;
            t_hudFor = t_hatFor = e;
            CallGuest(c, game::PlayersHatWear);
            t_hudFor = outerHud;
            t_hatFor = -1;
            g_memory.Write<uint32_t>(stamp, kept);
            if (c.r3.u32 != 0 && W(pending) != 0)
                x.worn = wasWorn;
            else
            {
                x.hat = 0;
                fprintf(stderr, "[players] Player %d's hat on\n", e + 3);
            }
        }
    }
}

// A swap zone (and, as the game's script goes, an elemental gate) opened by Player 3 or 4 keeps their figure as required while it opens: the game's records are
// players 0 and 1's, so theirs go in the record of the player whose index stands for them (t_hudFor), their own figure
// in it. Without a figure on the portal the game would read through nothing: the scene then runs without the record.
namespace
{
    bool g_required[2] = {};
}
PPC_FUNC_IMPL(GAME_IMP(Players_RequireToy));
PPC_FUNC(GAME_HOOK(Players_RequireToy))
{
    // A player of none (-1) has no figure to look up: the game's own lookup gives nothing and its record would be read
    // through it.
    if (ctx.r3.s32 < 0 && sfplayers::FourPlayers())
        return;
    const int e = ExtraOfPlayer(ctx.r3.u32);
    if (e < 0 || ctx.r3.u32 < 2 || !sfplayers::FourPlayers())
    {
        GAME_IMP(Players_RequireToy)(ctx, base);
        return;
    }
    PPCContext p = ctx;
    CallGuest(p, game::PlayersPortal);
    p.r4.u64 = uint32_t(2 + e);
    CallGuest(p, game::PlayersPortalEntry);
    if (p.r3.u32 == 0 || g_required[e])
        return;
    const int outer = t_hudFor;
    t_hudFor = e;
    ctx.r3.u64 = uint32_t(e);
    GAME_IMP(Players_RequireToy)(ctx, base);
    t_hudFor = outer;
    g_required[e] = true;
}
PPC_FUNC_IMPL(GAME_IMP(Players_UnrequireToy));
PPC_FUNC(GAME_HOOK(Players_UnrequireToy))
{
    if (ctx.r3.s32 < 0 && sfplayers::FourPlayers())
        return;
    const int e = ExtraOfPlayer(ctx.r3.u32);
    if (e < 0 || ctx.r3.u32 < 2 || !sfplayers::FourPlayers())
    {
        GAME_IMP(Players_UnrequireToy)(ctx, base);
        return;
    }
    if (!g_required[e])
        return;
    g_required[e] = false;
    ctx.r3.u64 = uint32_t(e);
    GAME_IMP(Players_UnrequireToy)(ctx, base);
}
