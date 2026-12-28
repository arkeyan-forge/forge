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
#include <set>
#include <string>
#include <tuple>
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
        bool lifted = false;   // its figure was lifted during a magic moment, which still shows its hero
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
    int g_locks[2] = {}; // Players 3 and 4's control locks (the game's count players 0 and 1)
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
    int g_droppingExtra = -1; // the extra player Drop drops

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
        g_droppingExtra = e;
        PPCContext d = ctx;
        d.r3.u64 = sys;
        d.r4.u64 = game::PlayersEmptyName;
        d.r5.u64 = 1;
        d.r6.u64 = 0;
        d.r7.u64 = 0;
        CallGuest(d, game::PlayersSetCharacterFn);
        g_dropping = false;
        g_droppingExtra = -1;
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
        g_locks[e] = 0;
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
    // The game's respawn of a fallen hero, as it runs it (sub_829B0998): true once it runs, or ran already.
    // The hero's respawn component: respawning while its state +28 is set.
    uint32_t RespawnOf(const PPCContext& ctx, uint32_t hero)
    {
        PPCContext c = ctx;
        c.r3.u64 = hero;
        c.r4.u64 = W(game::RespawnKind);
        CallGuest(c, game::HeroComponent);
        return c.r3.u32;
    }
    bool Respawning(const PPCContext& ctx, uint32_t hero)
    {
        const uint32_t respawn = RespawnOf(ctx, hero);
        return respawn != 0 && W(respawn + 28) != 0;
    }
    // The game's respawn of a fallen hero (as sub_829B0998 runs it): back on its last safe ground, with its scene.
    void Respawn(const PPCContext& ctx, uint32_t hero)
    {
        PPCContext c = ctx;
        c.r3.u64 = RespawnOf(ctx, hero);
        if (c.r3.u32 == 0)
            return;
        c.r4.u64 = game::RespawnFall;
        c.r5.u64 = 0;
        CallGuest(c, game::Respawn);
    }
    // While Player 3's or 4's HUD copy opens or updates, its player behaviours' player is still the copied one's (0 for
    // Player 1's HUD, 1 for Player 2's) or, once set, theirs: both stand for that player then.
    thread_local int t_hudFor = -1;
    thread_local uint32_t t_shakeEvent = 0; // the hit's HUD shake being sent (Players_JuiceSend)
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
        static double fellAt[4] = {}; // when Player 3 or 4 fell below the others, for the game's respawn
        static bool respawnAsked[4] = {};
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
            if (p >= 2 && (!in[p] || LostFrom(at, in, p) < 0))
            {
                fellAt[p] = 0;
                respawnAsked[p] = false;
            }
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
                // Fallen below: respawned as Players 1 and 2 are (the game's catch, else its fall respawn asked here),
                // with its scene; put back only if that does not bring the hero back.
                const bool below = at[p].z < at[nearest].z - LeashWarpHeight;
                if (below && fellAt[p] == 0)
                    fellAt[p] = now;
                if (below && !Respawning(ctx, heroes[p]) && !respawnAsked[p] && now - fellAt[p] >= FallFor)
                {
                    respawnAsked[p] = true;
                    Respawn(ctx, heroes[p]);
                    fprintf(stderr, "[players] Player %d fell (%.0f below Player %d): respawned\n", p + 1,
                        at[nearest].z - at[p].z, nearest + 1);
                }
                if (below && (now - fellAt[p] < FallFor + RespawnFor || Respawning(ctx, heroes[p])))
                {
                    static double t535f = 0; // T535
                    if (now - t535f > 0.5)
                    {
                        t535f = now;
                        fprintf(stderr, "[t535] P%d fallen %.0f below, z %.0f kill %.0f, respawning %d, %.1f s\n",
                            p + 1, at[nearest].z - at[p].z, at[p].z, F(game::PlayersSystem + 0x450),
                            int(Respawning(ctx, heroes[p])), now - fellAt[p]);
                    } // T535
                    continue;
                }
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
    struct T535Spot
    {
        uint32_t comp;
        float x, y, z;
    }; // T535
    std::vector<T535Spot> t535spots; // T535
    int t535presses = 0;
    double t535pressAt = -100;
    double t535shakeAt = -100; // T535
    thread_local bool t535inHp = false, t535played = false; // T535
    uint32_t t535pressPlayer = 0; // T535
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
        // A figure lifted during a magic moment: its hero goes once the moment is over, unless it came back.
        for (int e = 0; e < 2; e++)
            if (g_extra[e].lifted && idle)
            {
                g_extra[e].lifted = false;
                if (g_extra[e].entry != 0 && g_portalStatus != 0 && !InList(g_portalStatus, g_extra[e].entry))
                {
                    AskAgain(ctx, e);
                    fprintf(stderr, "[players] Player %d's figure lifted: asked again\n", e + 3);
                }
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
        if (static bool given = false; !given && getenv("ARKEYAN_T535_GIVE") && g_extra[0].hero != 0 && idle && // T535
                                       now - g_extra[0].spawnedAt > 8) // T535
        { // T535
            given = true; // T535
            for (const auto& [stat, amount] : { std::pair{ 11u, 3000.0 }, std::pair{ 13u, 250.0 } }) // T535
            { // T535
                PPCContext g = ctx; // T535
                g.r3.u64 = W(W(game::PlayersGameState) + 16); // T535
                g.r4.u64 = stat; // T535
                g.r5.u64 = 2; // T535
                g.r7.u64 = 1; // T535
                g.f1.f64 = amount; // T535
                CallGuest(g, 0x829A2AB0); // T535
            } // T535
            fprintf(stderr, "[t535] gave Player 3 experience and gold\n"); // T535
        } // T535
        if (static double xpLook = 0; inLevel && now - xpLook > 1) // T535 experience components
        { // T535
            xpLook = now; // T535
            static uint32_t xpLast[4][4]; // T535
            for (uint32_t pl = 0; pl < 4; pl++) // T535
            { // T535
                PPCContext xg = ctx; // T535
                xg.r3.u64 = pl; // T535
                CallGuest(xg, 0x82A0F248); // T535
                const uint32_t c = xg.r3.u32; // T535
                PPCContext sg = ctx; // T535
                sg.r3.u64 = W(W(game::PlayersGameState) + 16); // T535
                sg.r4.u64 = 12; // T535
                sg.r5.u64 = pl; // T535
                if (c != 0 && sg.r3.u32 != 0 && W(sg.r3.u32 + 16) != 0) // T535
                    CallGuest(sg, 0x8298D2E8); // T535
                else // T535
                    sg.r3.u64 = 0; // T535
                const uint32_t v[4] = { c, c ? W(c + 24) : 0, c ? W(c + 28) : 0, sg.r3.u32 }; // T535
                if (memcmp(v, xpLast[pl], sizeof v) != 0) // T535
                    fprintf(stderr, "[t535] xp comp P%u %08X xp %d level %d stat12 %d\n", pl + 1, c, int(v[1]),
                        int(v[2]), int(v[3])); // T535
                memcpy(xpLast[pl], v, sizeof v); // T535
            } // T535
        } // T535
        if (static const char* gf = getenv("T535_GOTO_FILE"); gf && inLevel) // T535
            if (static double lastLook = 0; now - lastLook > 0.5) // T535
            { // T535
                lastLook = now; // T535
                static float done = 0; // T535
                float at[3]; // T535
                int who = -1; // T535
                if (FILE* f = fopen(gf, "r")) // T535
                { // T535
                    static int shakeDone = -1; // T535
                    int shakeP = -1, shakeN = -1; // T535
                    static int dropDone = -1; // T535
                    int dropP = -1, dropN = -1; // T535
                    static int xpDone = -1; // T535
                    int xpN = -1; // T535
                    if (fscanf(f, "X%d", &xpN) == 1) // T535
                    { // T535
                        if (xpN != xpDone) // T535
                        { // T535
                            xpDone = xpN; // T535
                            PPCContext xg = ctx;
                            xg.r3.u64 = 2;
                            CallGuest(xg, 0x82A0F248); // T535
                            if (xg.r3.u32)
                            {
                                xg.r4.u64 = 1;
                                CallGuest(xg, 0x82A18848);
                            } // T535
                            fprintf(stderr, "[t535] xp event sent for P3\n"); // T535
                        } // T535
                    } // T535
                    else if (rewind(f); fscanf(f, "D%d %d", &dropP, &dropN) == 2) // T535
                    { // T535
                        if (dropN != dropDone && dropP >= 2 && g_extra[dropP - 2].hero) // T535
                        { // T535
                            dropDone = dropN; // T535
                            const uint32_t h = g_extra[dropP - 2].hero; // T535
                            static uint32_t b3 = PhysicalAlloc(16, 16, 0xA0000000u); // T535
                            SetF(b3, F(h + 0x28) + 900 * float(dropN % 2 ? 1 : -1));
                            SetF(b3 + 4, F(h + 0x2C) + 900 * float(dropN % 2 ? 0 : 1));
                            SetF(b3 + 8, F(h + 0x30) + 100); // T535
                            PlaceHero(ctx, h, b3, 0); // T535
                            fprintf(stderr, "[t535] dropped P%d over the edge\n", dropP + 1); // T535
                        } // T535
                    } // T535
                    else if (rewind(f); fscanf(f, "S%d %d", &shakeP, &shakeN) == 2) // T535
                    { // T535
                        if (shakeN != shakeDone) // T535
                        { // T535
                            shakeDone = shakeN; // T535
                            PPCContext q = ctx; // T535
                            q.r3.u64 = W(0x830E7B6C); // T535
                            CallGuest(q, 0x823E0B48); // T535
                            CallGuest(q, 0x828454D8); // T535
                            const uint32_t ev = q.r3.u32; // T535
                            g_memory.Write<uint32_t>(ev + 8, uint32_t(shakeP)); // T535
                            CallGuest(q, 0x828570B8); // T535
                            q.r4.u64 = ev; // T535
                            t535shakeAt = Now(); // T535
                            fprintf(stderr, "[t535] shake sent for player %d\n", shakeP); // T535
                            t_shakeEvent = ev; // T535
                            CallGuest(q, 0x82BCF4F8); // T535
                            t_shakeEvent = 0; // T535
                            q.r3.u64 = ev; // T535
                            CallGuest(q, 0x82430498); // T535
                        } // T535
                    } // T535
                    else if (rewind(f); fscanf(f, "@%f %f %f %d", &at[0], &at[1], &at[2], &who) == 4 &&
                                        at[0] + at[1] + at[2] != done) // T535
                    { // T535
                        done = at[0] + at[1] + at[2]; // T535
                        static uint32_t b2 = PhysicalAlloc(16, 16, 0xA0000000u); // T535
                        for (int k = 0; k < 4; k++) // T535
                        { // T535
                            uint32_t h = 0; // T535
                            if (k < 2) // T535
                            { // T535
                                PPCContext f2 = ctx; // T535
                                f2.r3.u64 = game::PlayersSystem; // T535
                                f2.r4.u64 = uint64_t(k); // T535
                                CallGuest(f2, game::PlayersHeroOf); // T535
                                h = f2.r3.u32; // T535
                            } // T535
                            else // T535
                                h = g_extra[k - 2].hero; // T535
                            if (!h) // T535
                                continue; // T535
                            const bool actor = who == k; // T535
                            SetF(b2, at[0] + (actor ? 0.f : 250.f + 60.f * float(k))); // T535
                            SetF(b2 + 4, at[1] - (actor ? 70.f : 300.f)); // T535
                            SetF(b2 + 8, at[2] + 30.f); // T535
                            PlaceHero(ctx, h, b2, 0); // T535
                        } // T535
                        fprintf(
                            stderr, "[t535] goto at %.0f %.0f %.0f actor P%d\n", at[0], at[1], at[2], who + 1); // T535
                    } // T535
                    fclose(f); // T535
                } // T535
            } // T535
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
    auto byte = [&](uint32_t o) { return g_memory.Read<uint8_t>(toy + o); };
    const int e = ExtraOfPlayer(W(toy + 0x618));
    if (e < 0 || !sfplayers::FourPlayers() || !Playing(e))
        return;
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

// Player 3 or 4's figure lifted during their own magic moment: the moment ends as if it stayed, then the step takes
// their hero out and asks again (the game's own check would ask for it at once, while the step still holds the figure).
PPC_FUNC_IMPL(GAME_IMP(Players_MagicMomentLift));
PPC_FUNC(GAME_HOOK(Players_MagicMomentLift))
{
    if (const int e = g_screenFor.load(std::memory_order_relaxed); e >= 0 && g_extra[e].lifted)
        return;
    GAME_IMP(Players_MagicMomentLift)(ctx, base);
}

// Players 3 and 4's figures: a stat change (experience, gold) asks for their save as it does for players 0..1.
#define SF_TOY_CHANGED(name)                                                                                           \
    PPC_FUNC_IMPL(GAME_IMP(name));                                                                                     \
    PPC_FUNC(GAME_HOOK(name))                                                                                          \
    {                                                                                                                  \
        const PPCContext in = ctx;                                                                                     \
        GAME_IMP(name)(ctx, base);                                                                                     \
        if (sfplayers::FourPlayers() && (in.r4.u32 == 2 || in.r4.u32 == 3))                                            \
            AskSave(in);                                                                                               \
    }
namespace
{
    void AskSave(const PPCContext& in)
    {
        PPCContext c = in;
        CallGuest(c, game::PlayersPortal);
        c.r4.u64 = in.r3.u32;
        c.r5.u64 = in.r4.u32;
        CallGuest(c, game::ToyOfStat);
        const uint32_t toy = c.r3.u32;
        if (toy != 0 && g_memory.Read<uint8_t>(toy + 0x624) != 0 && g_memory.Read<uint8_t>(toy + 0x649) == 0)
        {
            if (g_memory.Read<uint8_t>(toy + 0x611) == 0) // T535
                fprintf(stderr, "[t535] save asked toy %08X stat %u player %u\n", toy, in.r3.u32, in.r4.u32); // T535
            g_memory.Write<uint8_t>(toy + 0x611, 1);
        }
    }
}
SF_TOY_CHANGED(Players_ToyChangedA)
SF_TOY_CHANGED(Players_ToyChangedB)
SF_TOY_CHANGED(Players_ToyChangedC)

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
    { // T535
        bool known = false; // T535
        for (auto& sp : t535spots)
            known |= sp.comp == component; // T535
        if (!known && t535spots.size() < 400) // T535
        { // T535
            static uint32_t out = PhysicalAlloc(16, 16, 0xA0000000u); // T535
            g_memory.Write<uint32_t>(out, 0u); // T535
            PPCContext g = ctx;
            g.r3.u64 = out;
            g.r4.u64 = component + 16;
            CallGuest(g, 0x829A65B8); // T535
            const uint32_t ent = W(out); // T535
            T535Spot sp{ component, 0, 0, 0 }; // T535
            if (ent)
            {
                sp.x = F(ent + 0x28);
                sp.y = F(ent + 0x2C);
                sp.z = F(ent + 0x30);
                PPCContext r = ctx;
                r.r3.u64 = ent;
                CallGuest(r, 0x82430498);
            } // T535
            const uint32_t beh = W(W(component + 12) + 12); // T535
            fprintf(stderr, "[t535] spot %zu comp %08X ent %08X at %.0f %.0f %.0f button %u behfn %08X vt %08X\n",
                t535spots.size(), component, ent, sp.x, sp.y, sp.z, W(W(component + 12) + 84), beh ? W(W(beh) + 60) : 0,
                W(component)); // T535
            t535spots.push_back(sp); // T535
        } // T535
    } // T535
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

// The player who last used an interaction (Players_InteractPress), while its script runs (UseFor seconds): a script
// asks for the current player's hero (Players_ScriptPlayerHero), which knows players 0 and 1 only.
namespace
{
    constexpr double UseFor = 20;
    int g_usedBy = -1;
    double g_usedAt = 0;
}
PPC_FUNC_IMPL(GAME_IMP(Players_InteractPress));
PPC_FUNC(GAME_HOOK(Players_InteractPress))
{
    const uint32_t t535c = ctx.r3.u32; // T535
    const uint32_t pressed = ctx.r3.u32;
    EitherPair(ctx, base, GAME_IMP(Players_InteractPress));
    if (ctx.r3.u8 != 0 && sfplayers::FourPlayers())
    {
        const uint32_t player = W(pressed + 40);
        g_usedBy = player == 2 || player == 3 ? int(player) - 2 : -1;
        g_usedAt = Now();
    }
    if (ctx.r3.u8) // T535
    { // T535
        const uint32_t pl = W(t535c + 40);
        uint32_t h = 0; // T535
        if (pl < 2)
        {
            PPCContext f = ctx;
            f.r3.u64 = game::PlayersSystem;
            f.r4.u64 = pl;
            CallGuest(f, game::PlayersHeroOf);
            h = f.r3.u32;
        }
        else if (pl < 4)
            h = g_extra[pl - 2].hero; // T535
        fprintf(stderr, "[t535] press comp %08X player %u button %u hero %08X near %08X\n", t535c, pl,
            W(W(t535c + 12) + 84), h, W(t535c + 44)); // T535
        if (h)
        {
            t535presses++;
            t535pressAt = Now();
            t535pressPlayer = pl;
        } // T535
    } // T535
}

PPC_FUNC_IMPL(GAME_IMP(Players_ScriptPlayerHero));
PPC_FUNC(GAME_HOOK(Players_ScriptPlayerHero))
{
    GAME_IMP(Players_ScriptPlayerHero)(ctx, base);
    if (g_usedBy < 0 || Now() - g_usedAt > UseFor || !sfplayers::FourPlayers() ||
        getenv("ARKEYAN_T535_GUESS5_0")) // T535 guess switch
        return;
    const Extra& x = g_extra[g_usedBy];
    if (x.hero != 0 && W(x.hero + 0x10C) == x.handle)
    {
        static double t535l = 0; // T535
        if (Now() - t535l > 1)
        {
            t535l = Now();
            fprintf(stderr, "[t535] script player hero -> P%d\n", g_usedBy + 3);
        } // T535
        ctx.r3.u64 = x.hero;
    }
}

// An interaction held or mashed checks Players 1 and 2's held buttons only: Players 3 and 4's count too, by the same
// test (the button's bit, or the left shoulder's for button 7).
PPC_FUNC_IMPL(GAME_IMP(Players_InteractHeld));
PPC_FUNC(GAME_HOOK(Players_InteractHeld))
{
    const uint32_t component = ctx.r3.u32;
    GAME_IMP(Players_InteractHeld)(ctx, base);
    { // T535
        static std::map<uint32_t, double> heldAt; // T535
        if (Now() - heldAt[component] > 0.5) // T535
        { // T535
            heldAt[component] = Now(); // T535
            fprintf(stderr, "[t535] held check comp %08X button %u game %u lr %08X\n", component,
                W(W(component + 12) + 84), ctx.r3.u8, uint32_t(ctx.lr)); // T535
        } // T535
    } // T535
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
    const uint32_t mm = W(game::PlayersMagicMoment);
    const bool idle = mm == 0 || W(mm + 0x20) == 0;
    for (int e = 0; e < 2; e++)
        if (g_extra[e].entry != 0 && !InList(saved.r3.u32, g_extra[e].entry))
        {
            if (!idle)
            {
                g_extra[e].lifted = true;
                continue;
            }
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
// The drop releases the spawn pools of the hero's spawnables made in its player's heap (0x42 or 0x43): Player 3's or
// 4's were made in their own heap, and a pool left over gave the next level's hero a destroyed projectile.
PPC_FUNC_IMPL(GAME_IMP(Players_PoolDrop));
PPC_FUNC(GAME_HOOK(Players_PoolDrop))
{
    const PPCContext saved = ctx;
    GAME_IMP(Players_PoolDrop)(ctx, base);
    if (g_droppingExtra < 0 || uint32_t(saved.lr) != game::PoolDropInDrop ||
        getenv("ARKEYAN_T535_GUESS4_0")) // T535 guess switch
        return;
    PPCContext own = saved;
    own.r5.u64 = HeroHeaps[g_droppingExtra];
    GAME_IMP(Players_PoolDrop)(own, base);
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

// Every UI event handed to Players 3 and 4's HUD copies stands for their player, as their frames do (Players_HudElement):
// the level text's show message (a level change) otherwise sets its player from the seat, 0 or 1, and draws that level.
// A hit's HUD shake goes only to the hit player's HUD: Player 3's or 4's copy shakes for them, as the copied one.
PPC_FUNC_IMPL(GAME_IMP(Players_JuiceSend));
PPC_FUNC(GAME_HOOK(Players_JuiceSend))
{
    if (uint32_t(ctx.lr) != game::HudShakeSend || !sfplayers::FourPlayers())
    {
        GAME_IMP(Players_JuiceSend)(ctx, base);
        return;
    }
    t_shakeEvent = ctx.r4.u32;
    GAME_IMP(Players_JuiceSend)(ctx, base);
    t_shakeEvent = 0;
}
namespace
{
    // The XP change event's type (made on first use, as the XP bar's handler makes it).
    bool IsXpEvent(const PPCContext& ctx, uint32_t event)
    {
        static uint32_t type = 0;
        PPCContext c = ctx;
        if (type == 0)
        {
            c.r3.u64 = game::XpEventTypeSlot;
            c.r4.u64 = game::XpEventClass;
            CallGuest(c, game::TypeOf);
            type = c.r3.u32;
            if (type == 0)
                return false;
        }
        c.r3.u64 = event;
        c.r4.u64 = type;
        CallGuest(c, game::IsA);
        return c.r3.u8 != 0;
    }
}
PPC_FUNC_IMPL(GAME_IMP(Players_HudEvent));
PPC_FUNC(GAME_HOOK(Players_HudEvent))
{
    const uint32_t project =
        (g_hudProject[0].load(std::memory_order_relaxed) | g_hudProject[1].load(std::memory_order_relaxed)) != 0
            ? W(ctx.r3.u32 + 0x14)
            : 0;
    const int e = project == 0                                                 ? -1
                  : project == g_hudProject[0].load(std::memory_order_relaxed) ? 0
                  : project == g_hudProject[1].load(std::memory_order_relaxed) ? 1
                                                                               : -1;
    const uint32_t shake = t_shakeEvent != 0 && ctx.r4.u32 == t_shakeEvent ? t_shakeEvent : 0;
    const uint32_t shaken = shake != 0 ? W(shake + 8) : 0;
    if (shake != 0) // T535
        fprintf(stderr, "[t535] shake p%u to proj %08X e %d lr %08X\n", shaken, project, e, uint32_t(ctx.lr)); // T535
    if (e < 0)
    {
        if (shake == 0 || shaken < 2) // the game's HUDs: Players 3 and 4's shakes are not theirs
            GAME_IMP(Players_HudEvent)(ctx, base);
        return;
    }
    if (shake != 0 && shaken != uint32_t(2 + e))
        return;
    const int outer = t_hudFor;
    // A player's XP change (its player at +8) refreshes the XP bar of that player's HUD: Player 3's or 4's, the copy's.
    const uint32_t event = ctx.r4.u32;
    const bool xp = shake == 0 && outer != e && W(event + 8) == uint32_t(2 + e) && IsXpEvent(ctx, event);
    if (shake != 0 || xp)
        g_memory.Write<uint32_t>(event + 8, uint32_t(e));
    t_hudFor = e;
    GAME_IMP(Players_HudEvent)(ctx, base);
    t_hudFor = outer;
    if (shake != 0)
        g_memory.Write<uint32_t>(shake + 8, shaken);
    else if (xp)
        g_memory.Write<uint32_t>(event + 8, uint32_t(2 + e));
}

// A script for every player locks, frees or guards Players 1 and 2's heroes in turn: once it has done the last one (Player
// 2's, or Player 1's playing alone), Players 3 and 4's are done the same.
namespace
{
    void ForExtras(PPCContext& ctx, uint32_t args, uint32_t fn)
    {
        if (!sfplayers::FourPlayers() || args == 0 || getenv("ARKEYAN_T535_GUESS2_0")) // T535 guess switch
            return;
        PPCContext a = ctx;
        a.r3.u64 = args;
        CallGuest(a, game::ScriptArgObject);
        const uint32_t hero = a.r3.u32;
        PPCContext last = ctx;
        last.r3.u64 = game::PlayersSystem;
        last.r4.u64 = 1;
        CallGuest(last, game::PlayersHeroOf);
        if (last.r3.u32 == 0)
        {
            last.r3.u64 = game::PlayersSystem;
            last.r4.u64 = 0;
            CallGuest(last, game::PlayersHeroOf);
        }
        if (hero == 0 || hero != last.r3.u32)
            return;
        a.r3.u64 = args + 24;
        CallGuest(a, game::ScriptArgBool);
        const uint32_t flag = a.r3.u32 & 0xFF;
        for (const Extra& x : g_extra)
            if (x.hero != 0 && W(x.hero + 0x10C) == x.handle)
            {
                PPCContext c = ctx;
                c.r3.u64 = x.hero;
                c.r4.u64 = flag;
                CallGuest(c, fn);
            }
        fprintf(stderr, "[t535] script %08X flag %u for the extras too\n", fn, flag); // T535
    }
}
PPC_FUNC_IMPL(GAME_IMP(Players_ScriptControls));
PPC_FUNC(GAME_HOOK(Players_ScriptControls))
{
    const uint32_t args = W(ctx.r3.u32 + 12);
    GAME_IMP(Players_ScriptControls)(ctx, base);
    const uint32_t result = ctx.r3.u32;
    ForExtras(ctx, args, game::HeroControls);
    ctx.r3.u64 = result;
}
PPC_FUNC_IMPL(GAME_IMP(Players_ScriptSafe));
PPC_FUNC(GAME_HOOK(Players_ScriptSafe))
{
    const uint32_t args = W(ctx.r3.u32 + 12);
    GAME_IMP(Players_ScriptSafe)(ctx, base);
    const uint32_t result = ctx.r3.u32;
    ForExtras(ctx, args, game::HeroSafe);
    ctx.r3.u64 = result;
}

// Some components listen to players 0 and 1's heroes only (Players_HeroAt in a loop of two): run again with Players 3
// and 4's heroes standing for them, they listen to theirs too.
namespace
{
    thread_local bool t_extraHeroes = false;
}
PPC_FUNC_IMPL(GAME_IMP(Players_HeroAt));
PPC_FUNC(GAME_HOOK(Players_HeroAt))
{
    if (t_extraHeroes && ctx.r4.u32 < 2)
    {
        const Extra& x = g_extra[ctx.r4.u32];
        ctx.r3.u64 = x.hero != 0 && W(x.hero + 0x10C) == x.handle ? x.hero : 0u;
        return;
    }
    GAME_IMP(Players_HeroAt)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_InteractListen));
PPC_FUNC(GAME_HOOK(Players_InteractListen))
{
    const PPCContext in = ctx;
    GAME_IMP(Players_InteractListen)(ctx, base);
    fprintf(stderr, "[t535] listen comp %08X extra %08X %08X t %.1f\n", in.r3.u32, g_extra[0].hero, g_extra[1].hero,
        Now()); // T535
    if (!sfplayers::FourPlayers() || !AnyExtraHero() || getenv("ARKEYAN_T535_GUESS0")) // T535 guess switch
        return;
    PPCContext again = in;
    t_extraHeroes = true;
    GAME_IMP(Players_InteractListen)(again, base);
    t_extraHeroes = false;
}
namespace
{
    // Player 3's or 4's own number (an extra), not a constant 2 for every player: the instructions before the call.
    int ExtraLocked(uint32_t player, uint32_t lr)
    {
        if (!sfplayers::FourPlayers() || (player != 2 && player != 3) || g_extra[player - 2].hero == 0)
            return -1;
        if (getenv("ARKEYAN_T535_LOCKS0")) // T535 guess switch
            return -1; // T535
        for (uint32_t a = lr - 8, n = 0; n < 6; a -= 4, n++)
            if (const int every = sfplayers::SetsEveryPlayer(W(a)); every >= 0)
                return every == 1 ? -1 : int(player - 2);
        return int(player - 2);
    }
}
PPC_FUNC_IMPL(GAME_IMP(Players_ControlsOn));
PPC_FUNC(GAME_HOOK(Players_ControlsOn))
{
    if (const int e = ExtraLocked(ctx.r4.u32, uint32_t(ctx.lr)); e >= 0)
    {
        g_locks[e] = g_locks[e] > 0 ? g_locks[e] - 1 : 0;
        fprintf(stderr, "[t535] controls on extra %d locks %d lr %08X\n", e, g_locks[e], uint32_t(ctx.lr)); // T535
        return;
    }
    fprintf(stderr, "[t535] controls on player %d lr %08X t %.1f\n", int(ctx.r4.s32), uint32_t(ctx.lr), Now()); // T535
    GAME_IMP(Players_ControlsOn)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_ControlsOff));
PPC_FUNC(GAME_HOOK(Players_ControlsOff))
{
    if (const int e = ExtraLocked(ctx.r4.u32, uint32_t(ctx.lr)); e >= 0)
    {
        g_locks[e]++;
        fprintf(stderr, "[t535] controls off extra %d locks %d lr %08X\n", e, g_locks[e], uint32_t(ctx.lr)); // T535
        return;
    }
    fprintf(stderr, "[t535] controls off player %d lr %08X t %.1f\n", int(ctx.r4.s32), uint32_t(ctx.lr), Now()); // T535
    GAME_IMP(Players_ControlsOff)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(Players_ControlsEnabled));
PPC_FUNC(GAME_HOOK(Players_ControlsEnabled))
{
    if (const int e = ExtraLocked(ctx.r4.u32, uint32_t(ctx.lr)); e >= 0)
    {
        // Their own locks, and every player's: those lock players 0 and 1 both.
        const uint32_t sys = ctx.r3.u32;
        const bool anyFree = g_memory.Read<uint8_t>(sys + 1164) != 0 || g_memory.Read<uint8_t>(sys + 1165) != 0;
        ctx.r3.u64 = g_locks[e] == 0 && anyFree ? 1u : 0u;
        return;
    }
    GAME_IMP(Players_ControlsEnabled)(ctx, base);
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
PPC_FUNC_IMPL(__imp__sub_82C1B088); // T535 health bar's message
PPC_FUNC(sub_82C1B088)
{ // T535
    const PPCContext in = ctx; // T535
    t535inHp = true;
    t535played = false; // T535
    __imp__sub_82C1B088(ctx, base); // T535
    t535inHp = false; // T535
    if (t535played && Now() - t535shakeAt < 1.5) // T535
        fprintf(stderr, "[t535] hpbar shakes beh %08X proj %08X player %u (huds %08X %08X)\n", in.r3.u32,
            in.r5.u32 ? W(in.r5.u32 + 0x14) : 0, W(in.r3.u32 + 8), g_hudProject[0].load(),
            g_hudProject[1].load()); // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CFB0); // T535
PPC_FUNC(sub_8278CFB0) // T535
{ // T535
    static double at = 0; // T535
    if (Now() - at > 2)
    {
        at = Now();
        fprintf(stderr, "[t535] native hero of player 0 t %.1f\n", Now());
    } // T535
    __imp__sub_8278CFB0(ctx, base); // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D040); // T535
PPC_FUNC(sub_8278D040) // T535
{ // T535
    static double at = 0; // T535
    if (Now() - at > 2)
    {
        at = Now();
        fprintf(stderr, "[t535] native hero of player 1 t %.1f\n", Now());
    } // T535
    __imp__sub_8278D040(ctx, base); // T535
} // T535
namespace
{
    std::string T535Str(uint32_t a)
    {
        if (a < 0x40000000u || a >= 0xC0000000u)
            return "?";
        std::string r;
        for (uint32_t i = 0; i < 60; i++)
        {
            const char c = char(g_memory.Read<uint8_t>(a + i));
            if (c == 0)
                break;
            if (c < 32 || c > 126)
                return "?";
            r += c;
        }
        return r;
    }
} // T535
PPC_FUNC_IMPL(__imp__sub_8295D940); // T535
PPC_FUNC(sub_8295D940) // T535
{ // T535
    const uint32_t r4 = ctx.r4.u32, r5 = ctx.r5.u32; // T535
    __imp__sub_8295D940(ctx, base); // T535
    static std::map<std::string, uint32_t> last; // T535
    const std::string k = T535Str(r4) + "|" + T535Str(r4 > 0x40000000u ? W(r4) : 0); // T535
    if (last[k] != ctx.r3.u32)
    {
        last[k] = ctx.r3.u32;
        fprintf(stderr, "[t535] pool get %s r5 %08X -> %08X t %.1f\n", k.c_str(), r5, ctx.r3.u32, Now());
    } // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_8295D590); // T535
PPC_FUNC(sub_8295D590) // T535
{ // T535
    fprintf(stderr, "[t535] pool drop %s|%s r5 %08X lr %08X t %.1f\n", T535Str(ctx.r4.u32).c_str(),
        T535Str(ctx.r4.u32 > 0x40000000u ? W(ctx.r4.u32) : 0).c_str(), ctx.r5.u32, uint32_t(ctx.lr), Now()); // T535
    __imp__sub_8295D590(ctx, base); // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_824B7830); // T535
PPC_FUNC(sub_824B7830) // T535
{ // T535
    if (t535presses != 0 && t535pressPlayer >= 2 && Now() - t535pressAt < 2 && ctx.r4.u32 != 0 &&
        W(ctx.r4.u32 + 0x10C) != 0 && ctx.r4.u32 >= 0x40000000u && ctx.r4.u32 < 0xC0000000u) // T535
    { // T535
        PPCContext f = ctx;
        f.r3.u64 = game::PlayersSystem;
        f.r4.u64 = 0;
        CallGuest(f, game::PlayersHeroOf); // T535
        static std::set<uint32_t> seenLr; // T535
        if (ctx.r4.u32 == f.r3.u32 && seenLr.insert(uint32_t(ctx.lr)).second) // T535
            fprintf(stderr, "[t535] P1 hero pushed by lr %08X t %.2f\n", uint32_t(ctx.lr), Now() - t535pressAt); // T535
    } // T535
    __imp__sub_824B7830(ctx, base); // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_82C1B940); // T535
PPC_FUNC(sub_82C1B940) // T535
{ // T535
    const uint32_t beh = ctx.r3.u32, r4 = ctx.r4.u32; // T535
    __imp__sub_82C1B940(ctx, base); // T535
    static std::map<uint32_t, double> at; // T535
    if (Now() - at[beh] > 3)
    {
        at[beh] = Now();
        fprintf(stderr, "[t535] xpbar beh %08X player %d hudFor %d frac %.3f shown %.3f r4 %u\n", beh,
            int32_t(W(beh + 8)), t_hudFor, F(beh + 36), F(beh + 40), r4 & 0xFF);
    } // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_8295DC80); // T535
PPC_FUNC(sub_8295DC80) // T535
{ // T535
    const uint32_t r4 = ctx.r4.u32, r7 = ctx.r7.u32, r8 = ctx.r8.u32; // T535
    fprintf(stderr, "[t535] projectile spawn r4 %08X (%08X) r7 %08X r8 %08X lr %08X t %.1f\n", r4,
        r4 > 0x10000 ? W(r4) : 0, r7, r8, uint32_t(ctx.lr), Now()); // T535
    __imp__sub_8295DC80(ctx, base); // T535
    fprintf(stderr, "[t535] projectile spawned %08X\n", ctx.r3.u32); // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_82976450); // T535
PPC_FUNC(sub_82976450) // T535
{ // T535
    static std::map<uint32_t, uint32_t> seen; // T535
    const uint32_t h = ctx.r3.u32, st = (W(h + 272) & 1) | (W(h + 268) != 0 ? 2 : 0); // T535
    if (seen[h] != st) // T535
    { // T535
        seen[h] = st; // T535
        fprintf(stderr, "[t535] forward hero %08X bit %u handle %08X t %.1f\n", h, st & 1, W(h + 268), Now()); // T535
    } // T535
    __imp__sub_82976450(ctx, base); // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_82A14CC8); // T535
PPC_FUNC(sub_82A14CC8) // T535
{ // T535
    static std::map<uint32_t, double> at; // T535
    if (Now() - at[ctx.r4.u32] > 2) // T535
    { // T535
        at[ctx.r4.u32] = Now(); // T535
        char fns[200] = {}; // T535
        size_t at0 = 0; // T535
        const uint32_t l76 = W(ctx.r3.u32 + 76); // T535
        for (uint32_t nd = l76 ? W(l76 + 8) : 0, k = 0; nd != 0 && k < 12; nd = W(nd), k++) // T535
            at0 += size_t(snprintf(fns + at0, sizeof(fns) - at0, " %08X/%08X", W(nd + 8), W(nd + 4))); // T535
        if (l76 && (ctx.r4.u32 == g_extra[0].hero || ctx.r4.u32 == g_extra[1].hero || W(ctx.r4.u32 + 1032) < 2)) // T535
            fprintf(
                stderr, "[t535] interact fwd hero %08X player %u:%s\n", ctx.r4.u32, W(ctx.r4.u32 + 1032), fns); // T535
    } // T535
    __imp__sub_82A14CC8(ctx, base); // T535
} // T535
PPC_FUNC_IMPL(__imp__sub_8266E840); // T535
PPC_FUNC(sub_8266E840)
{ // T535
    if (t535inHp)
        t535played = true; // T535
    __imp__sub_8266E840(ctx, base); // T535
} // T535
namespace
{
    void T535Nat(PPCContext& ctx, uint32_t fn)
    { // T535
        if (!sfplayers::FourPlayers() || t535presses == 0 || Now() - t535pressAt > 15)
            return; // T535
        const uint32_t a = W(ctx.r3.u32 + 12);
        uint32_t obj = 0;
        if (a != 0)
        {
            PPCContext g = ctx;
            g.r3.u64 = a;
            CallGuest(g, 0x824B7B18);
            obj = g.r3.u32;
        } // T535
        static std::set<std::tuple<uint64_t, uint32_t, int>> seen;
        static std::mutex mu;
        std::lock_guard<std::mutex> lk(mu); // T535
        if (seen.size() < 6000 && seen.insert({ (uint64_t(fn) << 32) | obj, a ? W(a + 24) : 0, t535presses }).second)
            fprintf(stderr, "[t535] nat%d p%u %08X obj %08X vt %08X arg1 %08X t %.1f\n", t535presses, t535pressPlayer,
                fn, obj, obj ? W(obj) : 0, a ? W(a + 24) : 0, Now() - t535pressAt); // T535
    }
} // T535
PPC_FUNC_IMPL(__imp__sub_82650300); // T535
PPC_FUNC(sub_82650300)
{ // T535
    T535Nat(ctx, 0x82650300);
    __imp__sub_82650300(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_826503C0); // T535
PPC_FUNC(sub_826503C0)
{ // T535
    T535Nat(ctx, 0x826503C0);
    __imp__sub_826503C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82650480); // T535
PPC_FUNC(sub_82650480)
{ // T535
    T535Nat(ctx, 0x82650480);
    __imp__sub_82650480(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82650530); // T535
PPC_FUNC(sub_82650530)
{ // T535
    T535Nat(ctx, 0x82650530);
    __imp__sub_82650530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_826505E0); // T535
PPC_FUNC(sub_826505E0)
{ // T535
    T535Nat(ctx, 0x826505E0);
    __imp__sub_826505E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82650660); // T535
PPC_FUNC(sub_82650660)
{ // T535
    T535Nat(ctx, 0x82650660);
    __imp__sub_82650660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82650710); // T535
PPC_FUNC(sub_82650710)
{ // T535
    T535Nat(ctx, 0x82650710);
    __imp__sub_82650710(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270BB48);
PPC_FUNC(sub_8270BB48)
{
    T535Nat(ctx, 0x8270BB48);
    __imp__sub_8270BB48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270BB80);
PPC_FUNC(sub_8270BB80)
{
    T535Nat(ctx, 0x8270BB80);
    __imp__sub_8270BB80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270BBB8);
PPC_FUNC(sub_8270BBB8)
{
    T535Nat(ctx, 0x8270BBB8);
    __imp__sub_8270BBB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270BC18);
PPC_FUNC(sub_8270BC18)
{
    T535Nat(ctx, 0x8270BC18);
    __imp__sub_8270BC18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270BC80);
PPC_FUNC(sub_8270BC80)
{
    T535Nat(ctx, 0x8270BC80);
    __imp__sub_8270BC80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270BD28);
PPC_FUNC(sub_8270BD28)
{
    T535Nat(ctx, 0x8270BD28);
    __imp__sub_8270BD28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C168);
PPC_FUNC(sub_8270C168)
{
    T535Nat(ctx, 0x8270C168);
    __imp__sub_8270C168(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C1A8);
PPC_FUNC(sub_8270C1A8)
{
    T535Nat(ctx, 0x8270C1A8);
    __imp__sub_8270C1A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C1E0);
PPC_FUNC(sub_8270C1E0)
{
    T535Nat(ctx, 0x8270C1E0);
    __imp__sub_8270C1E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C290);
PPC_FUNC(sub_8270C290)
{
    T535Nat(ctx, 0x8270C290);
    __imp__sub_8270C290(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C430);
PPC_FUNC(sub_8270C430)
{
    T535Nat(ctx, 0x8270C430);
    __imp__sub_8270C430(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C4F8);
PPC_FUNC(sub_8270C4F8)
{
    T535Nat(ctx, 0x8270C4F8);
    __imp__sub_8270C4F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C5A8);
PPC_FUNC(sub_8270C5A8)
{
    T535Nat(ctx, 0x8270C5A8);
    __imp__sub_8270C5A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C660);
PPC_FUNC(sub_8270C660)
{
    T535Nat(ctx, 0x8270C660);
    __imp__sub_8270C660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C718);
PPC_FUNC(sub_8270C718)
{
    T535Nat(ctx, 0x8270C718);
    __imp__sub_8270C718(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C7C8);
PPC_FUNC(sub_8270C7C8)
{
    T535Nat(ctx, 0x8270C7C8);
    __imp__sub_8270C7C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C838);
PPC_FUNC(sub_8270C838)
{
    T535Nat(ctx, 0x8270C838);
    __imp__sub_8270C838(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C8A8);
PPC_FUNC(sub_8270C8A8)
{
    T535Nat(ctx, 0x8270C8A8);
    __imp__sub_8270C8A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C920);
PPC_FUNC(sub_8270C920)
{
    T535Nat(ctx, 0x8270C920);
    __imp__sub_8270C920(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270C9C0);
PPC_FUNC(sub_8270C9C0)
{
    T535Nat(ctx, 0x8270C9C0);
    __imp__sub_8270C9C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270CA20);
PPC_FUNC(sub_8270CA20)
{
    T535Nat(ctx, 0x8270CA20);
    __imp__sub_8270CA20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270CDE0);
PPC_FUNC(sub_8270CDE0)
{
    T535Nat(ctx, 0x8270CDE0);
    __imp__sub_8270CDE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270CF00);
PPC_FUNC(sub_8270CF00)
{
    T535Nat(ctx, 0x8270CF00);
    __imp__sub_8270CF00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270D080);
PPC_FUNC(sub_8270D080)
{
    T535Nat(ctx, 0x8270D080);
    __imp__sub_8270D080(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270D200);
PPC_FUNC(sub_8270D200)
{
    T535Nat(ctx, 0x8270D200);
    __imp__sub_8270D200(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8270D380);
PPC_FUNC(sub_8270D380)
{
    T535Nat(ctx, 0x8270D380);
    __imp__sub_8270D380(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82712218);
PPC_FUNC(sub_82712218)
{
    T535Nat(ctx, 0x82712218);
    __imp__sub_82712218(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82712378);
PPC_FUNC(sub_82712378)
{
    T535Nat(ctx, 0x82712378);
    __imp__sub_82712378(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827159B0);
PPC_FUNC(sub_827159B0)
{
    T535Nat(ctx, 0x827159B0);
    __imp__sub_827159B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715A28);
PPC_FUNC(sub_82715A28)
{
    T535Nat(ctx, 0x82715A28);
    __imp__sub_82715A28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715AC8);
PPC_FUNC(sub_82715AC8)
{
    T535Nat(ctx, 0x82715AC8);
    __imp__sub_82715AC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715B00);
PPC_FUNC(sub_82715B00)
{
    T535Nat(ctx, 0x82715B00);
    __imp__sub_82715B00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715B38);
PPC_FUNC(sub_82715B38)
{
    T535Nat(ctx, 0x82715B38);
    __imp__sub_82715B38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715B70);
PPC_FUNC(sub_82715B70)
{
    T535Nat(ctx, 0x82715B70);
    __imp__sub_82715B70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715C50);
PPC_FUNC(sub_82715C50)
{
    T535Nat(ctx, 0x82715C50);
    __imp__sub_82715C50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715CB0);
PPC_FUNC(sub_82715CB0)
{
    T535Nat(ctx, 0x82715CB0);
    __imp__sub_82715CB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715D10);
PPC_FUNC(sub_82715D10)
{
    T535Nat(ctx, 0x82715D10);
    __imp__sub_82715D10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715D70);
PPC_FUNC(sub_82715D70)
{
    T535Nat(ctx, 0x82715D70);
    __imp__sub_82715D70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715DA8);
PPC_FUNC(sub_82715DA8)
{
    T535Nat(ctx, 0x82715DA8);
    __imp__sub_82715DA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715DE8);
PPC_FUNC(sub_82715DE8)
{
    T535Nat(ctx, 0x82715DE8);
    __imp__sub_82715DE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715E68);
PPC_FUNC(sub_82715E68)
{
    T535Nat(ctx, 0x82715E68);
    __imp__sub_82715E68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715EC8);
PPC_FUNC(sub_82715EC8)
{
    T535Nat(ctx, 0x82715EC8);
    __imp__sub_82715EC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715F30);
PPC_FUNC(sub_82715F30)
{
    T535Nat(ctx, 0x82715F30);
    __imp__sub_82715F30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82715FC8);
PPC_FUNC(sub_82715FC8)
{
    T535Nat(ctx, 0x82715FC8);
    __imp__sub_82715FC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716040);
PPC_FUNC(sub_82716040)
{
    T535Nat(ctx, 0x82716040);
    __imp__sub_82716040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716078);
PPC_FUNC(sub_82716078)
{
    T535Nat(ctx, 0x82716078);
    __imp__sub_82716078(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827160E0);
PPC_FUNC(sub_827160E0)
{
    T535Nat(ctx, 0x827160E0);
    __imp__sub_827160E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716188);
PPC_FUNC(sub_82716188)
{
    T535Nat(ctx, 0x82716188);
    __imp__sub_82716188(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716230);
PPC_FUNC(sub_82716230)
{
    T535Nat(ctx, 0x82716230);
    __imp__sub_82716230(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827162D8);
PPC_FUNC(sub_827162D8)
{
    T535Nat(ctx, 0x827162D8);
    __imp__sub_827162D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827163E0);
PPC_FUNC(sub_827163E0)
{
    T535Nat(ctx, 0x827163E0);
    __imp__sub_827163E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716480);
PPC_FUNC(sub_82716480)
{
    T535Nat(ctx, 0x82716480);
    __imp__sub_82716480(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716520);
PPC_FUNC(sub_82716520)
{
    T535Nat(ctx, 0x82716520);
    __imp__sub_82716520(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827165C0);
PPC_FUNC(sub_827165C0)
{
    T535Nat(ctx, 0x827165C0);
    __imp__sub_827165C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716638);
PPC_FUNC(sub_82716638)
{
    T535Nat(ctx, 0x82716638);
    __imp__sub_82716638(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827166E0);
PPC_FUNC(sub_827166E0)
{
    T535Nat(ctx, 0x827166E0);
    __imp__sub_827166E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716788);
PPC_FUNC(sub_82716788)
{
    T535Nat(ctx, 0x82716788);
    __imp__sub_82716788(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716830);
PPC_FUNC(sub_82716830)
{
    T535Nat(ctx, 0x82716830);
    __imp__sub_82716830(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827168D8);
PPC_FUNC(sub_827168D8)
{
    T535Nat(ctx, 0x827168D8);
    __imp__sub_827168D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716980);
PPC_FUNC(sub_82716980)
{
    T535Nat(ctx, 0x82716980);
    __imp__sub_82716980(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716A40);
PPC_FUNC(sub_82716A40)
{
    T535Nat(ctx, 0x82716A40);
    __imp__sub_82716A40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716AE8);
PPC_FUNC(sub_82716AE8)
{
    T535Nat(ctx, 0x82716AE8);
    __imp__sub_82716AE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716B90);
PPC_FUNC(sub_82716B90)
{
    T535Nat(ctx, 0x82716B90);
    __imp__sub_82716B90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716C30);
PPC_FUNC(sub_82716C30)
{
    T535Nat(ctx, 0x82716C30);
    __imp__sub_82716C30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716C68);
PPC_FUNC(sub_82716C68)
{
    T535Nat(ctx, 0x82716C68);
    __imp__sub_82716C68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716CA8);
PPC_FUNC(sub_82716CA8)
{
    T535Nat(ctx, 0x82716CA8);
    __imp__sub_82716CA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716D50);
PPC_FUNC(sub_82716D50)
{
    T535Nat(ctx, 0x82716D50);
    __imp__sub_82716D50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716DF0);
PPC_FUNC(sub_82716DF0)
{
    T535Nat(ctx, 0x82716DF0);
    __imp__sub_82716DF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716E50);
PPC_FUNC(sub_82716E50)
{
    T535Nat(ctx, 0x82716E50);
    __imp__sub_82716E50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716E88);
PPC_FUNC(sub_82716E88)
{
    T535Nat(ctx, 0x82716E88);
    __imp__sub_82716E88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716EF8);
PPC_FUNC(sub_82716EF8)
{
    T535Nat(ctx, 0x82716EF8);
    __imp__sub_82716EF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716F38);
PPC_FUNC(sub_82716F38)
{
    T535Nat(ctx, 0x82716F38);
    __imp__sub_82716F38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82716FA0);
PPC_FUNC(sub_82716FA0)
{
    T535Nat(ctx, 0x82716FA0);
    __imp__sub_82716FA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717040);
PPC_FUNC(sub_82717040)
{
    T535Nat(ctx, 0x82717040);
    __imp__sub_82717040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827170A8);
PPC_FUNC(sub_827170A8)
{
    T535Nat(ctx, 0x827170A8);
    __imp__sub_827170A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717150);
PPC_FUNC(sub_82717150)
{
    T535Nat(ctx, 0x82717150);
    __imp__sub_82717150(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827171F8);
PPC_FUNC(sub_827171F8)
{
    T535Nat(ctx, 0x827171F8);
    __imp__sub_827171F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827172A0);
PPC_FUNC(sub_827172A0)
{
    T535Nat(ctx, 0x827172A0);
    __imp__sub_827172A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717340);
PPC_FUNC(sub_82717340)
{
    T535Nat(ctx, 0x82717340);
    __imp__sub_82717340(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827173A0);
PPC_FUNC(sub_827173A0)
{
    T535Nat(ctx, 0x827173A0);
    __imp__sub_827173A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827173D8);
PPC_FUNC(sub_827173D8)
{
    T535Nat(ctx, 0x827173D8);
    __imp__sub_827173D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717440);
PPC_FUNC(sub_82717440)
{
    T535Nat(ctx, 0x82717440);
    __imp__sub_82717440(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827174E0);
PPC_FUNC(sub_827174E0)
{
    T535Nat(ctx, 0x827174E0);
    __imp__sub_827174E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717578);
PPC_FUNC(sub_82717578)
{
    T535Nat(ctx, 0x82717578);
    __imp__sub_82717578(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827175D8);
PPC_FUNC(sub_827175D8)
{
    T535Nat(ctx, 0x827175D8);
    __imp__sub_827175D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717678);
PPC_FUNC(sub_82717678)
{
    T535Nat(ctx, 0x82717678);
    __imp__sub_82717678(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717710);
PPC_FUNC(sub_82717710)
{
    T535Nat(ctx, 0x82717710);
    __imp__sub_82717710(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717BD0);
PPC_FUNC(sub_82717BD0)
{
    T535Nat(ctx, 0x82717BD0);
    __imp__sub_82717BD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717C30);
PPC_FUNC(sub_82717C30)
{
    T535Nat(ctx, 0x82717C30);
    __imp__sub_82717C30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717C90);
PPC_FUNC(sub_82717C90)
{
    T535Nat(ctx, 0x82717C90);
    __imp__sub_82717C90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717CF0);
PPC_FUNC(sub_82717CF0)
{
    T535Nat(ctx, 0x82717CF0);
    __imp__sub_82717CF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82717FB8);
PPC_FUNC(sub_82717FB8)
{
    T535Nat(ctx, 0x82717FB8);
    __imp__sub_82717FB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718078);
PPC_FUNC(sub_82718078)
{
    T535Nat(ctx, 0x82718078);
    __imp__sub_82718078(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718148);
PPC_FUNC(sub_82718148)
{
    T535Nat(ctx, 0x82718148);
    __imp__sub_82718148(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827181B0);
PPC_FUNC(sub_827181B0)
{
    T535Nat(ctx, 0x827181B0);
    __imp__sub_827181B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718268);
PPC_FUNC(sub_82718268)
{
    T535Nat(ctx, 0x82718268);
    __imp__sub_82718268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827182A8);
PPC_FUNC(sub_827182A8)
{
    T535Nat(ctx, 0x827182A8);
    __imp__sub_827182A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718348);
PPC_FUNC(sub_82718348)
{
    T535Nat(ctx, 0x82718348);
    __imp__sub_82718348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827183B0);
PPC_FUNC(sub_827183B0)
{
    T535Nat(ctx, 0x827183B0);
    __imp__sub_827183B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718460);
PPC_FUNC(sub_82718460)
{
    T535Nat(ctx, 0x82718460);
    __imp__sub_82718460(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827184A0);
PPC_FUNC(sub_827184A0)
{
    T535Nat(ctx, 0x827184A0);
    __imp__sub_827184A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718548);
PPC_FUNC(sub_82718548)
{
    T535Nat(ctx, 0x82718548);
    __imp__sub_82718548(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827185F0);
PPC_FUNC(sub_827185F0)
{
    T535Nat(ctx, 0x827185F0);
    __imp__sub_827185F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718698);
PPC_FUNC(sub_82718698)
{
    T535Nat(ctx, 0x82718698);
    __imp__sub_82718698(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718738);
PPC_FUNC(sub_82718738)
{
    T535Nat(ctx, 0x82718738);
    __imp__sub_82718738(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827187D8);
PPC_FUNC(sub_827187D8)
{
    T535Nat(ctx, 0x827187D8);
    __imp__sub_827187D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718BA0);
PPC_FUNC(sub_82718BA0)
{
    T535Nat(ctx, 0x82718BA0);
    __imp__sub_82718BA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718C40);
PPC_FUNC(sub_82718C40)
{
    T535Nat(ctx, 0x82718C40);
    __imp__sub_82718C40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718C78);
PPC_FUNC(sub_82718C78)
{
    T535Nat(ctx, 0x82718C78);
    __imp__sub_82718C78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718CD0);
PPC_FUNC(sub_82718CD0)
{
    T535Nat(ctx, 0x82718CD0);
    __imp__sub_82718CD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718D30);
PPC_FUNC(sub_82718D30)
{
    T535Nat(ctx, 0x82718D30);
    __imp__sub_82718D30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82718D98);
PPC_FUNC(sub_82718D98)
{
    T535Nat(ctx, 0x82718D98);
    __imp__sub_82718D98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719048);
PPC_FUNC(sub_82719048)
{
    T535Nat(ctx, 0x82719048);
    __imp__sub_82719048(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827190E8);
PPC_FUNC(sub_827190E8)
{
    T535Nat(ctx, 0x827190E8);
    __imp__sub_827190E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719188);
PPC_FUNC(sub_82719188)
{
    T535Nat(ctx, 0x82719188);
    __imp__sub_82719188(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719228);
PPC_FUNC(sub_82719228)
{
    T535Nat(ctx, 0x82719228);
    __imp__sub_82719228(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827192C0);
PPC_FUNC(sub_827192C0)
{
    T535Nat(ctx, 0x827192C0);
    __imp__sub_827192C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719330);
PPC_FUNC(sub_82719330)
{
    T535Nat(ctx, 0x82719330);
    __imp__sub_82719330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827193D0);
PPC_FUNC(sub_827193D0)
{
    T535Nat(ctx, 0x827193D0);
    __imp__sub_827193D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719470);
PPC_FUNC(sub_82719470)
{
    T535Nat(ctx, 0x82719470);
    __imp__sub_82719470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719510);
PPC_FUNC(sub_82719510)
{
    T535Nat(ctx, 0x82719510);
    __imp__sub_82719510(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827195B0);
PPC_FUNC(sub_827195B0)
{
    T535Nat(ctx, 0x827195B0);
    __imp__sub_827195B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719650);
PPC_FUNC(sub_82719650)
{
    T535Nat(ctx, 0x82719650);
    __imp__sub_82719650(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827196F0);
PPC_FUNC(sub_827196F0)
{
    T535Nat(ctx, 0x827196F0);
    __imp__sub_827196F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827197B0);
PPC_FUNC(sub_827197B0)
{
    T535Nat(ctx, 0x827197B0);
    __imp__sub_827197B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719860);
PPC_FUNC(sub_82719860)
{
    T535Nat(ctx, 0x82719860);
    __imp__sub_82719860(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719F48);
PPC_FUNC(sub_82719F48)
{
    T535Nat(ctx, 0x82719F48);
    __imp__sub_82719F48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82719FB0);
PPC_FUNC(sub_82719FB0)
{
    T535Nat(ctx, 0x82719FB0);
    __imp__sub_82719FB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8271A690);
PPC_FUNC(sub_8271A690)
{
    T535Nat(ctx, 0x8271A690);
    __imp__sub_8271A690(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8271A7C8);
PPC_FUNC(sub_8271A7C8)
{
    T535Nat(ctx, 0x8271A7C8);
    __imp__sub_8271A7C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8271AA20);
PPC_FUNC(sub_8271AA20)
{
    T535Nat(ctx, 0x8271AA20);
    __imp__sub_8271AA20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8271FA50);
PPC_FUNC(sub_8271FA50)
{
    T535Nat(ctx, 0x8271FA50);
    __imp__sub_8271FA50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8271FBD0);
PPC_FUNC(sub_8271FBD0)
{
    T535Nat(ctx, 0x8271FBD0);
    __imp__sub_8271FBD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82726CC0);
PPC_FUNC(sub_82726CC0)
{
    T535Nat(ctx, 0x82726CC0);
    __imp__sub_82726CC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82726D70);
PPC_FUNC(sub_82726D70)
{
    T535Nat(ctx, 0x82726D70);
    __imp__sub_82726D70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82726E20);
PPC_FUNC(sub_82726E20)
{
    T535Nat(ctx, 0x82726E20);
    __imp__sub_82726E20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82726FF8);
PPC_FUNC(sub_82726FF8)
{
    T535Nat(ctx, 0x82726FF8);
    __imp__sub_82726FF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827270A0);
PPC_FUNC(sub_827270A0)
{
    T535Nat(ctx, 0x827270A0);
    __imp__sub_827270A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727140);
PPC_FUNC(sub_82727140)
{
    T535Nat(ctx, 0x82727140);
    __imp__sub_82727140(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827271A0);
PPC_FUNC(sub_827271A0)
{
    T535Nat(ctx, 0x827271A0);
    __imp__sub_827271A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727208);
PPC_FUNC(sub_82727208)
{
    T535Nat(ctx, 0x82727208);
    __imp__sub_82727208(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827272B0);
PPC_FUNC(sub_827272B0)
{
    T535Nat(ctx, 0x827272B0);
    __imp__sub_827272B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727348);
PPC_FUNC(sub_82727348)
{
    T535Nat(ctx, 0x82727348);
    __imp__sub_82727348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727380);
PPC_FUNC(sub_82727380)
{
    T535Nat(ctx, 0x82727380);
    __imp__sub_82727380(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827273B8);
PPC_FUNC(sub_827273B8)
{
    T535Nat(ctx, 0x827273B8);
    __imp__sub_827273B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827273F0);
PPC_FUNC(sub_827273F0)
{
    T535Nat(ctx, 0x827273F0);
    __imp__sub_827273F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727428);
PPC_FUNC(sub_82727428)
{
    T535Nat(ctx, 0x82727428);
    __imp__sub_82727428(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727460);
PPC_FUNC(sub_82727460)
{
    T535Nat(ctx, 0x82727460);
    __imp__sub_82727460(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727498);
PPC_FUNC(sub_82727498)
{
    T535Nat(ctx, 0x82727498);
    __imp__sub_82727498(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827274F8);
PPC_FUNC(sub_827274F8)
{
    T535Nat(ctx, 0x827274F8);
    __imp__sub_827274F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727530);
PPC_FUNC(sub_82727530)
{
    T535Nat(ctx, 0x82727530);
    __imp__sub_82727530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827277C8);
PPC_FUNC(sub_827277C8)
{
    T535Nat(ctx, 0x827277C8);
    __imp__sub_827277C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727A48);
PPC_FUNC(sub_82727A48)
{
    T535Nat(ctx, 0x82727A48);
    __imp__sub_82727A48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727E28);
PPC_FUNC(sub_82727E28)
{
    T535Nat(ctx, 0x82727E28);
    __imp__sub_82727E28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727E68);
PPC_FUNC(sub_82727E68)
{
    T535Nat(ctx, 0x82727E68);
    __imp__sub_82727E68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727EF8);
PPC_FUNC(sub_82727EF8)
{
    T535Nat(ctx, 0x82727EF8);
    __imp__sub_82727EF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727F30);
PPC_FUNC(sub_82727F30)
{
    T535Nat(ctx, 0x82727F30);
    __imp__sub_82727F30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82727FF8);
PPC_FUNC(sub_82727FF8)
{
    T535Nat(ctx, 0x82727FF8);
    __imp__sub_82727FF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82728058);
PPC_FUNC(sub_82728058)
{
    T535Nat(ctx, 0x82728058);
    __imp__sub_82728058(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82728090);
PPC_FUNC(sub_82728090)
{
    T535Nat(ctx, 0x82728090);
    __imp__sub_82728090(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827280F0);
PPC_FUNC(sub_827280F0)
{
    T535Nat(ctx, 0x827280F0);
    __imp__sub_827280F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827288D0);
PPC_FUNC(sub_827288D0)
{
    T535Nat(ctx, 0x827288D0);
    __imp__sub_827288D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82728938);
PPC_FUNC(sub_82728938)
{
    T535Nat(ctx, 0x82728938);
    __imp__sub_82728938(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82728998);
PPC_FUNC(sub_82728998)
{
    T535Nat(ctx, 0x82728998);
    __imp__sub_82728998(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82728A00);
PPC_FUNC(sub_82728A00)
{
    T535Nat(ctx, 0x82728A00);
    __imp__sub_82728A00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82728E40);
PPC_FUNC(sub_82728E40)
{
    T535Nat(ctx, 0x82728E40);
    __imp__sub_82728E40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82728FA0);
PPC_FUNC(sub_82728FA0)
{
    T535Nat(ctx, 0x82728FA0);
    __imp__sub_82728FA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732278);
PPC_FUNC(sub_82732278)
{
    T535Nat(ctx, 0x82732278);
    __imp__sub_82732278(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827322E8);
PPC_FUNC(sub_827322E8)
{
    T535Nat(ctx, 0x827322E8);
    __imp__sub_827322E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732348);
PPC_FUNC(sub_82732348)
{
    T535Nat(ctx, 0x82732348);
    __imp__sub_82732348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827323A8);
PPC_FUNC(sub_827323A8)
{
    T535Nat(ctx, 0x827323A8);
    __imp__sub_827323A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732408);
PPC_FUNC(sub_82732408)
{
    T535Nat(ctx, 0x82732408);
    __imp__sub_82732408(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732470);
PPC_FUNC(sub_82732470)
{
    T535Nat(ctx, 0x82732470);
    __imp__sub_82732470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732518);
PPC_FUNC(sub_82732518)
{
    T535Nat(ctx, 0x82732518);
    __imp__sub_82732518(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827325B0);
PPC_FUNC(sub_827325B0)
{
    T535Nat(ctx, 0x827325B0);
    __imp__sub_827325B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732610);
PPC_FUNC(sub_82732610)
{
    T535Nat(ctx, 0x82732610);
    __imp__sub_82732610(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732E08);
PPC_FUNC(sub_82732E08)
{
    T535Nat(ctx, 0x82732E08);
    __imp__sub_82732E08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732E70);
PPC_FUNC(sub_82732E70)
{
    T535Nat(ctx, 0x82732E70);
    __imp__sub_82732E70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732ED8);
PPC_FUNC(sub_82732ED8)
{
    T535Nat(ctx, 0x82732ED8);
    __imp__sub_82732ED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82732FD0);
PPC_FUNC(sub_82732FD0)
{
    T535Nat(ctx, 0x82732FD0);
    __imp__sub_82732FD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733008);
PPC_FUNC(sub_82733008)
{
    T535Nat(ctx, 0x82733008);
    __imp__sub_82733008(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733040);
PPC_FUNC(sub_82733040)
{
    T535Nat(ctx, 0x82733040);
    __imp__sub_82733040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733078);
PPC_FUNC(sub_82733078)
{
    T535Nat(ctx, 0x82733078);
    __imp__sub_82733078(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827330B0);
PPC_FUNC(sub_827330B0)
{
    T535Nat(ctx, 0x827330B0);
    __imp__sub_827330B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827331A8);
PPC_FUNC(sub_827331A8)
{
    T535Nat(ctx, 0x827331A8);
    __imp__sub_827331A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827331E0);
PPC_FUNC(sub_827331E0)
{
    T535Nat(ctx, 0x827331E0);
    __imp__sub_827331E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733248);
PPC_FUNC(sub_82733248)
{
    T535Nat(ctx, 0x82733248);
    __imp__sub_82733248(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827332A8);
PPC_FUNC(sub_827332A8)
{
    T535Nat(ctx, 0x827332A8);
    __imp__sub_827332A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733308);
PPC_FUNC(sub_82733308)
{
    T535Nat(ctx, 0x82733308);
    __imp__sub_82733308(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733370);
PPC_FUNC(sub_82733370)
{
    T535Nat(ctx, 0x82733370);
    __imp__sub_82733370(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733680);
PPC_FUNC(sub_82733680)
{
    T535Nat(ctx, 0x82733680);
    __imp__sub_82733680(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827336E0);
PPC_FUNC(sub_827336E0)
{
    T535Nat(ctx, 0x827336E0);
    __imp__sub_827336E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733748);
PPC_FUNC(sub_82733748)
{
    T535Nat(ctx, 0x82733748);
    __imp__sub_82733748(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827337E8);
PPC_FUNC(sub_827337E8)
{
    T535Nat(ctx, 0x827337E8);
    __imp__sub_827337E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733850);
PPC_FUNC(sub_82733850)
{
    T535Nat(ctx, 0x82733850);
    __imp__sub_82733850(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827338F0);
PPC_FUNC(sub_827338F0)
{
    T535Nat(ctx, 0x827338F0);
    __imp__sub_827338F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733958);
PPC_FUNC(sub_82733958)
{
    T535Nat(ctx, 0x82733958);
    __imp__sub_82733958(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827339F8);
PPC_FUNC(sub_827339F8)
{
    T535Nat(ctx, 0x827339F8);
    __imp__sub_827339F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733A58);
PPC_FUNC(sub_82733A58)
{
    T535Nat(ctx, 0x82733A58);
    __imp__sub_82733A58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733AF0);
PPC_FUNC(sub_82733AF0)
{
    T535Nat(ctx, 0x82733AF0);
    __imp__sub_82733AF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733B78);
PPC_FUNC(sub_82733B78)
{
    T535Nat(ctx, 0x82733B78);
    __imp__sub_82733B78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733CA0);
PPC_FUNC(sub_82733CA0)
{
    T535Nat(ctx, 0x82733CA0);
    __imp__sub_82733CA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733D40);
PPC_FUNC(sub_82733D40)
{
    T535Nat(ctx, 0x82733D40);
    __imp__sub_82733D40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82733DA0);
PPC_FUNC(sub_82733DA0)
{
    T535Nat(ctx, 0x82733DA0);
    __imp__sub_82733DA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82734598);
PPC_FUNC(sub_82734598)
{
    T535Nat(ctx, 0x82734598);
    __imp__sub_82734598(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827345D0);
PPC_FUNC(sub_827345D0)
{
    T535Nat(ctx, 0x827345D0);
    __imp__sub_827345D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82734638);
PPC_FUNC(sub_82734638)
{
    T535Nat(ctx, 0x82734638);
    __imp__sub_82734638(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827348C0);
PPC_FUNC(sub_827348C0)
{
    T535Nat(ctx, 0x827348C0);
    __imp__sub_827348C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82734988);
PPC_FUNC(sub_82734988)
{
    T535Nat(ctx, 0x82734988);
    __imp__sub_82734988(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82734AD8);
PPC_FUNC(sub_82734AD8)
{
    T535Nat(ctx, 0x82734AD8);
    __imp__sub_82734AD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82734BD8);
PPC_FUNC(sub_82734BD8)
{
    T535Nat(ctx, 0x82734BD8);
    __imp__sub_82734BD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82735070);
PPC_FUNC(sub_82735070)
{
    T535Nat(ctx, 0x82735070);
    __imp__sub_82735070(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82736D00);
PPC_FUNC(sub_82736D00)
{
    T535Nat(ctx, 0x82736D00);
    __imp__sub_82736D00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82736E80);
PPC_FUNC(sub_82736E80)
{
    T535Nat(ctx, 0x82736E80);
    __imp__sub_82736E80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827370F8);
PPC_FUNC(sub_827370F8)
{
    T535Nat(ctx, 0x827370F8);
    __imp__sub_827370F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82737278);
PPC_FUNC(sub_82737278)
{
    T535Nat(ctx, 0x82737278);
    __imp__sub_82737278(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82740E10);
PPC_FUNC(sub_82740E10)
{
    T535Nat(ctx, 0x82740E10);
    __imp__sub_82740E10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82740F90);
PPC_FUNC(sub_82740F90)
{
    T535Nat(ctx, 0x82740F90);
    __imp__sub_82740F90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827487D8);
PPC_FUNC(sub_827487D8)
{
    T535Nat(ctx, 0x827487D8);
    __imp__sub_827487D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274E6A8);
PPC_FUNC(sub_8274E6A8)
{
    T535Nat(ctx, 0x8274E6A8);
    __imp__sub_8274E6A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274E708);
PPC_FUNC(sub_8274E708)
{
    T535Nat(ctx, 0x8274E708);
    __imp__sub_8274E708(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274E748);
PPC_FUNC(sub_8274E748)
{
    T535Nat(ctx, 0x8274E748);
    __imp__sub_8274E748(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274E7F0);
PPC_FUNC(sub_8274E7F0)
{
    T535Nat(ctx, 0x8274E7F0);
    __imp__sub_8274E7F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274E890);
PPC_FUNC(sub_8274E890)
{
    T535Nat(ctx, 0x8274E890);
    __imp__sub_8274E890(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274E908);
PPC_FUNC(sub_8274E908)
{
    T535Nat(ctx, 0x8274E908);
    __imp__sub_8274E908(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274E9D0);
PPC_FUNC(sub_8274E9D0)
{
    T535Nat(ctx, 0x8274E9D0);
    __imp__sub_8274E9D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EA18);
PPC_FUNC(sub_8274EA18)
{
    T535Nat(ctx, 0x8274EA18);
    __imp__sub_8274EA18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EAB8);
PPC_FUNC(sub_8274EAB8)
{
    T535Nat(ctx, 0x8274EAB8);
    __imp__sub_8274EAB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EB88);
PPC_FUNC(sub_8274EB88)
{
    T535Nat(ctx, 0x8274EB88);
    __imp__sub_8274EB88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EC08);
PPC_FUNC(sub_8274EC08)
{
    T535Nat(ctx, 0x8274EC08);
    __imp__sub_8274EC08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EC40);
PPC_FUNC(sub_8274EC40)
{
    T535Nat(ctx, 0x8274EC40);
    __imp__sub_8274EC40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274ECA0);
PPC_FUNC(sub_8274ECA0)
{
    T535Nat(ctx, 0x8274ECA0);
    __imp__sub_8274ECA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274ED08);
PPC_FUNC(sub_8274ED08)
{
    T535Nat(ctx, 0x8274ED08);
    __imp__sub_8274ED08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EDA8);
PPC_FUNC(sub_8274EDA8)
{
    T535Nat(ctx, 0x8274EDA8);
    __imp__sub_8274EDA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EE08);
PPC_FUNC(sub_8274EE08)
{
    T535Nat(ctx, 0x8274EE08);
    __imp__sub_8274EE08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EEA0);
PPC_FUNC(sub_8274EEA0)
{
    T535Nat(ctx, 0x8274EEA0);
    __imp__sub_8274EEA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274EED8);
PPC_FUNC(sub_8274EED8)
{
    T535Nat(ctx, 0x8274EED8);
    __imp__sub_8274EED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F088);
PPC_FUNC(sub_8274F088)
{
    T535Nat(ctx, 0x8274F088);
    __imp__sub_8274F088(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F130);
PPC_FUNC(sub_8274F130)
{
    T535Nat(ctx, 0x8274F130);
    __imp__sub_8274F130(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F190);
PPC_FUNC(sub_8274F190)
{
    T535Nat(ctx, 0x8274F190);
    __imp__sub_8274F190(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F1F0);
PPC_FUNC(sub_8274F1F0)
{
    T535Nat(ctx, 0x8274F1F0);
    __imp__sub_8274F1F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F258);
PPC_FUNC(sub_8274F258)
{
    T535Nat(ctx, 0x8274F258);
    __imp__sub_8274F258(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F2B8);
PPC_FUNC(sub_8274F2B8)
{
    T535Nat(ctx, 0x8274F2B8);
    __imp__sub_8274F2B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F320);
PPC_FUNC(sub_8274F320)
{
    T535Nat(ctx, 0x8274F320);
    __imp__sub_8274F320(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F380);
PPC_FUNC(sub_8274F380)
{
    T535Nat(ctx, 0x8274F380);
    __imp__sub_8274F380(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F3E8);
PPC_FUNC(sub_8274F3E8)
{
    T535Nat(ctx, 0x8274F3E8);
    __imp__sub_8274F3E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F448);
PPC_FUNC(sub_8274F448)
{
    T535Nat(ctx, 0x8274F448);
    __imp__sub_8274F448(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F4B8);
PPC_FUNC(sub_8274F4B8)
{
    T535Nat(ctx, 0x8274F4B8);
    __imp__sub_8274F4B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F560);
PPC_FUNC(sub_8274F560)
{
    T535Nat(ctx, 0x8274F560);
    __imp__sub_8274F560(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F608);
PPC_FUNC(sub_8274F608)
{
    T535Nat(ctx, 0x8274F608);
    __imp__sub_8274F608(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F6B0);
PPC_FUNC(sub_8274F6B0)
{
    T535Nat(ctx, 0x8274F6B0);
    __imp__sub_8274F6B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F758);
PPC_FUNC(sub_8274F758)
{
    T535Nat(ctx, 0x8274F758);
    __imp__sub_8274F758(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F800);
PPC_FUNC(sub_8274F800)
{
    T535Nat(ctx, 0x8274F800);
    __imp__sub_8274F800(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F8A8);
PPC_FUNC(sub_8274F8A8)
{
    T535Nat(ctx, 0x8274F8A8);
    __imp__sub_8274F8A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F950);
PPC_FUNC(sub_8274F950)
{
    T535Nat(ctx, 0x8274F950);
    __imp__sub_8274F950(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274F9F8);
PPC_FUNC(sub_8274F9F8)
{
    T535Nat(ctx, 0x8274F9F8);
    __imp__sub_8274F9F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274FDB0);
PPC_FUNC(sub_8274FDB0)
{
    T535Nat(ctx, 0x8274FDB0);
    __imp__sub_8274FDB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274FE50);
PPC_FUNC(sub_8274FE50)
{
    T535Nat(ctx, 0x8274FE50);
    __imp__sub_8274FE50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274FEB0);
PPC_FUNC(sub_8274FEB0)
{
    T535Nat(ctx, 0x8274FEB0);
    __imp__sub_8274FEB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274FF10);
PPC_FUNC(sub_8274FF10)
{
    T535Nat(ctx, 0x8274FF10);
    __imp__sub_8274FF10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8274FF78);
PPC_FUNC(sub_8274FF78)
{
    T535Nat(ctx, 0x8274FF78);
    __imp__sub_8274FF78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750040);
PPC_FUNC(sub_82750040)
{
    T535Nat(ctx, 0x82750040);
    __imp__sub_82750040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750100);
PPC_FUNC(sub_82750100)
{
    T535Nat(ctx, 0x82750100);
    __imp__sub_82750100(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750168);
PPC_FUNC(sub_82750168)
{
    T535Nat(ctx, 0x82750168);
    __imp__sub_82750168(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750210);
PPC_FUNC(sub_82750210)
{
    T535Nat(ctx, 0x82750210);
    __imp__sub_82750210(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827502D0);
PPC_FUNC(sub_827502D0)
{
    T535Nat(ctx, 0x827502D0);
    __imp__sub_827502D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750390);
PPC_FUNC(sub_82750390)
{
    T535Nat(ctx, 0x82750390);
    __imp__sub_82750390(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750438);
PPC_FUNC(sub_82750438)
{
    T535Nat(ctx, 0x82750438);
    __imp__sub_82750438(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827504E0);
PPC_FUNC(sub_827504E0)
{
    T535Nat(ctx, 0x827504E0);
    __imp__sub_827504E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750588);
PPC_FUNC(sub_82750588)
{
    T535Nat(ctx, 0x82750588);
    __imp__sub_82750588(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750630);
PPC_FUNC(sub_82750630)
{
    T535Nat(ctx, 0x82750630);
    __imp__sub_82750630(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827506D8);
PPC_FUNC(sub_827506D8)
{
    T535Nat(ctx, 0x827506D8);
    __imp__sub_827506D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750780);
PPC_FUNC(sub_82750780)
{
    T535Nat(ctx, 0x82750780);
    __imp__sub_82750780(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750828);
PPC_FUNC(sub_82750828)
{
    T535Nat(ctx, 0x82750828);
    __imp__sub_82750828(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750958);
PPC_FUNC(sub_82750958)
{
    T535Nat(ctx, 0x82750958);
    __imp__sub_82750958(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750A48);
PPC_FUNC(sub_82750A48)
{
    T535Nat(ctx, 0x82750A48);
    __imp__sub_82750A48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750AA8);
PPC_FUNC(sub_82750AA8)
{
    T535Nat(ctx, 0x82750AA8);
    __imp__sub_82750AA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750B08);
PPC_FUNC(sub_82750B08)
{
    T535Nat(ctx, 0x82750B08);
    __imp__sub_82750B08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750B40);
PPC_FUNC(sub_82750B40)
{
    T535Nat(ctx, 0x82750B40);
    __imp__sub_82750B40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750B78);
PPC_FUNC(sub_82750B78)
{
    T535Nat(ctx, 0x82750B78);
    __imp__sub_82750B78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750BB8);
PPC_FUNC(sub_82750BB8)
{
    T535Nat(ctx, 0x82750BB8);
    __imp__sub_82750BB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82750C58);
PPC_FUNC(sub_82750C58)
{
    T535Nat(ctx, 0x82750C58);
    __imp__sub_82750C58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751350);
PPC_FUNC(sub_82751350)
{
    T535Nat(ctx, 0x82751350);
    __imp__sub_82751350(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827513B0);
PPC_FUNC(sub_827513B0)
{
    T535Nat(ctx, 0x827513B0);
    __imp__sub_827513B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751410);
PPC_FUNC(sub_82751410)
{
    T535Nat(ctx, 0x82751410);
    __imp__sub_82751410(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751448);
PPC_FUNC(sub_82751448)
{
    T535Nat(ctx, 0x82751448);
    __imp__sub_82751448(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751480);
PPC_FUNC(sub_82751480)
{
    T535Nat(ctx, 0x82751480);
    __imp__sub_82751480(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827516A8);
PPC_FUNC(sub_827516A8)
{
    T535Nat(ctx, 0x827516A8);
    __imp__sub_827516A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751810);
PPC_FUNC(sub_82751810)
{
    T535Nat(ctx, 0x82751810);
    __imp__sub_82751810(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751978);
PPC_FUNC(sub_82751978)
{
    T535Nat(ctx, 0x82751978);
    __imp__sub_82751978(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751BB8);
PPC_FUNC(sub_82751BB8)
{
    T535Nat(ctx, 0x82751BB8);
    __imp__sub_82751BB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751C58);
PPC_FUNC(sub_82751C58)
{
    T535Nat(ctx, 0x82751C58);
    __imp__sub_82751C58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751C90);
PPC_FUNC(sub_82751C90)
{
    T535Nat(ctx, 0x82751C90);
    __imp__sub_82751C90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751CC8);
PPC_FUNC(sub_82751CC8)
{
    T535Nat(ctx, 0x82751CC8);
    __imp__sub_82751CC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751D28);
PPC_FUNC(sub_82751D28)
{
    T535Nat(ctx, 0x82751D28);
    __imp__sub_82751D28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751D98);
PPC_FUNC(sub_82751D98)
{
    T535Nat(ctx, 0x82751D98);
    __imp__sub_82751D98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751E28);
PPC_FUNC(sub_82751E28)
{
    T535Nat(ctx, 0x82751E28);
    __imp__sub_82751E28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751EE8);
PPC_FUNC(sub_82751EE8)
{
    T535Nat(ctx, 0x82751EE8);
    __imp__sub_82751EE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82751F88);
PPC_FUNC(sub_82751F88)
{
    T535Nat(ctx, 0x82751F88);
    __imp__sub_82751F88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82752010);
PPC_FUNC(sub_82752010)
{
    T535Nat(ctx, 0x82752010);
    __imp__sub_82752010(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82752218);
PPC_FUNC(sub_82752218)
{
    T535Nat(ctx, 0x82752218);
    __imp__sub_82752218(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82753490);
PPC_FUNC(sub_82753490)
{
    T535Nat(ctx, 0x82753490);
    __imp__sub_82753490(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82753610);
PPC_FUNC(sub_82753610)
{
    T535Nat(ctx, 0x82753610);
    __imp__sub_82753610(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82753878);
PPC_FUNC(sub_82753878)
{
    T535Nat(ctx, 0x82753878);
    __imp__sub_82753878(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827539F8);
PPC_FUNC(sub_827539F8)
{
    T535Nat(ctx, 0x827539F8);
    __imp__sub_827539F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82754520);
PPC_FUNC(sub_82754520)
{
    T535Nat(ctx, 0x82754520);
    __imp__sub_82754520(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827558A0);
PPC_FUNC(sub_827558A0)
{
    T535Nat(ctx, 0x827558A0);
    __imp__sub_827558A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82755900);
PPC_FUNC(sub_82755900)
{
    T535Nat(ctx, 0x82755900);
    __imp__sub_82755900(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8275F638);
PPC_FUNC(sub_8275F638)
{
    T535Nat(ctx, 0x8275F638);
    __imp__sub_8275F638(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82762490);
PPC_FUNC(sub_82762490)
{
    T535Nat(ctx, 0x82762490);
    __imp__sub_82762490(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827664F8);
PPC_FUNC(sub_827664F8)
{
    T535Nat(ctx, 0x827664F8);
    __imp__sub_827664F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827669B0);
PPC_FUNC(sub_827669B0)
{
    T535Nat(ctx, 0x827669B0);
    __imp__sub_827669B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827669E8);
PPC_FUNC(sub_827669E8)
{
    T535Nat(ctx, 0x827669E8);
    __imp__sub_827669E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82766A50);
PPC_FUNC(sub_82766A50)
{
    T535Nat(ctx, 0x82766A50);
    __imp__sub_82766A50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82766AE8);
PPC_FUNC(sub_82766AE8)
{
    T535Nat(ctx, 0x82766AE8);
    __imp__sub_82766AE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82766B40);
PPC_FUNC(sub_82766B40)
{
    T535Nat(ctx, 0x82766B40);
    __imp__sub_82766B40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82766BB8);
PPC_FUNC(sub_82766BB8)
{
    T535Nat(ctx, 0x82766BB8);
    __imp__sub_82766BB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82766C50);
PPC_FUNC(sub_82766C50)
{
    T535Nat(ctx, 0x82766C50);
    __imp__sub_82766C50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82766CA8);
PPC_FUNC(sub_82766CA8)
{
    T535Nat(ctx, 0x82766CA8);
    __imp__sub_82766CA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82766FD8);
PPC_FUNC(sub_82766FD8)
{
    T535Nat(ctx, 0x82766FD8);
    __imp__sub_82766FD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767078);
PPC_FUNC(sub_82767078)
{
    T535Nat(ctx, 0x82767078);
    __imp__sub_82767078(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827670D8);
PPC_FUNC(sub_827670D8)
{
    T535Nat(ctx, 0x827670D8);
    __imp__sub_827670D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767178);
PPC_FUNC(sub_82767178)
{
    T535Nat(ctx, 0x82767178);
    __imp__sub_82767178(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827671E8);
PPC_FUNC(sub_827671E8)
{
    T535Nat(ctx, 0x827671E8);
    __imp__sub_827671E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767288);
PPC_FUNC(sub_82767288)
{
    T535Nat(ctx, 0x82767288);
    __imp__sub_82767288(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767560);
PPC_FUNC(sub_82767560)
{
    T535Nat(ctx, 0x82767560);
    __imp__sub_82767560(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767598);
PPC_FUNC(sub_82767598)
{
    T535Nat(ctx, 0x82767598);
    __imp__sub_82767598(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767648);
PPC_FUNC(sub_82767648)
{
    T535Nat(ctx, 0x82767648);
    __imp__sub_82767648(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767848);
PPC_FUNC(sub_82767848)
{
    T535Nat(ctx, 0x82767848);
    __imp__sub_82767848(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767880);
PPC_FUNC(sub_82767880)
{
    T535Nat(ctx, 0x82767880);
    __imp__sub_82767880(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827678B8);
PPC_FUNC(sub_827678B8)
{
    T535Nat(ctx, 0x827678B8);
    __imp__sub_827678B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827678F8);
PPC_FUNC(sub_827678F8)
{
    T535Nat(ctx, 0x827678F8);
    __imp__sub_827678F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767A78);
PPC_FUNC(sub_82767A78)
{
    T535Nat(ctx, 0x82767A78);
    __imp__sub_82767A78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767AB0);
PPC_FUNC(sub_82767AB0)
{
    T535Nat(ctx, 0x82767AB0);
    __imp__sub_82767AB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767AE8);
PPC_FUNC(sub_82767AE8)
{
    T535Nat(ctx, 0x82767AE8);
    __imp__sub_82767AE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767B20);
PPC_FUNC(sub_82767B20)
{
    T535Nat(ctx, 0x82767B20);
    __imp__sub_82767B20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767B58);
PPC_FUNC(sub_82767B58)
{
    T535Nat(ctx, 0x82767B58);
    __imp__sub_82767B58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767BB8);
PPC_FUNC(sub_82767BB8)
{
    T535Nat(ctx, 0x82767BB8);
    __imp__sub_82767BB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767C18);
PPC_FUNC(sub_82767C18)
{
    T535Nat(ctx, 0x82767C18);
    __imp__sub_82767C18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82767C78);
PPC_FUNC(sub_82767C78)
{
    T535Nat(ctx, 0x82767C78);
    __imp__sub_82767C78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768148);
PPC_FUNC(sub_82768148)
{
    T535Nat(ctx, 0x82768148);
    __imp__sub_82768148(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827681B0);
PPC_FUNC(sub_827681B0)
{
    T535Nat(ctx, 0x827681B0);
    __imp__sub_827681B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768248);
PPC_FUNC(sub_82768248)
{
    T535Nat(ctx, 0x82768248);
    __imp__sub_82768248(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768578);
PPC_FUNC(sub_82768578)
{
    T535Nat(ctx, 0x82768578);
    __imp__sub_82768578(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768650);
PPC_FUNC(sub_82768650)
{
    T535Nat(ctx, 0x82768650);
    __imp__sub_82768650(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768A80);
PPC_FUNC(sub_82768A80)
{
    T535Nat(ctx, 0x82768A80);
    __imp__sub_82768A80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768AF0);
PPC_FUNC(sub_82768AF0)
{
    T535Nat(ctx, 0x82768AF0);
    __imp__sub_82768AF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768C70);
PPC_FUNC(sub_82768C70)
{
    T535Nat(ctx, 0x82768C70);
    __imp__sub_82768C70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768DF0);
PPC_FUNC(sub_82768DF0)
{
    T535Nat(ctx, 0x82768DF0);
    __imp__sub_82768DF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82768F70);
PPC_FUNC(sub_82768F70)
{
    T535Nat(ctx, 0x82768F70);
    __imp__sub_82768F70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827690E8);
PPC_FUNC(sub_827690E8)
{
    T535Nat(ctx, 0x827690E8);
    __imp__sub_827690E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82769148);
PPC_FUNC(sub_82769148)
{
    T535Nat(ctx, 0x82769148);
    __imp__sub_82769148(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827691A8);
PPC_FUNC(sub_827691A8)
{
    T535Nat(ctx, 0x827691A8);
    __imp__sub_827691A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82772268);
PPC_FUNC(sub_82772268)
{
    T535Nat(ctx, 0x82772268);
    __imp__sub_82772268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827723E8);
PPC_FUNC(sub_827723E8)
{
    T535Nat(ctx, 0x827723E8);
    __imp__sub_827723E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82772618);
PPC_FUNC(sub_82772618)
{
    T535Nat(ctx, 0x82772618);
    __imp__sub_82772618(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827789F8);
PPC_FUNC(sub_827789F8)
{
    T535Nat(ctx, 0x827789F8);
    __imp__sub_827789F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778A58);
PPC_FUNC(sub_82778A58)
{
    T535Nat(ctx, 0x82778A58);
    __imp__sub_82778A58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778AC0);
PPC_FUNC(sub_82778AC0)
{
    T535Nat(ctx, 0x82778AC0);
    __imp__sub_82778AC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778B68);
PPC_FUNC(sub_82778B68)
{
    T535Nat(ctx, 0x82778B68);
    __imp__sub_82778B68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778C10);
PPC_FUNC(sub_82778C10)
{
    T535Nat(ctx, 0x82778C10);
    __imp__sub_82778C10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778CB0);
PPC_FUNC(sub_82778CB0)
{
    T535Nat(ctx, 0x82778CB0);
    __imp__sub_82778CB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778D18);
PPC_FUNC(sub_82778D18)
{
    T535Nat(ctx, 0x82778D18);
    __imp__sub_82778D18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778DB8);
PPC_FUNC(sub_82778DB8)
{
    T535Nat(ctx, 0x82778DB8);
    __imp__sub_82778DB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778E18);
PPC_FUNC(sub_82778E18)
{
    T535Nat(ctx, 0x82778E18);
    __imp__sub_82778E18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778EB0);
PPC_FUNC(sub_82778EB0)
{
    T535Nat(ctx, 0x82778EB0);
    __imp__sub_82778EB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778F10);
PPC_FUNC(sub_82778F10)
{
    T535Nat(ctx, 0x82778F10);
    __imp__sub_82778F10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82778FB0);
PPC_FUNC(sub_82778FB0)
{
    T535Nat(ctx, 0x82778FB0);
    __imp__sub_82778FB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779010);
PPC_FUNC(sub_82779010)
{
    T535Nat(ctx, 0x82779010);
    __imp__sub_82779010(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827790B0);
PPC_FUNC(sub_827790B0)
{
    T535Nat(ctx, 0x827790B0);
    __imp__sub_827790B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779110);
PPC_FUNC(sub_82779110)
{
    T535Nat(ctx, 0x82779110);
    __imp__sub_82779110(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827791B0);
PPC_FUNC(sub_827791B0)
{
    T535Nat(ctx, 0x827791B0);
    __imp__sub_827791B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779208);
PPC_FUNC(sub_82779208)
{
    T535Nat(ctx, 0x82779208);
    __imp__sub_82779208(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779260);
PPC_FUNC(sub_82779260)
{
    T535Nat(ctx, 0x82779260);
    __imp__sub_82779260(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827792C0);
PPC_FUNC(sub_827792C0)
{
    T535Nat(ctx, 0x827792C0);
    __imp__sub_827792C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779320);
PPC_FUNC(sub_82779320)
{
    T535Nat(ctx, 0x82779320);
    __imp__sub_82779320(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779388);
PPC_FUNC(sub_82779388)
{
    T535Nat(ctx, 0x82779388);
    __imp__sub_82779388(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779430);
PPC_FUNC(sub_82779430)
{
    T535Nat(ctx, 0x82779430);
    __imp__sub_82779430(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827794D0);
PPC_FUNC(sub_827794D0)
{
    T535Nat(ctx, 0x827794D0);
    __imp__sub_827794D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779530);
PPC_FUNC(sub_82779530)
{
    T535Nat(ctx, 0x82779530);
    __imp__sub_82779530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779590);
PPC_FUNC(sub_82779590)
{
    T535Nat(ctx, 0x82779590);
    __imp__sub_82779590(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827795F0);
PPC_FUNC(sub_827795F0)
{
    T535Nat(ctx, 0x827795F0);
    __imp__sub_827795F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779650);
PPC_FUNC(sub_82779650)
{
    T535Nat(ctx, 0x82779650);
    __imp__sub_82779650(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827796E8);
PPC_FUNC(sub_827796E8)
{
    T535Nat(ctx, 0x827796E8);
    __imp__sub_827796E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779748);
PPC_FUNC(sub_82779748)
{
    T535Nat(ctx, 0x82779748);
    __imp__sub_82779748(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827797E0);
PPC_FUNC(sub_827797E0)
{
    T535Nat(ctx, 0x827797E0);
    __imp__sub_827797E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779840);
PPC_FUNC(sub_82779840)
{
    T535Nat(ctx, 0x82779840);
    __imp__sub_82779840(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827798D8);
PPC_FUNC(sub_827798D8)
{
    T535Nat(ctx, 0x827798D8);
    __imp__sub_827798D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779930);
PPC_FUNC(sub_82779930)
{
    T535Nat(ctx, 0x82779930);
    __imp__sub_82779930(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827799A0);
PPC_FUNC(sub_827799A0)
{
    T535Nat(ctx, 0x827799A0);
    __imp__sub_827799A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779A18);
PPC_FUNC(sub_82779A18)
{
    T535Nat(ctx, 0x82779A18);
    __imp__sub_82779A18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779AB0);
PPC_FUNC(sub_82779AB0)
{
    T535Nat(ctx, 0x82779AB0);
    __imp__sub_82779AB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779B10);
PPC_FUNC(sub_82779B10)
{
    T535Nat(ctx, 0x82779B10);
    __imp__sub_82779B10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779BB0);
PPC_FUNC(sub_82779BB0)
{
    T535Nat(ctx, 0x82779BB0);
    __imp__sub_82779BB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779C08);
PPC_FUNC(sub_82779C08)
{
    T535Nat(ctx, 0x82779C08);
    __imp__sub_82779C08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779C60);
PPC_FUNC(sub_82779C60)
{
    T535Nat(ctx, 0x82779C60);
    __imp__sub_82779C60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779CB8);
PPC_FUNC(sub_82779CB8)
{
    T535Nat(ctx, 0x82779CB8);
    __imp__sub_82779CB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779D18);
PPC_FUNC(sub_82779D18)
{
    T535Nat(ctx, 0x82779D18);
    __imp__sub_82779D18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779DB8);
PPC_FUNC(sub_82779DB8)
{
    T535Nat(ctx, 0x82779DB8);
    __imp__sub_82779DB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779E18);
PPC_FUNC(sub_82779E18)
{
    T535Nat(ctx, 0x82779E18);
    __imp__sub_82779E18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779EB0);
PPC_FUNC(sub_82779EB0)
{
    T535Nat(ctx, 0x82779EB0);
    __imp__sub_82779EB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779F10);
PPC_FUNC(sub_82779F10)
{
    T535Nat(ctx, 0x82779F10);
    __imp__sub_82779F10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82779FA8);
PPC_FUNC(sub_82779FA8)
{
    T535Nat(ctx, 0x82779FA8);
    __imp__sub_82779FA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277A000);
PPC_FUNC(sub_8277A000)
{
    T535Nat(ctx, 0x8277A000);
    __imp__sub_8277A000(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277A058);
PPC_FUNC(sub_8277A058)
{
    T535Nat(ctx, 0x8277A058);
    __imp__sub_8277A058(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277A480);
PPC_FUNC(sub_8277A480)
{
    T535Nat(ctx, 0x8277A480);
    __imp__sub_8277A480(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277A8E8);
PPC_FUNC(sub_8277A8E8)
{
    T535Nat(ctx, 0x8277A8E8);
    __imp__sub_8277A8E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277A9A0);
PPC_FUNC(sub_8277A9A0)
{
    T535Nat(ctx, 0x8277A9A0);
    __imp__sub_8277A9A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277AB68);
PPC_FUNC(sub_8277AB68)
{
    T535Nat(ctx, 0x8277AB68);
    __imp__sub_8277AB68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277AB98);
PPC_FUNC(sub_8277AB98)
{
    T535Nat(ctx, 0x8277AB98);
    __imp__sub_8277AB98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277ACC0);
PPC_FUNC(sub_8277ACC0)
{
    T535Nat(ctx, 0x8277ACC0);
    __imp__sub_8277ACC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277AFB0);
PPC_FUNC(sub_8277AFB0)
{
    T535Nat(ctx, 0x8277AFB0);
    __imp__sub_8277AFB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B018);
PPC_FUNC(sub_8277B018)
{
    T535Nat(ctx, 0x8277B018);
    __imp__sub_8277B018(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B100);
PPC_FUNC(sub_8277B100)
{
    T535Nat(ctx, 0x8277B100);
    __imp__sub_8277B100(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B138);
PPC_FUNC(sub_8277B138)
{
    T535Nat(ctx, 0x8277B138);
    __imp__sub_8277B138(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B198);
PPC_FUNC(sub_8277B198)
{
    T535Nat(ctx, 0x8277B198);
    __imp__sub_8277B198(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B1F8);
PPC_FUNC(sub_8277B1F8)
{
    T535Nat(ctx, 0x8277B1F8);
    __imp__sub_8277B1F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B330);
PPC_FUNC(sub_8277B330)
{
    T535Nat(ctx, 0x8277B330);
    __imp__sub_8277B330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B390);
PPC_FUNC(sub_8277B390)
{
    T535Nat(ctx, 0x8277B390);
    __imp__sub_8277B390(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B3F0);
PPC_FUNC(sub_8277B3F0)
{
    T535Nat(ctx, 0x8277B3F0);
    __imp__sub_8277B3F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B428);
PPC_FUNC(sub_8277B428)
{
    T535Nat(ctx, 0x8277B428);
    __imp__sub_8277B428(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B460);
PPC_FUNC(sub_8277B460)
{
    T535Nat(ctx, 0x8277B460);
    __imp__sub_8277B460(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B4C0);
PPC_FUNC(sub_8277B4C0)
{
    T535Nat(ctx, 0x8277B4C0);
    __imp__sub_8277B4C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B688);
PPC_FUNC(sub_8277B688)
{
    T535Nat(ctx, 0x8277B688);
    __imp__sub_8277B688(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B7E8);
PPC_FUNC(sub_8277B7E8)
{
    T535Nat(ctx, 0x8277B7E8);
    __imp__sub_8277B7E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B860);
PPC_FUNC(sub_8277B860)
{
    T535Nat(ctx, 0x8277B860);
    __imp__sub_8277B860(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277B9C0);
PPC_FUNC(sub_8277B9C0)
{
    T535Nat(ctx, 0x8277B9C0);
    __imp__sub_8277B9C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BA30);
PPC_FUNC(sub_8277BA30)
{
    T535Nat(ctx, 0x8277BA30);
    __imp__sub_8277BA30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BAA0);
PPC_FUNC(sub_8277BAA0)
{
    T535Nat(ctx, 0x8277BAA0);
    __imp__sub_8277BAA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BB10);
PPC_FUNC(sub_8277BB10)
{
    T535Nat(ctx, 0x8277BB10);
    __imp__sub_8277BB10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BBA8);
PPC_FUNC(sub_8277BBA8)
{
    T535Nat(ctx, 0x8277BBA8);
    __imp__sub_8277BBA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BC18);
PPC_FUNC(sub_8277BC18)
{
    T535Nat(ctx, 0x8277BC18);
    __imp__sub_8277BC18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BCB8);
PPC_FUNC(sub_8277BCB8)
{
    T535Nat(ctx, 0x8277BCB8);
    __imp__sub_8277BCB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BD50);
PPC_FUNC(sub_8277BD50)
{
    T535Nat(ctx, 0x8277BD50);
    __imp__sub_8277BD50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BDC0);
PPC_FUNC(sub_8277BDC0)
{
    T535Nat(ctx, 0x8277BDC0);
    __imp__sub_8277BDC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BE58);
PPC_FUNC(sub_8277BE58)
{
    T535Nat(ctx, 0x8277BE58);
    __imp__sub_8277BE58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BEC8);
PPC_FUNC(sub_8277BEC8)
{
    T535Nat(ctx, 0x8277BEC8);
    __imp__sub_8277BEC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BF60);
PPC_FUNC(sub_8277BF60)
{
    T535Nat(ctx, 0x8277BF60);
    __imp__sub_8277BF60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277BFD0);
PPC_FUNC(sub_8277BFD0)
{
    T535Nat(ctx, 0x8277BFD0);
    __imp__sub_8277BFD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277C0B8);
PPC_FUNC(sub_8277C0B8)
{
    T535Nat(ctx, 0x8277C0B8);
    __imp__sub_8277C0B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277C218);
PPC_FUNC(sub_8277C218)
{
    T535Nat(ctx, 0x8277C218);
    __imp__sub_8277C218(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277C290);
PPC_FUNC(sub_8277C290)
{
    T535Nat(ctx, 0x8277C290);
    __imp__sub_8277C290(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277C328);
PPC_FUNC(sub_8277C328)
{
    T535Nat(ctx, 0x8277C328);
    __imp__sub_8277C328(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277C410);
PPC_FUNC(sub_8277C410)
{
    T535Nat(ctx, 0x8277C410);
    __imp__sub_8277C410(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D048);
PPC_FUNC(sub_8277D048)
{
    T535Nat(ctx, 0x8277D048);
    __imp__sub_8277D048(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D0E8);
PPC_FUNC(sub_8277D0E8)
{
    T535Nat(ctx, 0x8277D0E8);
    __imp__sub_8277D0E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D178);
PPC_FUNC(sub_8277D178)
{
    T535Nat(ctx, 0x8277D178);
    __imp__sub_8277D178(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D218);
PPC_FUNC(sub_8277D218)
{
    T535Nat(ctx, 0x8277D218);
    __imp__sub_8277D218(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D2A8);
PPC_FUNC(sub_8277D2A8)
{
    T535Nat(ctx, 0x8277D2A8);
    __imp__sub_8277D2A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D348);
PPC_FUNC(sub_8277D348)
{
    T535Nat(ctx, 0x8277D348);
    __imp__sub_8277D348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D5B8);
PPC_FUNC(sub_8277D5B8)
{
    T535Nat(ctx, 0x8277D5B8);
    __imp__sub_8277D5B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D730);
PPC_FUNC(sub_8277D730)
{
    T535Nat(ctx, 0x8277D730);
    __imp__sub_8277D730(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277D790);
PPC_FUNC(sub_8277D790)
{
    T535Nat(ctx, 0x8277D790);
    __imp__sub_8277D790(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277DAF8);
PPC_FUNC(sub_8277DAF8)
{
    T535Nat(ctx, 0x8277DAF8);
    __imp__sub_8277DAF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8277DEA8);
PPC_FUNC(sub_8277DEA8)
{
    T535Nat(ctx, 0x8277DEA8);
    __imp__sub_8277DEA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82783848);
PPC_FUNC(sub_82783848)
{
    T535Nat(ctx, 0x82783848);
    __imp__sub_82783848(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82783920);
PPC_FUNC(sub_82783920)
{
    T535Nat(ctx, 0x82783920);
    __imp__sub_82783920(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82783AF8);
PPC_FUNC(sub_82783AF8)
{
    T535Nat(ctx, 0x82783AF8);
    __imp__sub_82783AF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82783C78);
PPC_FUNC(sub_82783C78)
{
    T535Nat(ctx, 0x82783C78);
    __imp__sub_82783C78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82788138);
PPC_FUNC(sub_82788138)
{
    T535Nat(ctx, 0x82788138);
    __imp__sub_82788138(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278B470);
PPC_FUNC(sub_8278B470)
{
    T535Nat(ctx, 0x8278B470);
    __imp__sub_8278B470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278B510);
PPC_FUNC(sub_8278B510)
{
    T535Nat(ctx, 0x8278B510);
    __imp__sub_8278B510(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278B578);
PPC_FUNC(sub_8278B578)
{
    T535Nat(ctx, 0x8278B578);
    __imp__sub_8278B578(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278B628);
PPC_FUNC(sub_8278B628)
{
    T535Nat(ctx, 0x8278B628);
    __imp__sub_8278B628(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278B730);
PPC_FUNC(sub_8278B730)
{
    T535Nat(ctx, 0x8278B730);
    __imp__sub_8278B730(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278B7F8);
PPC_FUNC(sub_8278B7F8)
{
    T535Nat(ctx, 0x8278B7F8);
    __imp__sub_8278B7F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278BAF0);
PPC_FUNC(sub_8278BAF0)
{
    T535Nat(ctx, 0x8278BAF0);
    __imp__sub_8278BAF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278BB98);
PPC_FUNC(sub_8278BB98)
{
    T535Nat(ctx, 0x8278BB98);
    __imp__sub_8278BB98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278BC40);
PPC_FUNC(sub_8278BC40)
{
    T535Nat(ctx, 0x8278BC40);
    __imp__sub_8278BC40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278BCE8);
PPC_FUNC(sub_8278BCE8)
{
    T535Nat(ctx, 0x8278BCE8);
    __imp__sub_8278BCE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C468);
PPC_FUNC(sub_8278C468)
{
    T535Nat(ctx, 0x8278C468);
    __imp__sub_8278C468(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C510);
PPC_FUNC(sub_8278C510)
{
    T535Nat(ctx, 0x8278C510);
    __imp__sub_8278C510(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C5B8);
PPC_FUNC(sub_8278C5B8)
{
    T535Nat(ctx, 0x8278C5B8);
    __imp__sub_8278C5B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C678);
PPC_FUNC(sub_8278C678)
{
    T535Nat(ctx, 0x8278C678);
    __imp__sub_8278C678(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C700);
PPC_FUNC(sub_8278C700)
{
    T535Nat(ctx, 0x8278C700);
    __imp__sub_8278C700(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C760);
PPC_FUNC(sub_8278C760)
{
    T535Nat(ctx, 0x8278C760);
    __imp__sub_8278C760(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C7A0);
PPC_FUNC(sub_8278C7A0)
{
    T535Nat(ctx, 0x8278C7A0);
    __imp__sub_8278C7A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C7E8);
PPC_FUNC(sub_8278C7E8)
{
    T535Nat(ctx, 0x8278C7E8);
    __imp__sub_8278C7E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C888);
PPC_FUNC(sub_8278C888)
{
    T535Nat(ctx, 0x8278C888);
    __imp__sub_8278C888(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C8E8);
PPC_FUNC(sub_8278C8E8)
{
    T535Nat(ctx, 0x8278C8E8);
    __imp__sub_8278C8E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C948);
PPC_FUNC(sub_8278C948)
{
    T535Nat(ctx, 0x8278C948);
    __imp__sub_8278C948(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C9A8);
PPC_FUNC(sub_8278C9A8)
{
    T535Nat(ctx, 0x8278C9A8);
    __imp__sub_8278C9A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278C9E8);
PPC_FUNC(sub_8278C9E8)
{
    T535Nat(ctx, 0x8278C9E8);
    __imp__sub_8278C9E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CA88);
PPC_FUNC(sub_8278CA88)
{
    T535Nat(ctx, 0x8278CA88);
    __imp__sub_8278CA88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CAE8);
PPC_FUNC(sub_8278CAE8)
{
    T535Nat(ctx, 0x8278CAE8);
    __imp__sub_8278CAE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CB20);
PPC_FUNC(sub_8278CB20)
{
    T535Nat(ctx, 0x8278CB20);
    __imp__sub_8278CB20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CB60);
PPC_FUNC(sub_8278CB60)
{
    T535Nat(ctx, 0x8278CB60);
    __imp__sub_8278CB60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CC08);
PPC_FUNC(sub_8278CC08)
{
    T535Nat(ctx, 0x8278CC08);
    __imp__sub_8278CC08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CC48);
PPC_FUNC(sub_8278CC48)
{
    T535Nat(ctx, 0x8278CC48);
    __imp__sub_8278CC48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CC90);
PPC_FUNC(sub_8278CC90)
{
    T535Nat(ctx, 0x8278CC90);
    __imp__sub_8278CC90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CD30);
PPC_FUNC(sub_8278CD30)
{
    T535Nat(ctx, 0x8278CD30);
    __imp__sub_8278CD30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CDA0);
PPC_FUNC(sub_8278CDA0)
{
    T535Nat(ctx, 0x8278CDA0);
    __imp__sub_8278CDA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CE40);
PPC_FUNC(sub_8278CE40)
{
    T535Nat(ctx, 0x8278CE40);
    __imp__sub_8278CE40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CEA8);
PPC_FUNC(sub_8278CEA8)
{
    T535Nat(ctx, 0x8278CEA8);
    __imp__sub_8278CEA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278CF48);
PPC_FUNC(sub_8278CF48)
{
    T535Nat(ctx, 0x8278CF48);
    __imp__sub_8278CF48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D0D0);
PPC_FUNC(sub_8278D0D0)
{
    T535Nat(ctx, 0x8278D0D0);
    __imp__sub_8278D0D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D180);
PPC_FUNC(sub_8278D180)
{
    T535Nat(ctx, 0x8278D180);
    __imp__sub_8278D180(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D228);
PPC_FUNC(sub_8278D228)
{
    T535Nat(ctx, 0x8278D228);
    __imp__sub_8278D228(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D2C8);
PPC_FUNC(sub_8278D2C8)
{
    T535Nat(ctx, 0x8278D2C8);
    __imp__sub_8278D2C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D338);
PPC_FUNC(sub_8278D338)
{
    T535Nat(ctx, 0x8278D338);
    __imp__sub_8278D338(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D3E0);
PPC_FUNC(sub_8278D3E0)
{
    T535Nat(ctx, 0x8278D3E0);
    __imp__sub_8278D3E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D480);
PPC_FUNC(sub_8278D480)
{
    T535Nat(ctx, 0x8278D480);
    __imp__sub_8278D480(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D4E0);
PPC_FUNC(sub_8278D4E0)
{
    T535Nat(ctx, 0x8278D4E0);
    __imp__sub_8278D4E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D548);
PPC_FUNC(sub_8278D548)
{
    T535Nat(ctx, 0x8278D548);
    __imp__sub_8278D548(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D5E8);
PPC_FUNC(sub_8278D5E8)
{
    T535Nat(ctx, 0x8278D5E8);
    __imp__sub_8278D5E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D648);
PPC_FUNC(sub_8278D648)
{
    T535Nat(ctx, 0x8278D648);
    __imp__sub_8278D648(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D6B0);
PPC_FUNC(sub_8278D6B0)
{
    T535Nat(ctx, 0x8278D6B0);
    __imp__sub_8278D6B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D750);
PPC_FUNC(sub_8278D750)
{
    T535Nat(ctx, 0x8278D750);
    __imp__sub_8278D750(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D7B8);
PPC_FUNC(sub_8278D7B8)
{
    T535Nat(ctx, 0x8278D7B8);
    __imp__sub_8278D7B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D860);
PPC_FUNC(sub_8278D860)
{
    T535Nat(ctx, 0x8278D860);
    __imp__sub_8278D860(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D908);
PPC_FUNC(sub_8278D908)
{
    T535Nat(ctx, 0x8278D908);
    __imp__sub_8278D908(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278D9B0);
PPC_FUNC(sub_8278D9B0)
{
    T535Nat(ctx, 0x8278D9B0);
    __imp__sub_8278D9B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DA50);
PPC_FUNC(sub_8278DA50)
{
    T535Nat(ctx, 0x8278DA50);
    __imp__sub_8278DA50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DAB0);
PPC_FUNC(sub_8278DAB0)
{
    T535Nat(ctx, 0x8278DAB0);
    __imp__sub_8278DAB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DB28);
PPC_FUNC(sub_8278DB28)
{
    T535Nat(ctx, 0x8278DB28);
    __imp__sub_8278DB28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DBA0);
PPC_FUNC(sub_8278DBA0)
{
    T535Nat(ctx, 0x8278DBA0);
    __imp__sub_8278DBA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DC18);
PPC_FUNC(sub_8278DC18)
{
    T535Nat(ctx, 0x8278DC18);
    __imp__sub_8278DC18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DC78);
PPC_FUNC(sub_8278DC78)
{
    T535Nat(ctx, 0x8278DC78);
    __imp__sub_8278DC78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DCD8);
PPC_FUNC(sub_8278DCD8)
{
    T535Nat(ctx, 0x8278DCD8);
    __imp__sub_8278DCD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DD58);
PPC_FUNC(sub_8278DD58)
{
    T535Nat(ctx, 0x8278DD58);
    __imp__sub_8278DD58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DDD8);
PPC_FUNC(sub_8278DDD8)
{
    T535Nat(ctx, 0x8278DDD8);
    __imp__sub_8278DDD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DE38);
PPC_FUNC(sub_8278DE38)
{
    T535Nat(ctx, 0x8278DE38);
    __imp__sub_8278DE38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DEB8);
PPC_FUNC(sub_8278DEB8)
{
    T535Nat(ctx, 0x8278DEB8);
    __imp__sub_8278DEB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DF40);
PPC_FUNC(sub_8278DF40)
{
    T535Nat(ctx, 0x8278DF40);
    __imp__sub_8278DF40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278DFE0);
PPC_FUNC(sub_8278DFE0)
{
    T535Nat(ctx, 0x8278DFE0);
    __imp__sub_8278DFE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E0E8);
PPC_FUNC(sub_8278E0E8)
{
    T535Nat(ctx, 0x8278E0E8);
    __imp__sub_8278E0E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E148);
PPC_FUNC(sub_8278E148)
{
    T535Nat(ctx, 0x8278E148);
    __imp__sub_8278E148(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E2F8);
PPC_FUNC(sub_8278E2F8)
{
    T535Nat(ctx, 0x8278E2F8);
    __imp__sub_8278E2F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E5E8);
PPC_FUNC(sub_8278E5E8)
{
    T535Nat(ctx, 0x8278E5E8);
    __imp__sub_8278E5E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E630);
PPC_FUNC(sub_8278E630)
{
    T535Nat(ctx, 0x8278E630);
    __imp__sub_8278E630(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E698);
PPC_FUNC(sub_8278E698)
{
    T535Nat(ctx, 0x8278E698);
    __imp__sub_8278E698(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E740);
PPC_FUNC(sub_8278E740)
{
    T535Nat(ctx, 0x8278E740);
    __imp__sub_8278E740(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E7E8);
PPC_FUNC(sub_8278E7E8)
{
    T535Nat(ctx, 0x8278E7E8);
    __imp__sub_8278E7E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E8A0);
PPC_FUNC(sub_8278E8A0)
{
    T535Nat(ctx, 0x8278E8A0);
    __imp__sub_8278E8A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E900);
PPC_FUNC(sub_8278E900)
{
    T535Nat(ctx, 0x8278E900);
    __imp__sub_8278E900(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E960);
PPC_FUNC(sub_8278E960)
{
    T535Nat(ctx, 0x8278E960);
    __imp__sub_8278E960(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278E9D8);
PPC_FUNC(sub_8278E9D8)
{
    T535Nat(ctx, 0x8278E9D8);
    __imp__sub_8278E9D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EA88);
PPC_FUNC(sub_8278EA88)
{
    T535Nat(ctx, 0x8278EA88);
    __imp__sub_8278EA88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EB28);
PPC_FUNC(sub_8278EB28)
{
    T535Nat(ctx, 0x8278EB28);
    __imp__sub_8278EB28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EB88);
PPC_FUNC(sub_8278EB88)
{
    T535Nat(ctx, 0x8278EB88);
    __imp__sub_8278EB88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EC08);
PPC_FUNC(sub_8278EC08)
{
    T535Nat(ctx, 0x8278EC08);
    __imp__sub_8278EC08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EC90);
PPC_FUNC(sub_8278EC90)
{
    T535Nat(ctx, 0x8278EC90);
    __imp__sub_8278EC90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278ED38);
PPC_FUNC(sub_8278ED38)
{
    T535Nat(ctx, 0x8278ED38);
    __imp__sub_8278ED38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EDE0);
PPC_FUNC(sub_8278EDE0)
{
    T535Nat(ctx, 0x8278EDE0);
    __imp__sub_8278EDE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EE88);
PPC_FUNC(sub_8278EE88)
{
    T535Nat(ctx, 0x8278EE88);
    __imp__sub_8278EE88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EF28);
PPC_FUNC(sub_8278EF28)
{
    T535Nat(ctx, 0x8278EF28);
    __imp__sub_8278EF28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EF60);
PPC_FUNC(sub_8278EF60)
{
    T535Nat(ctx, 0x8278EF60);
    __imp__sub_8278EF60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278EFA0);
PPC_FUNC(sub_8278EFA0)
{
    T535Nat(ctx, 0x8278EFA0);
    __imp__sub_8278EFA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F048);
PPC_FUNC(sub_8278F048)
{
    T535Nat(ctx, 0x8278F048);
    __imp__sub_8278F048(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F0E8);
PPC_FUNC(sub_8278F0E8)
{
    T535Nat(ctx, 0x8278F0E8);
    __imp__sub_8278F0E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F120);
PPC_FUNC(sub_8278F120)
{
    T535Nat(ctx, 0x8278F120);
    __imp__sub_8278F120(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F168);
PPC_FUNC(sub_8278F168)
{
    T535Nat(ctx, 0x8278F168);
    __imp__sub_8278F168(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F210);
PPC_FUNC(sub_8278F210)
{
    T535Nat(ctx, 0x8278F210);
    __imp__sub_8278F210(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F2B0);
PPC_FUNC(sub_8278F2B0)
{
    T535Nat(ctx, 0x8278F2B0);
    __imp__sub_8278F2B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F308);
PPC_FUNC(sub_8278F308)
{
    T535Nat(ctx, 0x8278F308);
    __imp__sub_8278F308(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F3E8);
PPC_FUNC(sub_8278F3E8)
{
    T535Nat(ctx, 0x8278F3E8);
    __imp__sub_8278F3E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F490);
PPC_FUNC(sub_8278F490)
{
    T535Nat(ctx, 0x8278F490);
    __imp__sub_8278F490(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F540);
PPC_FUNC(sub_8278F540)
{
    T535Nat(ctx, 0x8278F540);
    __imp__sub_8278F540(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F5E8);
PPC_FUNC(sub_8278F5E8)
{
    T535Nat(ctx, 0x8278F5E8);
    __imp__sub_8278F5E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F688);
PPC_FUNC(sub_8278F688)
{
    T535Nat(ctx, 0x8278F688);
    __imp__sub_8278F688(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F6E8);
PPC_FUNC(sub_8278F6E8)
{
    T535Nat(ctx, 0x8278F6E8);
    __imp__sub_8278F6E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F748);
PPC_FUNC(sub_8278F748)
{
    T535Nat(ctx, 0x8278F748);
    __imp__sub_8278F748(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F7A8);
PPC_FUNC(sub_8278F7A8)
{
    T535Nat(ctx, 0x8278F7A8);
    __imp__sub_8278F7A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278F810);
PPC_FUNC(sub_8278F810)
{
    T535Nat(ctx, 0x8278F810);
    __imp__sub_8278F810(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FA20);
PPC_FUNC(sub_8278FA20)
{
    T535Nat(ctx, 0x8278FA20);
    __imp__sub_8278FA20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FA98);
PPC_FUNC(sub_8278FA98)
{
    T535Nat(ctx, 0x8278FA98);
    __imp__sub_8278FA98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FB18);
PPC_FUNC(sub_8278FB18)
{
    T535Nat(ctx, 0x8278FB18);
    __imp__sub_8278FB18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FBD0);
PPC_FUNC(sub_8278FBD0)
{
    T535Nat(ctx, 0x8278FBD0);
    __imp__sub_8278FBD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FC08);
PPC_FUNC(sub_8278FC08)
{
    T535Nat(ctx, 0x8278FC08);
    __imp__sub_8278FC08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FC70);
PPC_FUNC(sub_8278FC70)
{
    T535Nat(ctx, 0x8278FC70);
    __imp__sub_8278FC70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FE58);
PPC_FUNC(sub_8278FE58)
{
    T535Nat(ctx, 0x8278FE58);
    __imp__sub_8278FE58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8278FED0);
PPC_FUNC(sub_8278FED0)
{
    T535Nat(ctx, 0x8278FED0);
    __imp__sub_8278FED0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82790A80);
PPC_FUNC(sub_82790A80)
{
    T535Nat(ctx, 0x82790A80);
    __imp__sub_82790A80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82790AD8);
PPC_FUNC(sub_82790AD8)
{
    T535Nat(ctx, 0x82790AD8);
    __imp__sub_82790AD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827917E8);
PPC_FUNC(sub_827917E8)
{
    T535Nat(ctx, 0x827917E8);
    __imp__sub_827917E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791880);
PPC_FUNC(sub_82791880)
{
    T535Nat(ctx, 0x82791880);
    __imp__sub_82791880(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827918F8);
PPC_FUNC(sub_827918F8)
{
    T535Nat(ctx, 0x827918F8);
    __imp__sub_827918F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791988);
PPC_FUNC(sub_82791988)
{
    T535Nat(ctx, 0x82791988);
    __imp__sub_82791988(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827919E0);
PPC_FUNC(sub_827919E0)
{
    T535Nat(ctx, 0x827919E0);
    __imp__sub_827919E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791A88);
PPC_FUNC(sub_82791A88)
{
    T535Nat(ctx, 0x82791A88);
    __imp__sub_82791A88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791B28);
PPC_FUNC(sub_82791B28)
{
    T535Nat(ctx, 0x82791B28);
    __imp__sub_82791B28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791B80);
PPC_FUNC(sub_82791B80)
{
    T535Nat(ctx, 0x82791B80);
    __imp__sub_82791B80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791BF0);
PPC_FUNC(sub_82791BF0)
{
    T535Nat(ctx, 0x82791BF0);
    __imp__sub_82791BF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791C98);
PPC_FUNC(sub_82791C98)
{
    T535Nat(ctx, 0x82791C98);
    __imp__sub_82791C98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791D40);
PPC_FUNC(sub_82791D40)
{
    T535Nat(ctx, 0x82791D40);
    __imp__sub_82791D40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791DD8);
PPC_FUNC(sub_82791DD8)
{
    T535Nat(ctx, 0x82791DD8);
    __imp__sub_82791DD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791E30);
PPC_FUNC(sub_82791E30)
{
    T535Nat(ctx, 0x82791E30);
    __imp__sub_82791E30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82791E98);
PPC_FUNC(sub_82791E98)
{
    T535Nat(ctx, 0x82791E98);
    __imp__sub_82791E98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792750);
PPC_FUNC(sub_82792750)
{
    T535Nat(ctx, 0x82792750);
    __imp__sub_82792750(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792818);
PPC_FUNC(sub_82792818)
{
    T535Nat(ctx, 0x82792818);
    __imp__sub_82792818(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792A40);
PPC_FUNC(sub_82792A40)
{
    T535Nat(ctx, 0x82792A40);
    __imp__sub_82792A40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792BA0);
PPC_FUNC(sub_82792BA0)
{
    T535Nat(ctx, 0x82792BA0);
    __imp__sub_82792BA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792C18);
PPC_FUNC(sub_82792C18)
{
    T535Nat(ctx, 0x82792C18);
    __imp__sub_82792C18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792C68);
PPC_FUNC(sub_82792C68)
{
    T535Nat(ctx, 0x82792C68);
    __imp__sub_82792C68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792CB8);
PPC_FUNC(sub_82792CB8)
{
    T535Nat(ctx, 0x82792CB8);
    __imp__sub_82792CB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792D18);
PPC_FUNC(sub_82792D18)
{
    T535Nat(ctx, 0x82792D18);
    __imp__sub_82792D18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792D68);
PPC_FUNC(sub_82792D68)
{
    T535Nat(ctx, 0x82792D68);
    __imp__sub_82792D68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792DC0);
PPC_FUNC(sub_82792DC0)
{
    T535Nat(ctx, 0x82792DC0);
    __imp__sub_82792DC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792E88);
PPC_FUNC(sub_82792E88)
{
    T535Nat(ctx, 0x82792E88);
    __imp__sub_82792E88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792F50);
PPC_FUNC(sub_82792F50)
{
    T535Nat(ctx, 0x82792F50);
    __imp__sub_82792F50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82792FF8);
PPC_FUNC(sub_82792FF8)
{
    T535Nat(ctx, 0x82792FF8);
    __imp__sub_82792FF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827930A0);
PPC_FUNC(sub_827930A0)
{
    T535Nat(ctx, 0x827930A0);
    __imp__sub_827930A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82793148);
PPC_FUNC(sub_82793148)
{
    T535Nat(ctx, 0x82793148);
    __imp__sub_82793148(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827931F0);
PPC_FUNC(sub_827931F0)
{
    T535Nat(ctx, 0x827931F0);
    __imp__sub_827931F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82793290);
PPC_FUNC(sub_82793290)
{
    T535Nat(ctx, 0x82793290);
    __imp__sub_82793290(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82793328);
PPC_FUNC(sub_82793328)
{
    T535Nat(ctx, 0x82793328);
    __imp__sub_82793328(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82793500);
PPC_FUNC(sub_82793500)
{
    T535Nat(ctx, 0x82793500);
    __imp__sub_82793500(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794638);
PPC_FUNC(sub_82794638)
{
    T535Nat(ctx, 0x82794638);
    __imp__sub_82794638(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827946D0);
PPC_FUNC(sub_827946D0)
{
    T535Nat(ctx, 0x827946D0);
    __imp__sub_827946D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794738);
PPC_FUNC(sub_82794738)
{
    T535Nat(ctx, 0x82794738);
    __imp__sub_82794738(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827947A0);
PPC_FUNC(sub_827947A0)
{
    T535Nat(ctx, 0x827947A0);
    __imp__sub_827947A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794808);
PPC_FUNC(sub_82794808)
{
    T535Nat(ctx, 0x82794808);
    __imp__sub_82794808(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794870);
PPC_FUNC(sub_82794870)
{
    T535Nat(ctx, 0x82794870);
    __imp__sub_82794870(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827948D8);
PPC_FUNC(sub_827948D8)
{
    T535Nat(ctx, 0x827948D8);
    __imp__sub_827948D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794940);
PPC_FUNC(sub_82794940)
{
    T535Nat(ctx, 0x82794940);
    __imp__sub_82794940(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827949A8);
PPC_FUNC(sub_827949A8)
{
    T535Nat(ctx, 0x827949A8);
    __imp__sub_827949A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794A10);
PPC_FUNC(sub_82794A10)
{
    T535Nat(ctx, 0x82794A10);
    __imp__sub_82794A10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794A78);
PPC_FUNC(sub_82794A78)
{
    T535Nat(ctx, 0x82794A78);
    __imp__sub_82794A78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794AE0);
PPC_FUNC(sub_82794AE0)
{
    T535Nat(ctx, 0x82794AE0);
    __imp__sub_82794AE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794B48);
PPC_FUNC(sub_82794B48)
{
    T535Nat(ctx, 0x82794B48);
    __imp__sub_82794B48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794BB0);
PPC_FUNC(sub_82794BB0)
{
    T535Nat(ctx, 0x82794BB0);
    __imp__sub_82794BB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794C18);
PPC_FUNC(sub_82794C18)
{
    T535Nat(ctx, 0x82794C18);
    __imp__sub_82794C18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794C80);
PPC_FUNC(sub_82794C80)
{
    T535Nat(ctx, 0x82794C80);
    __imp__sub_82794C80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794CE8);
PPC_FUNC(sub_82794CE8)
{
    T535Nat(ctx, 0x82794CE8);
    __imp__sub_82794CE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794D50);
PPC_FUNC(sub_82794D50)
{
    T535Nat(ctx, 0x82794D50);
    __imp__sub_82794D50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794DB8);
PPC_FUNC(sub_82794DB8)
{
    T535Nat(ctx, 0x82794DB8);
    __imp__sub_82794DB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794E20);
PPC_FUNC(sub_82794E20)
{
    T535Nat(ctx, 0x82794E20);
    __imp__sub_82794E20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794E88);
PPC_FUNC(sub_82794E88)
{
    T535Nat(ctx, 0x82794E88);
    __imp__sub_82794E88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794EF0);
PPC_FUNC(sub_82794EF0)
{
    T535Nat(ctx, 0x82794EF0);
    __imp__sub_82794EF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82794FF0);
PPC_FUNC(sub_82794FF0)
{
    T535Nat(ctx, 0x82794FF0);
    __imp__sub_82794FF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82795480);
PPC_FUNC(sub_82795480)
{
    T535Nat(ctx, 0x82795480);
    __imp__sub_82795480(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82797010);
PPC_FUNC(sub_82797010)
{
    T535Nat(ctx, 0x82797010);
    __imp__sub_82797010(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82797070);
PPC_FUNC(sub_82797070)
{
    T535Nat(ctx, 0x82797070);
    __imp__sub_82797070(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82797358);
PPC_FUNC(sub_82797358)
{
    T535Nat(ctx, 0x82797358);
    __imp__sub_82797358(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827974E0);
PPC_FUNC(sub_827974E0)
{
    T535Nat(ctx, 0x827974E0);
    __imp__sub_827974E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82797660);
PPC_FUNC(sub_82797660)
{
    T535Nat(ctx, 0x82797660);
    __imp__sub_82797660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827977E0);
PPC_FUNC(sub_827977E0)
{
    T535Nat(ctx, 0x827977E0);
    __imp__sub_827977E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82797960);
PPC_FUNC(sub_82797960)
{
    T535Nat(ctx, 0x82797960);
    __imp__sub_82797960(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82797AE0);
PPC_FUNC(sub_82797AE0)
{
    T535Nat(ctx, 0x82797AE0);
    __imp__sub_82797AE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82797C60);
PPC_FUNC(sub_82797C60)
{
    T535Nat(ctx, 0x82797C60);
    __imp__sub_82797C60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82798D18);
PPC_FUNC(sub_82798D18)
{
    T535Nat(ctx, 0x82798D18);
    __imp__sub_82798D18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82798E98);
PPC_FUNC(sub_82798E98)
{
    T535Nat(ctx, 0x82798E98);
    __imp__sub_82798E98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799100);
PPC_FUNC(sub_82799100)
{
    T535Nat(ctx, 0x82799100);
    __imp__sub_82799100(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799278);
PPC_FUNC(sub_82799278)
{
    T535Nat(ctx, 0x82799278);
    __imp__sub_82799278(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827992F0);
PPC_FUNC(sub_827992F0)
{
    T535Nat(ctx, 0x827992F0);
    __imp__sub_827992F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799470);
PPC_FUNC(sub_82799470)
{
    T535Nat(ctx, 0x82799470);
    __imp__sub_82799470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827995F0);
PPC_FUNC(sub_827995F0)
{
    T535Nat(ctx, 0x827995F0);
    __imp__sub_827995F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799770);
PPC_FUNC(sub_82799770)
{
    T535Nat(ctx, 0x82799770);
    __imp__sub_82799770(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827998F0);
PPC_FUNC(sub_827998F0)
{
    T535Nat(ctx, 0x827998F0);
    __imp__sub_827998F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799A70);
PPC_FUNC(sub_82799A70)
{
    T535Nat(ctx, 0x82799A70);
    __imp__sub_82799A70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799BF0);
PPC_FUNC(sub_82799BF0)
{
    T535Nat(ctx, 0x82799BF0);
    __imp__sub_82799BF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799D70);
PPC_FUNC(sub_82799D70)
{
    T535Nat(ctx, 0x82799D70);
    __imp__sub_82799D70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82799EF0);
PPC_FUNC(sub_82799EF0)
{
    T535Nat(ctx, 0x82799EF0);
    __imp__sub_82799EF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279A070);
PPC_FUNC(sub_8279A070)
{
    T535Nat(ctx, 0x8279A070);
    __imp__sub_8279A070(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279A1F0);
PPC_FUNC(sub_8279A1F0)
{
    T535Nat(ctx, 0x8279A1F0);
    __imp__sub_8279A1F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279A370);
PPC_FUNC(sub_8279A370)
{
    T535Nat(ctx, 0x8279A370);
    __imp__sub_8279A370(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279A4F0);
PPC_FUNC(sub_8279A4F0)
{
    T535Nat(ctx, 0x8279A4F0);
    __imp__sub_8279A4F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279A670);
PPC_FUNC(sub_8279A670)
{
    T535Nat(ctx, 0x8279A670);
    __imp__sub_8279A670(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279A7F0);
PPC_FUNC(sub_8279A7F0)
{
    T535Nat(ctx, 0x8279A7F0);
    __imp__sub_8279A7F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279A970);
PPC_FUNC(sub_8279A970)
{
    T535Nat(ctx, 0x8279A970);
    __imp__sub_8279A970(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279AAF0);
PPC_FUNC(sub_8279AAF0)
{
    T535Nat(ctx, 0x8279AAF0);
    __imp__sub_8279AAF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279AC70);
PPC_FUNC(sub_8279AC70)
{
    T535Nat(ctx, 0x8279AC70);
    __imp__sub_8279AC70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279ADF0);
PPC_FUNC(sub_8279ADF0)
{
    T535Nat(ctx, 0x8279ADF0);
    __imp__sub_8279ADF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279AF70);
PPC_FUNC(sub_8279AF70)
{
    T535Nat(ctx, 0x8279AF70);
    __imp__sub_8279AF70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279B0F0);
PPC_FUNC(sub_8279B0F0)
{
    T535Nat(ctx, 0x8279B0F0);
    __imp__sub_8279B0F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279B270);
PPC_FUNC(sub_8279B270)
{
    T535Nat(ctx, 0x8279B270);
    __imp__sub_8279B270(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279B3F0);
PPC_FUNC(sub_8279B3F0)
{
    T535Nat(ctx, 0x8279B3F0);
    __imp__sub_8279B3F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279B658);
PPC_FUNC(sub_8279B658)
{
    T535Nat(ctx, 0x8279B658);
    __imp__sub_8279B658(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8279BD78);
PPC_FUNC(sub_8279BD78)
{
    T535Nat(ctx, 0x8279BD78);
    __imp__sub_8279BD78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827A7608);
PPC_FUNC(sub_827A7608)
{
    T535Nat(ctx, 0x827A7608);
    __imp__sub_827A7608(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827A7788);
PPC_FUNC(sub_827A7788)
{
    T535Nat(ctx, 0x827A7788);
    __imp__sub_827A7788(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827A7A08);
PPC_FUNC(sub_827A7A08)
{
    T535Nat(ctx, 0x827A7A08);
    __imp__sub_827A7A08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827A7AB0);
PPC_FUNC(sub_827A7AB0)
{
    T535Nat(ctx, 0x827A7AB0);
    __imp__sub_827A7AB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827A7B80);
PPC_FUNC(sub_827A7B80)
{
    T535Nat(ctx, 0x827A7B80);
    __imp__sub_827A7B80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827A8060);
PPC_FUNC(sub_827A8060)
{
    T535Nat(ctx, 0x827A8060);
    __imp__sub_827A8060(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827ABC78);
PPC_FUNC(sub_827ABC78)
{
    T535Nat(ctx, 0x827ABC78);
    __imp__sub_827ABC78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827AE6A0);
PPC_FUNC(sub_827AE6A0)
{
    T535Nat(ctx, 0x827AE6A0);
    __imp__sub_827AE6A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827AE708);
PPC_FUNC(sub_827AE708)
{
    T535Nat(ctx, 0x827AE708);
    __imp__sub_827AE708(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827AE770);
PPC_FUNC(sub_827AE770)
{
    T535Nat(ctx, 0x827AE770);
    __imp__sub_827AE770(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827AE7D8);
PPC_FUNC(sub_827AE7D8)
{
    T535Nat(ctx, 0x827AE7D8);
    __imp__sub_827AE7D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827AE840);
PPC_FUNC(sub_827AE840)
{
    T535Nat(ctx, 0x827AE840);
    __imp__sub_827AE840(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8728);
PPC_FUNC(sub_827B8728)
{
    T535Nat(ctx, 0x827B8728);
    __imp__sub_827B8728(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8AD8);
PPC_FUNC(sub_827B8AD8)
{
    T535Nat(ctx, 0x827B8AD8);
    __imp__sub_827B8AD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8B68);
PPC_FUNC(sub_827B8B68)
{
    T535Nat(ctx, 0x827B8B68);
    __imp__sub_827B8B68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8C18);
PPC_FUNC(sub_827B8C18)
{
    T535Nat(ctx, 0x827B8C18);
    __imp__sub_827B8C18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8C90);
PPC_FUNC(sub_827B8C90)
{
    T535Nat(ctx, 0x827B8C90);
    __imp__sub_827B8C90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8CF0);
PPC_FUNC(sub_827B8CF0)
{
    T535Nat(ctx, 0x827B8CF0);
    __imp__sub_827B8CF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8D50);
PPC_FUNC(sub_827B8D50)
{
    T535Nat(ctx, 0x827B8D50);
    __imp__sub_827B8D50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B8D90);
PPC_FUNC(sub_827B8D90)
{
    T535Nat(ctx, 0x827B8D90);
    __imp__sub_827B8D90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B90A8);
PPC_FUNC(sub_827B90A8)
{
    T535Nat(ctx, 0x827B90A8);
    __imp__sub_827B90A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9258);
PPC_FUNC(sub_827B9258)
{
    T535Nat(ctx, 0x827B9258);
    __imp__sub_827B9258(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B92F8);
PPC_FUNC(sub_827B92F8)
{
    T535Nat(ctx, 0x827B92F8);
    __imp__sub_827B92F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9330);
PPC_FUNC(sub_827B9330)
{
    T535Nat(ctx, 0x827B9330);
    __imp__sub_827B9330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B93A8);
PPC_FUNC(sub_827B93A8)
{
    T535Nat(ctx, 0x827B93A8);
    __imp__sub_827B93A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9420);
PPC_FUNC(sub_827B9420)
{
    T535Nat(ctx, 0x827B9420);
    __imp__sub_827B9420(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9458);
PPC_FUNC(sub_827B9458)
{
    T535Nat(ctx, 0x827B9458);
    __imp__sub_827B9458(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B94D0);
PPC_FUNC(sub_827B94D0)
{
    T535Nat(ctx, 0x827B94D0);
    __imp__sub_827B94D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9538);
PPC_FUNC(sub_827B9538)
{
    T535Nat(ctx, 0x827B9538);
    __imp__sub_827B9538(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B95E0);
PPC_FUNC(sub_827B95E0)
{
    T535Nat(ctx, 0x827B95E0);
    __imp__sub_827B95E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9680);
PPC_FUNC(sub_827B9680)
{
    T535Nat(ctx, 0x827B9680);
    __imp__sub_827B9680(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B96F8);
PPC_FUNC(sub_827B96F8)
{
    T535Nat(ctx, 0x827B96F8);
    __imp__sub_827B96F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9778);
PPC_FUNC(sub_827B9778)
{
    T535Nat(ctx, 0x827B9778);
    __imp__sub_827B9778(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B97F8);
PPC_FUNC(sub_827B97F8)
{
    T535Nat(ctx, 0x827B97F8);
    __imp__sub_827B97F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9858);
PPC_FUNC(sub_827B9858)
{
    T535Nat(ctx, 0x827B9858);
    __imp__sub_827B9858(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B98B8);
PPC_FUNC(sub_827B98B8)
{
    T535Nat(ctx, 0x827B98B8);
    __imp__sub_827B98B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9938);
PPC_FUNC(sub_827B9938)
{
    T535Nat(ctx, 0x827B9938);
    __imp__sub_827B9938(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B99B8);
PPC_FUNC(sub_827B99B8)
{
    T535Nat(ctx, 0x827B99B8);
    __imp__sub_827B99B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9A30);
PPC_FUNC(sub_827B9A30)
{
    T535Nat(ctx, 0x827B9A30);
    __imp__sub_827B9A30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9A90);
PPC_FUNC(sub_827B9A90)
{
    T535Nat(ctx, 0x827B9A90);
    __imp__sub_827B9A90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9AF8);
PPC_FUNC(sub_827B9AF8)
{
    T535Nat(ctx, 0x827B9AF8);
    __imp__sub_827B9AF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9BA0);
PPC_FUNC(sub_827B9BA0)
{
    T535Nat(ctx, 0x827B9BA0);
    __imp__sub_827B9BA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9C48);
PPC_FUNC(sub_827B9C48)
{
    T535Nat(ctx, 0x827B9C48);
    __imp__sub_827B9C48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9CB8);
PPC_FUNC(sub_827B9CB8)
{
    T535Nat(ctx, 0x827B9CB8);
    __imp__sub_827B9CB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9D28);
PPC_FUNC(sub_827B9D28)
{
    T535Nat(ctx, 0x827B9D28);
    __imp__sub_827B9D28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9D90);
PPC_FUNC(sub_827B9D90)
{
    T535Nat(ctx, 0x827B9D90);
    __imp__sub_827B9D90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9E38);
PPC_FUNC(sub_827B9E38)
{
    T535Nat(ctx, 0x827B9E38);
    __imp__sub_827B9E38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9ED8);
PPC_FUNC(sub_827B9ED8)
{
    T535Nat(ctx, 0x827B9ED8);
    __imp__sub_827B9ED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9F40);
PPC_FUNC(sub_827B9F40)
{
    T535Nat(ctx, 0x827B9F40);
    __imp__sub_827B9F40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827B9FE8);
PPC_FUNC(sub_827B9FE8)
{
    T535Nat(ctx, 0x827B9FE8);
    __imp__sub_827B9FE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA090);
PPC_FUNC(sub_827BA090)
{
    T535Nat(ctx, 0x827BA090);
    __imp__sub_827BA090(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA138);
PPC_FUNC(sub_827BA138)
{
    T535Nat(ctx, 0x827BA138);
    __imp__sub_827BA138(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA1E0);
PPC_FUNC(sub_827BA1E0)
{
    T535Nat(ctx, 0x827BA1E0);
    __imp__sub_827BA1E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA288);
PPC_FUNC(sub_827BA288)
{
    T535Nat(ctx, 0x827BA288);
    __imp__sub_827BA288(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA328);
PPC_FUNC(sub_827BA328)
{
    T535Nat(ctx, 0x827BA328);
    __imp__sub_827BA328(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA388);
PPC_FUNC(sub_827BA388)
{
    T535Nat(ctx, 0x827BA388);
    __imp__sub_827BA388(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA3C0);
PPC_FUNC(sub_827BA3C0)
{
    T535Nat(ctx, 0x827BA3C0);
    __imp__sub_827BA3C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA428);
PPC_FUNC(sub_827BA428)
{
    T535Nat(ctx, 0x827BA428);
    __imp__sub_827BA428(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA4D0);
PPC_FUNC(sub_827BA4D0)
{
    T535Nat(ctx, 0x827BA4D0);
    __imp__sub_827BA4D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA590);
PPC_FUNC(sub_827BA590)
{
    T535Nat(ctx, 0x827BA590);
    __imp__sub_827BA590(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA5F0);
PPC_FUNC(sub_827BA5F0)
{
    T535Nat(ctx, 0x827BA5F0);
    __imp__sub_827BA5F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA650);
PPC_FUNC(sub_827BA650)
{
    T535Nat(ctx, 0x827BA650);
    __imp__sub_827BA650(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BA6B8);
PPC_FUNC(sub_827BA6B8)
{
    T535Nat(ctx, 0x827BA6B8);
    __imp__sub_827BA6B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BABE8);
PPC_FUNC(sub_827BABE8)
{
    T535Nat(ctx, 0x827BABE8);
    __imp__sub_827BABE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BAC50);
PPC_FUNC(sub_827BAC50)
{
    T535Nat(ctx, 0x827BAC50);
    __imp__sub_827BAC50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BACF0);
PPC_FUNC(sub_827BACF0)
{
    T535Nat(ctx, 0x827BACF0);
    __imp__sub_827BACF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BAD50);
PPC_FUNC(sub_827BAD50)
{
    T535Nat(ctx, 0x827BAD50);
    __imp__sub_827BAD50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BADF0);
PPC_FUNC(sub_827BADF0)
{
    T535Nat(ctx, 0x827BADF0);
    __imp__sub_827BADF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BAE50);
PPC_FUNC(sub_827BAE50)
{
    T535Nat(ctx, 0x827BAE50);
    __imp__sub_827BAE50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BAEF0);
PPC_FUNC(sub_827BAEF0)
{
    T535Nat(ctx, 0x827BAEF0);
    __imp__sub_827BAEF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BAF50);
PPC_FUNC(sub_827BAF50)
{
    T535Nat(ctx, 0x827BAF50);
    __imp__sub_827BAF50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BAFF0);
PPC_FUNC(sub_827BAFF0)
{
    T535Nat(ctx, 0x827BAFF0);
    __imp__sub_827BAFF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB050);
PPC_FUNC(sub_827BB050)
{
    T535Nat(ctx, 0x827BB050);
    __imp__sub_827BB050(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB0F0);
PPC_FUNC(sub_827BB0F0)
{
    T535Nat(ctx, 0x827BB0F0);
    __imp__sub_827BB0F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB150);
PPC_FUNC(sub_827BB150)
{
    T535Nat(ctx, 0x827BB150);
    __imp__sub_827BB150(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB1F0);
PPC_FUNC(sub_827BB1F0)
{
    T535Nat(ctx, 0x827BB1F0);
    __imp__sub_827BB1F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB340);
PPC_FUNC(sub_827BB340)
{
    T535Nat(ctx, 0x827BB340);
    __imp__sub_827BB340(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB3E8);
PPC_FUNC(sub_827BB3E8)
{
    T535Nat(ctx, 0x827BB3E8);
    __imp__sub_827BB3E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB490);
PPC_FUNC(sub_827BB490)
{
    T535Nat(ctx, 0x827BB490);
    __imp__sub_827BB490(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB538);
PPC_FUNC(sub_827BB538)
{
    T535Nat(ctx, 0x827BB538);
    __imp__sub_827BB538(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB5E0);
PPC_FUNC(sub_827BB5E0)
{
    T535Nat(ctx, 0x827BB5E0);
    __imp__sub_827BB5E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB688);
PPC_FUNC(sub_827BB688)
{
    T535Nat(ctx, 0x827BB688);
    __imp__sub_827BB688(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB748);
PPC_FUNC(sub_827BB748)
{
    T535Nat(ctx, 0x827BB748);
    __imp__sub_827BB748(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB808);
PPC_FUNC(sub_827BB808)
{
    T535Nat(ctx, 0x827BB808);
    __imp__sub_827BB808(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB8C8);
PPC_FUNC(sub_827BB8C8)
{
    T535Nat(ctx, 0x827BB8C8);
    __imp__sub_827BB8C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB980);
PPC_FUNC(sub_827BB980)
{
    T535Nat(ctx, 0x827BB980);
    __imp__sub_827BB980(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BB9F0);
PPC_FUNC(sub_827BB9F0)
{
    T535Nat(ctx, 0x827BB9F0);
    __imp__sub_827BB9F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBA68);
PPC_FUNC(sub_827BBA68)
{
    T535Nat(ctx, 0x827BBA68);
    __imp__sub_827BBA68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBAD8);
PPC_FUNC(sub_827BBAD8)
{
    T535Nat(ctx, 0x827BBAD8);
    __imp__sub_827BBAD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBB38);
PPC_FUNC(sub_827BBB38)
{
    T535Nat(ctx, 0x827BBB38);
    __imp__sub_827BBB38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBB98);
PPC_FUNC(sub_827BBB98)
{
    T535Nat(ctx, 0x827BBB98);
    __imp__sub_827BBB98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBC20);
PPC_FUNC(sub_827BBC20)
{
    T535Nat(ctx, 0x827BBC20);
    __imp__sub_827BBC20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBCB0);
PPC_FUNC(sub_827BBCB0)
{
    T535Nat(ctx, 0x827BBCB0);
    __imp__sub_827BBCB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBD58);
PPC_FUNC(sub_827BBD58)
{
    T535Nat(ctx, 0x827BBD58);
    __imp__sub_827BBD58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBDC8);
PPC_FUNC(sub_827BBDC8)
{
    T535Nat(ctx, 0x827BBDC8);
    __imp__sub_827BBDC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBE38);
PPC_FUNC(sub_827BBE38)
{
    T535Nat(ctx, 0x827BBE38);
    __imp__sub_827BBE38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBE98);
PPC_FUNC(sub_827BBE98)
{
    T535Nat(ctx, 0x827BBE98);
    __imp__sub_827BBE98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBEF8);
PPC_FUNC(sub_827BBEF8)
{
    T535Nat(ctx, 0x827BBEF8);
    __imp__sub_827BBEF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBF30);
PPC_FUNC(sub_827BBF30)
{
    T535Nat(ctx, 0x827BBF30);
    __imp__sub_827BBF30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBF90);
PPC_FUNC(sub_827BBF90)
{
    T535Nat(ctx, 0x827BBF90);
    __imp__sub_827BBF90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BBFC8);
PPC_FUNC(sub_827BBFC8)
{
    T535Nat(ctx, 0x827BBFC8);
    __imp__sub_827BBFC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC000);
PPC_FUNC(sub_827BC000)
{
    T535Nat(ctx, 0x827BC000);
    __imp__sub_827BC000(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC038);
PPC_FUNC(sub_827BC038)
{
    T535Nat(ctx, 0x827BC038);
    __imp__sub_827BC038(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC098);
PPC_FUNC(sub_827BC098)
{
    T535Nat(ctx, 0x827BC098);
    __imp__sub_827BC098(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC0F8);
PPC_FUNC(sub_827BC0F8)
{
    T535Nat(ctx, 0x827BC0F8);
    __imp__sub_827BC0F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC130);
PPC_FUNC(sub_827BC130)
{
    T535Nat(ctx, 0x827BC130);
    __imp__sub_827BC130(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC190);
PPC_FUNC(sub_827BC190)
{
    T535Nat(ctx, 0x827BC190);
    __imp__sub_827BC190(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC1F0);
PPC_FUNC(sub_827BC1F0)
{
    T535Nat(ctx, 0x827BC1F0);
    __imp__sub_827BC1F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC250);
PPC_FUNC(sub_827BC250)
{
    T535Nat(ctx, 0x827BC250);
    __imp__sub_827BC250(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC7D8);
PPC_FUNC(sub_827BC7D8)
{
    T535Nat(ctx, 0x827BC7D8);
    __imp__sub_827BC7D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC880);
PPC_FUNC(sub_827BC880)
{
    T535Nat(ctx, 0x827BC880);
    __imp__sub_827BC880(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BC958);
PPC_FUNC(sub_827BC958)
{
    T535Nat(ctx, 0x827BC958);
    __imp__sub_827BC958(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCAC8);
PPC_FUNC(sub_827BCAC8)
{
    T535Nat(ctx, 0x827BCAC8);
    __imp__sub_827BCAC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCB68);
PPC_FUNC(sub_827BCB68)
{
    T535Nat(ctx, 0x827BCB68);
    __imp__sub_827BCB68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCC30);
PPC_FUNC(sub_827BCC30)
{
    T535Nat(ctx, 0x827BCC30);
    __imp__sub_827BCC30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCCD8);
PPC_FUNC(sub_827BCCD8)
{
    T535Nat(ctx, 0x827BCCD8);
    __imp__sub_827BCCD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCD80);
PPC_FUNC(sub_827BCD80)
{
    T535Nat(ctx, 0x827BCD80);
    __imp__sub_827BCD80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCE58);
PPC_FUNC(sub_827BCE58)
{
    T535Nat(ctx, 0x827BCE58);
    __imp__sub_827BCE58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCEF8);
PPC_FUNC(sub_827BCEF8)
{
    T535Nat(ctx, 0x827BCEF8);
    __imp__sub_827BCEF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BCF80);
PPC_FUNC(sub_827BCF80)
{
    T535Nat(ctx, 0x827BCF80);
    __imp__sub_827BCF80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BDFA0);
PPC_FUNC(sub_827BDFA0)
{
    T535Nat(ctx, 0x827BDFA0);
    __imp__sub_827BDFA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BE120);
PPC_FUNC(sub_827BE120)
{
    T535Nat(ctx, 0x827BE120);
    __imp__sub_827BE120(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827BE2A0);
PPC_FUNC(sub_827BE2A0)
{
    T535Nat(ctx, 0x827BE2A0);
    __imp__sub_827BE2A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CD6F8);
PPC_FUNC(sub_827CD6F8)
{
    T535Nat(ctx, 0x827CD6F8);
    __imp__sub_827CD6F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CD7A0);
PPC_FUNC(sub_827CD7A0)
{
    T535Nat(ctx, 0x827CD7A0);
    __imp__sub_827CD7A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CD9A8);
PPC_FUNC(sub_827CD9A8)
{
    T535Nat(ctx, 0x827CD9A8);
    __imp__sub_827CD9A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDAE8);
PPC_FUNC(sub_827CDAE8)
{
    T535Nat(ctx, 0x827CDAE8);
    __imp__sub_827CDAE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDB80);
PPC_FUNC(sub_827CDB80)
{
    T535Nat(ctx, 0x827CDB80);
    __imp__sub_827CDB80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDC18);
PPC_FUNC(sub_827CDC18)
{
    T535Nat(ctx, 0x827CDC18);
    __imp__sub_827CDC18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDC78);
PPC_FUNC(sub_827CDC78)
{
    T535Nat(ctx, 0x827CDC78);
    __imp__sub_827CDC78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDD10);
PPC_FUNC(sub_827CDD10)
{
    T535Nat(ctx, 0x827CDD10);
    __imp__sub_827CDD10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDD78);
PPC_FUNC(sub_827CDD78)
{
    T535Nat(ctx, 0x827CDD78);
    __imp__sub_827CDD78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDDE8);
PPC_FUNC(sub_827CDDE8)
{
    T535Nat(ctx, 0x827CDDE8);
    __imp__sub_827CDDE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDE60);
PPC_FUNC(sub_827CDE60)
{
    T535Nat(ctx, 0x827CDE60);
    __imp__sub_827CDE60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDEF8);
PPC_FUNC(sub_827CDEF8)
{
    T535Nat(ctx, 0x827CDEF8);
    __imp__sub_827CDEF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDF58);
PPC_FUNC(sub_827CDF58)
{
    T535Nat(ctx, 0x827CDF58);
    __imp__sub_827CDF58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CDFF0);
PPC_FUNC(sub_827CDFF0)
{
    T535Nat(ctx, 0x827CDFF0);
    __imp__sub_827CDFF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE050);
PPC_FUNC(sub_827CE050)
{
    T535Nat(ctx, 0x827CE050);
    __imp__sub_827CE050(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE0F0);
PPC_FUNC(sub_827CE0F0)
{
    T535Nat(ctx, 0x827CE0F0);
    __imp__sub_827CE0F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE188);
PPC_FUNC(sub_827CE188)
{
    T535Nat(ctx, 0x827CE188);
    __imp__sub_827CE188(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE1E8);
PPC_FUNC(sub_827CE1E8)
{
    T535Nat(ctx, 0x827CE1E8);
    __imp__sub_827CE1E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE280);
PPC_FUNC(sub_827CE280)
{
    T535Nat(ctx, 0x827CE280);
    __imp__sub_827CE280(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE2E0);
PPC_FUNC(sub_827CE2E0)
{
    T535Nat(ctx, 0x827CE2E0);
    __imp__sub_827CE2E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE378);
PPC_FUNC(sub_827CE378)
{
    T535Nat(ctx, 0x827CE378);
    __imp__sub_827CE378(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE3D8);
PPC_FUNC(sub_827CE3D8)
{
    T535Nat(ctx, 0x827CE3D8);
    __imp__sub_827CE3D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE470);
PPC_FUNC(sub_827CE470)
{
    T535Nat(ctx, 0x827CE470);
    __imp__sub_827CE470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE4D0);
PPC_FUNC(sub_827CE4D0)
{
    T535Nat(ctx, 0x827CE4D0);
    __imp__sub_827CE4D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE568);
PPC_FUNC(sub_827CE568)
{
    T535Nat(ctx, 0x827CE568);
    __imp__sub_827CE568(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE5C8);
PPC_FUNC(sub_827CE5C8)
{
    T535Nat(ctx, 0x827CE5C8);
    __imp__sub_827CE5C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE660);
PPC_FUNC(sub_827CE660)
{
    T535Nat(ctx, 0x827CE660);
    __imp__sub_827CE660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE6C0);
PPC_FUNC(sub_827CE6C0)
{
    T535Nat(ctx, 0x827CE6C0);
    __imp__sub_827CE6C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE768);
PPC_FUNC(sub_827CE768)
{
    T535Nat(ctx, 0x827CE768);
    __imp__sub_827CE768(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE808);
PPC_FUNC(sub_827CE808)
{
    T535Nat(ctx, 0x827CE808);
    __imp__sub_827CE808(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE8A0);
PPC_FUNC(sub_827CE8A0)
{
    T535Nat(ctx, 0x827CE8A0);
    __imp__sub_827CE8A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE900);
PPC_FUNC(sub_827CE900)
{
    T535Nat(ctx, 0x827CE900);
    __imp__sub_827CE900(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CE9A0);
PPC_FUNC(sub_827CE9A0)
{
    T535Nat(ctx, 0x827CE9A0);
    __imp__sub_827CE9A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEA40);
PPC_FUNC(sub_827CEA40)
{
    T535Nat(ctx, 0x827CEA40);
    __imp__sub_827CEA40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEAE0);
PPC_FUNC(sub_827CEAE0)
{
    T535Nat(ctx, 0x827CEAE0);
    __imp__sub_827CEAE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEB78);
PPC_FUNC(sub_827CEB78)
{
    T535Nat(ctx, 0x827CEB78);
    __imp__sub_827CEB78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEBD8);
PPC_FUNC(sub_827CEBD8)
{
    T535Nat(ctx, 0x827CEBD8);
    __imp__sub_827CEBD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEC70);
PPC_FUNC(sub_827CEC70)
{
    T535Nat(ctx, 0x827CEC70);
    __imp__sub_827CEC70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CECD0);
PPC_FUNC(sub_827CECD0)
{
    T535Nat(ctx, 0x827CECD0);
    __imp__sub_827CECD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CED68);
PPC_FUNC(sub_827CED68)
{
    T535Nat(ctx, 0x827CED68);
    __imp__sub_827CED68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEDC8);
PPC_FUNC(sub_827CEDC8)
{
    T535Nat(ctx, 0x827CEDC8);
    __imp__sub_827CEDC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEE68);
PPC_FUNC(sub_827CEE68)
{
    T535Nat(ctx, 0x827CEE68);
    __imp__sub_827CEE68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEEC0);
PPC_FUNC(sub_827CEEC0)
{
    T535Nat(ctx, 0x827CEEC0);
    __imp__sub_827CEEC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEF28);
PPC_FUNC(sub_827CEF28)
{
    T535Nat(ctx, 0x827CEF28);
    __imp__sub_827CEF28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CEFA8);
PPC_FUNC(sub_827CEFA8)
{
    T535Nat(ctx, 0x827CEFA8);
    __imp__sub_827CEFA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF010);
PPC_FUNC(sub_827CF010)
{
    T535Nat(ctx, 0x827CF010);
    __imp__sub_827CF010(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF090);
PPC_FUNC(sub_827CF090)
{
    T535Nat(ctx, 0x827CF090);
    __imp__sub_827CF090(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF0F8);
PPC_FUNC(sub_827CF0F8)
{
    T535Nat(ctx, 0x827CF0F8);
    __imp__sub_827CF0F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF180);
PPC_FUNC(sub_827CF180)
{
    T535Nat(ctx, 0x827CF180);
    __imp__sub_827CF180(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF240);
PPC_FUNC(sub_827CF240)
{
    T535Nat(ctx, 0x827CF240);
    __imp__sub_827CF240(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF310);
PPC_FUNC(sub_827CF310)
{
    T535Nat(ctx, 0x827CF310);
    __imp__sub_827CF310(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF3D0);
PPC_FUNC(sub_827CF3D0)
{
    T535Nat(ctx, 0x827CF3D0);
    __imp__sub_827CF3D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF4A0);
PPC_FUNC(sub_827CF4A0)
{
    T535Nat(ctx, 0x827CF4A0);
    __imp__sub_827CF4A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF560);
PPC_FUNC(sub_827CF560)
{
    T535Nat(ctx, 0x827CF560);
    __imp__sub_827CF560(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF660);
PPC_FUNC(sub_827CF660)
{
    T535Nat(ctx, 0x827CF660);
    __imp__sub_827CF660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF6F8);
PPC_FUNC(sub_827CF6F8)
{
    T535Nat(ctx, 0x827CF6F8);
    __imp__sub_827CF6F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF750);
PPC_FUNC(sub_827CF750)
{
    T535Nat(ctx, 0x827CF750);
    __imp__sub_827CF750(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF7B0);
PPC_FUNC(sub_827CF7B0)
{
    T535Nat(ctx, 0x827CF7B0);
    __imp__sub_827CF7B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF848);
PPC_FUNC(sub_827CF848)
{
    T535Nat(ctx, 0x827CF848);
    __imp__sub_827CF848(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF8A8);
PPC_FUNC(sub_827CF8A8)
{
    T535Nat(ctx, 0x827CF8A8);
    __imp__sub_827CF8A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF940);
PPC_FUNC(sub_827CF940)
{
    T535Nat(ctx, 0x827CF940);
    __imp__sub_827CF940(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CF9A0);
PPC_FUNC(sub_827CF9A0)
{
    T535Nat(ctx, 0x827CF9A0);
    __imp__sub_827CF9A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CFA78);
PPC_FUNC(sub_827CFA78)
{
    T535Nat(ctx, 0x827CFA78);
    __imp__sub_827CFA78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827CFB18);
PPC_FUNC(sub_827CFB18)
{
    T535Nat(ctx, 0x827CFB18);
    __imp__sub_827CFB18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D0348);
PPC_FUNC(sub_827D0348)
{
    T535Nat(ctx, 0x827D0348);
    __imp__sub_827D0348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D03A8);
PPC_FUNC(sub_827D03A8)
{
    T535Nat(ctx, 0x827D03A8);
    __imp__sub_827D03A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D0660);
PPC_FUNC(sub_827D0660)
{
    T535Nat(ctx, 0x827D0660);
    __imp__sub_827D0660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D06F8);
PPC_FUNC(sub_827D06F8)
{
    T535Nat(ctx, 0x827D06F8);
    __imp__sub_827D06F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D0778);
PPC_FUNC(sub_827D0778)
{
    T535Nat(ctx, 0x827D0778);
    __imp__sub_827D0778(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D0818);
PPC_FUNC(sub_827D0818)
{
    T535Nat(ctx, 0x827D0818);
    __imp__sub_827D0818(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D1C30);
PPC_FUNC(sub_827D1C30)
{
    T535Nat(ctx, 0x827D1C30);
    __imp__sub_827D1C30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D1C90);
PPC_FUNC(sub_827D1C90)
{
    T535Nat(ctx, 0x827D1C90);
    __imp__sub_827D1C90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D1CF0);
PPC_FUNC(sub_827D1CF0)
{
    T535Nat(ctx, 0x827D1CF0);
    __imp__sub_827D1CF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D1D50);
PPC_FUNC(sub_827D1D50)
{
    T535Nat(ctx, 0x827D1D50);
    __imp__sub_827D1D50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D1DB8);
PPC_FUNC(sub_827D1DB8)
{
    T535Nat(ctx, 0x827D1DB8);
    __imp__sub_827D1DB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827D26A8);
PPC_FUNC(sub_827D26A8)
{
    T535Nat(ctx, 0x827D26A8);
    __imp__sub_827D26A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DA530);
PPC_FUNC(sub_827DA530)
{
    T535Nat(ctx, 0x827DA530);
    __imp__sub_827DA530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DA608);
PPC_FUNC(sub_827DA608)
{
    T535Nat(ctx, 0x827DA608);
    __imp__sub_827DA608(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DAAB8);
PPC_FUNC(sub_827DAAB8)
{
    T535Nat(ctx, 0x827DAAB8);
    __imp__sub_827DAAB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DAB20);
PPC_FUNC(sub_827DAB20)
{
    T535Nat(ctx, 0x827DAB20);
    __imp__sub_827DAB20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DAB90);
PPC_FUNC(sub_827DAB90)
{
    T535Nat(ctx, 0x827DAB90);
    __imp__sub_827DAB90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DAC38);
PPC_FUNC(sub_827DAC38)
{
    T535Nat(ctx, 0x827DAC38);
    __imp__sub_827DAC38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DACD8);
PPC_FUNC(sub_827DACD8)
{
    T535Nat(ctx, 0x827DACD8);
    __imp__sub_827DACD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DAD48);
PPC_FUNC(sub_827DAD48)
{
    T535Nat(ctx, 0x827DAD48);
    __imp__sub_827DAD48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DADB8);
PPC_FUNC(sub_827DADB8)
{
    T535Nat(ctx, 0x827DADB8);
    __imp__sub_827DADB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DAE18);
PPC_FUNC(sub_827DAE18)
{
    T535Nat(ctx, 0x827DAE18);
    __imp__sub_827DAE18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827DAE78);
PPC_FUNC(sub_827DAE78)
{
    T535Nat(ctx, 0x827DAE78);
    __imp__sub_827DAE78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E17C8);
PPC_FUNC(sub_827E17C8)
{
    T535Nat(ctx, 0x827E17C8);
    __imp__sub_827E17C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1828);
PPC_FUNC(sub_827E1828)
{
    T535Nat(ctx, 0x827E1828);
    __imp__sub_827E1828(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1908);
PPC_FUNC(sub_827E1908)
{
    T535Nat(ctx, 0x827E1908);
    __imp__sub_827E1908(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E19B0);
PPC_FUNC(sub_827E19B0)
{
    T535Nat(ctx, 0x827E19B0);
    __imp__sub_827E19B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1A08);
PPC_FUNC(sub_827E1A08)
{
    T535Nat(ctx, 0x827E1A08);
    __imp__sub_827E1A08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1A80);
PPC_FUNC(sub_827E1A80)
{
    T535Nat(ctx, 0x827E1A80);
    __imp__sub_827E1A80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1B20);
PPC_FUNC(sub_827E1B20)
{
    T535Nat(ctx, 0x827E1B20);
    __imp__sub_827E1B20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1B78);
PPC_FUNC(sub_827E1B78)
{
    T535Nat(ctx, 0x827E1B78);
    __imp__sub_827E1B78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1BD8);
PPC_FUNC(sub_827E1BD8)
{
    T535Nat(ctx, 0x827E1BD8);
    __imp__sub_827E1BD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1C70);
PPC_FUNC(sub_827E1C70)
{
    T535Nat(ctx, 0x827E1C70);
    __imp__sub_827E1C70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1CD0);
PPC_FUNC(sub_827E1CD0)
{
    T535Nat(ctx, 0x827E1CD0);
    __imp__sub_827E1CD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1D68);
PPC_FUNC(sub_827E1D68)
{
    T535Nat(ctx, 0x827E1D68);
    __imp__sub_827E1D68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1DC8);
PPC_FUNC(sub_827E1DC8)
{
    T535Nat(ctx, 0x827E1DC8);
    __imp__sub_827E1DC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1E60);
PPC_FUNC(sub_827E1E60)
{
    T535Nat(ctx, 0x827E1E60);
    __imp__sub_827E1E60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1EB8);
PPC_FUNC(sub_827E1EB8)
{
    T535Nat(ctx, 0x827E1EB8);
    __imp__sub_827E1EB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1F18);
PPC_FUNC(sub_827E1F18)
{
    T535Nat(ctx, 0x827E1F18);
    __imp__sub_827E1F18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E1FB0);
PPC_FUNC(sub_827E1FB0)
{
    T535Nat(ctx, 0x827E1FB0);
    __imp__sub_827E1FB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2008);
PPC_FUNC(sub_827E2008)
{
    T535Nat(ctx, 0x827E2008);
    __imp__sub_827E2008(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2040);
PPC_FUNC(sub_827E2040)
{
    T535Nat(ctx, 0x827E2040);
    __imp__sub_827E2040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2130);
PPC_FUNC(sub_827E2130)
{
    T535Nat(ctx, 0x827E2130);
    __imp__sub_827E2130(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2168);
PPC_FUNC(sub_827E2168)
{
    T535Nat(ctx, 0x827E2168);
    __imp__sub_827E2168(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E21C8);
PPC_FUNC(sub_827E21C8)
{
    T535Nat(ctx, 0x827E21C8);
    __imp__sub_827E21C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2230);
PPC_FUNC(sub_827E2230)
{
    T535Nat(ctx, 0x827E2230);
    __imp__sub_827E2230(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E22D8);
PPC_FUNC(sub_827E22D8)
{
    T535Nat(ctx, 0x827E22D8);
    __imp__sub_827E22D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2378);
PPC_FUNC(sub_827E2378)
{
    T535Nat(ctx, 0x827E2378);
    __imp__sub_827E2378(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E23D8);
PPC_FUNC(sub_827E23D8)
{
    T535Nat(ctx, 0x827E23D8);
    __imp__sub_827E23D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2880);
PPC_FUNC(sub_827E2880)
{
    T535Nat(ctx, 0x827E2880);
    __imp__sub_827E2880(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2920);
PPC_FUNC(sub_827E2920)
{
    T535Nat(ctx, 0x827E2920);
    __imp__sub_827E2920(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2CC8);
PPC_FUNC(sub_827E2CC8)
{
    T535Nat(ctx, 0x827E2CC8);
    __imp__sub_827E2CC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E2FA0);
PPC_FUNC(sub_827E2FA0)
{
    T535Nat(ctx, 0x827E2FA0);
    __imp__sub_827E2FA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E3040);
PPC_FUNC(sub_827E3040)
{
    T535Nat(ctx, 0x827E3040);
    __imp__sub_827E3040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E30E0);
PPC_FUNC(sub_827E30E0)
{
    T535Nat(ctx, 0x827E30E0);
    __imp__sub_827E30E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E3180);
PPC_FUNC(sub_827E3180)
{
    T535Nat(ctx, 0x827E3180);
    __imp__sub_827E3180(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E3218);
PPC_FUNC(sub_827E3218)
{
    T535Nat(ctx, 0x827E3218);
    __imp__sub_827E3218(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E3280);
PPC_FUNC(sub_827E3280)
{
    T535Nat(ctx, 0x827E3280);
    __imp__sub_827E3280(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E32F0);
PPC_FUNC(sub_827E32F0)
{
    T535Nat(ctx, 0x827E32F0);
    __imp__sub_827E32F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E3388);
PPC_FUNC(sub_827E3388)
{
    T535Nat(ctx, 0x827E3388);
    __imp__sub_827E3388(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E33F8);
PPC_FUNC(sub_827E33F8)
{
    T535Nat(ctx, 0x827E33F8);
    __imp__sub_827E33F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E3DC0);
PPC_FUNC(sub_827E3DC0)
{
    T535Nat(ctx, 0x827E3DC0);
    __imp__sub_827E3DC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E3E28);
PPC_FUNC(sub_827E3E28)
{
    T535Nat(ctx, 0x827E3E28);
    __imp__sub_827E3E28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E4000);
PPC_FUNC(sub_827E4000)
{
    T535Nat(ctx, 0x827E4000);
    __imp__sub_827E4000(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E4060);
PPC_FUNC(sub_827E4060)
{
    T535Nat(ctx, 0x827E4060);
    __imp__sub_827E4060(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827E44B0);
PPC_FUNC(sub_827E44B0)
{
    T535Nat(ctx, 0x827E44B0);
    __imp__sub_827E44B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827EBFC0);
PPC_FUNC(sub_827EBFC0)
{
    T535Nat(ctx, 0x827EBFC0);
    __imp__sub_827EBFC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827EC140);
PPC_FUNC(sub_827EC140)
{
    T535Nat(ctx, 0x827EC140);
    __imp__sub_827EC140(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827EC218);
PPC_FUNC(sub_827EC218)
{
    T535Nat(ctx, 0x827EC218);
    __imp__sub_827EC218(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_827FBCB8);
PPC_FUNC(sub_827FBCB8)
{
    T535Nat(ctx, 0x827FBCB8);
    __imp__sub_827FBCB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82801A20);
PPC_FUNC(sub_82801A20)
{
    T535Nat(ctx, 0x82801A20);
    __imp__sub_82801A20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8280CCB0);
PPC_FUNC(sub_8280CCB0)
{
    T535Nat(ctx, 0x8280CCB0);
    __imp__sub_8280CCB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8281F450);
PPC_FUNC(sub_8281F450)
{
    T535Nat(ctx, 0x8281F450);
    __imp__sub_8281F450(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828322D8);
PPC_FUNC(sub_828322D8)
{
    T535Nat(ctx, 0x828322D8);
    __imp__sub_828322D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828323F8);
PPC_FUNC(sub_828323F8)
{
    T535Nat(ctx, 0x828323F8);
    __imp__sub_828323F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82832430);
PPC_FUNC(sub_82832430)
{
    T535Nat(ctx, 0x82832430);
    __imp__sub_82832430(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828324B8);
PPC_FUNC(sub_828324B8)
{
    T535Nat(ctx, 0x828324B8);
    __imp__sub_828324B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82832558);
PPC_FUNC(sub_82832558)
{
    T535Nat(ctx, 0x82832558);
    __imp__sub_82832558(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828325F8);
PPC_FUNC(sub_828325F8)
{
    T535Nat(ctx, 0x828325F8);
    __imp__sub_828325F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82832A18);
PPC_FUNC(sub_82832A18)
{
    T535Nat(ctx, 0x82832A18);
    __imp__sub_82832A18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284BE98);
PPC_FUNC(sub_8284BE98)
{
    T535Nat(ctx, 0x8284BE98);
    __imp__sub_8284BE98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284BF40);
PPC_FUNC(sub_8284BF40)
{
    T535Nat(ctx, 0x8284BF40);
    __imp__sub_8284BF40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284BFF8);
PPC_FUNC(sub_8284BFF8)
{
    T535Nat(ctx, 0x8284BFF8);
    __imp__sub_8284BFF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C058);
PPC_FUNC(sub_8284C058)
{
    T535Nat(ctx, 0x8284C058);
    __imp__sub_8284C058(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C0B8);
PPC_FUNC(sub_8284C0B8)
{
    T535Nat(ctx, 0x8284C0B8);
    __imp__sub_8284C0B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C118);
PPC_FUNC(sub_8284C118)
{
    T535Nat(ctx, 0x8284C118);
    __imp__sub_8284C118(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C1C8);
PPC_FUNC(sub_8284C1C8)
{
    T535Nat(ctx, 0x8284C1C8);
    __imp__sub_8284C1C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C228);
PPC_FUNC(sub_8284C228)
{
    T535Nat(ctx, 0x8284C228);
    __imp__sub_8284C228(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C288);
PPC_FUNC(sub_8284C288)
{
    T535Nat(ctx, 0x8284C288);
    __imp__sub_8284C288(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C2E8);
PPC_FUNC(sub_8284C2E8)
{
    T535Nat(ctx, 0x8284C2E8);
    __imp__sub_8284C2E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C348);
PPC_FUNC(sub_8284C348)
{
    T535Nat(ctx, 0x8284C348);
    __imp__sub_8284C348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C3A8);
PPC_FUNC(sub_8284C3A8)
{
    T535Nat(ctx, 0x8284C3A8);
    __imp__sub_8284C3A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C760);
PPC_FUNC(sub_8284C760)
{
    T535Nat(ctx, 0x8284C760);
    __imp__sub_8284C760(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C7C0);
PPC_FUNC(sub_8284C7C0)
{
    T535Nat(ctx, 0x8284C7C0);
    __imp__sub_8284C7C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C860);
PPC_FUNC(sub_8284C860)
{
    T535Nat(ctx, 0x8284C860);
    __imp__sub_8284C860(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C8F8);
PPC_FUNC(sub_8284C8F8)
{
    T535Nat(ctx, 0x8284C8F8);
    __imp__sub_8284C8F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C958);
PPC_FUNC(sub_8284C958)
{
    T535Nat(ctx, 0x8284C958);
    __imp__sub_8284C958(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284C9F0);
PPC_FUNC(sub_8284C9F0)
{
    T535Nat(ctx, 0x8284C9F0);
    __imp__sub_8284C9F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284CD88);
PPC_FUNC(sub_8284CD88)
{
    T535Nat(ctx, 0x8284CD88);
    __imp__sub_8284CD88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284CF30);
PPC_FUNC(sub_8284CF30)
{
    T535Nat(ctx, 0x8284CF30);
    __imp__sub_8284CF30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284CFC8);
PPC_FUNC(sub_8284CFC8)
{
    T535Nat(ctx, 0x8284CFC8);
    __imp__sub_8284CFC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284D9D0);
PPC_FUNC(sub_8284D9D0)
{
    T535Nat(ctx, 0x8284D9D0);
    __imp__sub_8284D9D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284DB30);
PPC_FUNC(sub_8284DB30)
{
    T535Nat(ctx, 0x8284DB30);
    __imp__sub_8284DB30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284DBA0);
PPC_FUNC(sub_8284DBA0)
{
    T535Nat(ctx, 0x8284DBA0);
    __imp__sub_8284DBA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284E298);
PPC_FUNC(sub_8284E298)
{
    T535Nat(ctx, 0x8284E298);
    __imp__sub_8284E298(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8284F018);
PPC_FUNC(sub_8284F018)
{
    T535Nat(ctx, 0x8284F018);
    __imp__sub_8284F018(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828546A0);
PPC_FUNC(sub_828546A0)
{
    T535Nat(ctx, 0x828546A0);
    __imp__sub_828546A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82854820);
PPC_FUNC(sub_82854820)
{
    T535Nat(ctx, 0x82854820);
    __imp__sub_82854820(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857278);
PPC_FUNC(sub_82857278)
{
    T535Nat(ctx, 0x82857278);
    __imp__sub_82857278(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828572D8);
PPC_FUNC(sub_828572D8)
{
    T535Nat(ctx, 0x828572D8);
    __imp__sub_828572D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857310);
PPC_FUNC(sub_82857310)
{
    T535Nat(ctx, 0x82857310);
    __imp__sub_82857310(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857348);
PPC_FUNC(sub_82857348)
{
    T535Nat(ctx, 0x82857348);
    __imp__sub_82857348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857530);
PPC_FUNC(sub_82857530)
{
    T535Nat(ctx, 0x82857530);
    __imp__sub_82857530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857588);
PPC_FUNC(sub_82857588)
{
    T535Nat(ctx, 0x82857588);
    __imp__sub_82857588(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828575E8);
PPC_FUNC(sub_828575E8)
{
    T535Nat(ctx, 0x828575E8);
    __imp__sub_828575E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857680);
PPC_FUNC(sub_82857680)
{
    T535Nat(ctx, 0x82857680);
    __imp__sub_82857680(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828576E0);
PPC_FUNC(sub_828576E0)
{
    T535Nat(ctx, 0x828576E0);
    __imp__sub_828576E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857778);
PPC_FUNC(sub_82857778)
{
    T535Nat(ctx, 0x82857778);
    __imp__sub_82857778(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828577D0);
PPC_FUNC(sub_828577D0)
{
    T535Nat(ctx, 0x828577D0);
    __imp__sub_828577D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857940);
PPC_FUNC(sub_82857940)
{
    T535Nat(ctx, 0x82857940);
    __imp__sub_82857940(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857978);
PPC_FUNC(sub_82857978)
{
    T535Nat(ctx, 0x82857978);
    __imp__sub_82857978(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82857CF8);
PPC_FUNC(sub_82857CF8)
{
    T535Nat(ctx, 0x82857CF8);
    __imp__sub_82857CF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82858470);
PPC_FUNC(sub_82858470)
{
    T535Nat(ctx, 0x82858470);
    __imp__sub_82858470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82858680);
PPC_FUNC(sub_82858680)
{
    T535Nat(ctx, 0x82858680);
    __imp__sub_82858680(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828587D8);
PPC_FUNC(sub_828587D8)
{
    T535Nat(ctx, 0x828587D8);
    __imp__sub_828587D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82858938);
PPC_FUNC(sub_82858938)
{
    T535Nat(ctx, 0x82858938);
    __imp__sub_82858938(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82865E18);
PPC_FUNC(sub_82865E18)
{
    T535Nat(ctx, 0x82865E18);
    __imp__sub_82865E18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82865F50);
PPC_FUNC(sub_82865F50)
{
    T535Nat(ctx, 0x82865F50);
    __imp__sub_82865F50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82865F90);
PPC_FUNC(sub_82865F90)
{
    T535Nat(ctx, 0x82865F90);
    __imp__sub_82865F90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866150);
PPC_FUNC(sub_82866150)
{
    T535Nat(ctx, 0x82866150);
    __imp__sub_82866150(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828661B0);
PPC_FUNC(sub_828661B0)
{
    T535Nat(ctx, 0x828661B0);
    __imp__sub_828661B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866350);
PPC_FUNC(sub_82866350)
{
    T535Nat(ctx, 0x82866350);
    __imp__sub_82866350(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828663B8);
PPC_FUNC(sub_828663B8)
{
    T535Nat(ctx, 0x828663B8);
    __imp__sub_828663B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866460);
PPC_FUNC(sub_82866460)
{
    T535Nat(ctx, 0x82866460);
    __imp__sub_82866460(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866500);
PPC_FUNC(sub_82866500)
{
    T535Nat(ctx, 0x82866500);
    __imp__sub_82866500(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866558);
PPC_FUNC(sub_82866558)
{
    T535Nat(ctx, 0x82866558);
    __imp__sub_82866558(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828665B8);
PPC_FUNC(sub_828665B8)
{
    T535Nat(ctx, 0x828665B8);
    __imp__sub_828665B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866618);
PPC_FUNC(sub_82866618)
{
    T535Nat(ctx, 0x82866618);
    __imp__sub_82866618(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866660);
PPC_FUNC(sub_82866660)
{
    T535Nat(ctx, 0x82866660);
    __imp__sub_82866660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866700);
PPC_FUNC(sub_82866700)
{
    T535Nat(ctx, 0x82866700);
    __imp__sub_82866700(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866770);
PPC_FUNC(sub_82866770)
{
    T535Nat(ctx, 0x82866770);
    __imp__sub_82866770(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866998);
PPC_FUNC(sub_82866998)
{
    T535Nat(ctx, 0x82866998);
    __imp__sub_82866998(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866A58);
PPC_FUNC(sub_82866A58)
{
    T535Nat(ctx, 0x82866A58);
    __imp__sub_82866A58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866EA0);
PPC_FUNC(sub_82866EA0)
{
    T535Nat(ctx, 0x82866EA0);
    __imp__sub_82866EA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866F38);
PPC_FUNC(sub_82866F38)
{
    T535Nat(ctx, 0x82866F38);
    __imp__sub_82866F38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82866F98);
PPC_FUNC(sub_82866F98)
{
    T535Nat(ctx, 0x82866F98);
    __imp__sub_82866F98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867030);
PPC_FUNC(sub_82867030)
{
    T535Nat(ctx, 0x82867030);
    __imp__sub_82867030(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867300);
PPC_FUNC(sub_82867300)
{
    T535Nat(ctx, 0x82867300);
    __imp__sub_82867300(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867368);
PPC_FUNC(sub_82867368)
{
    T535Nat(ctx, 0x82867368);
    __imp__sub_82867368(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867410);
PPC_FUNC(sub_82867410)
{
    T535Nat(ctx, 0x82867410);
    __imp__sub_82867410(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828674C0);
PPC_FUNC(sub_828674C0)
{
    T535Nat(ctx, 0x828674C0);
    __imp__sub_828674C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867560);
PPC_FUNC(sub_82867560)
{
    T535Nat(ctx, 0x82867560);
    __imp__sub_82867560(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867598);
PPC_FUNC(sub_82867598)
{
    T535Nat(ctx, 0x82867598);
    __imp__sub_82867598(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867600);
PPC_FUNC(sub_82867600)
{
    T535Nat(ctx, 0x82867600);
    __imp__sub_82867600(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828676A0);
PPC_FUNC(sub_828676A0)
{
    T535Nat(ctx, 0x828676A0);
    __imp__sub_828676A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828676E0);
PPC_FUNC(sub_828676E0)
{
    T535Nat(ctx, 0x828676E0);
    __imp__sub_828676E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867788);
PPC_FUNC(sub_82867788)
{
    T535Nat(ctx, 0x82867788);
    __imp__sub_82867788(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82867828);
PPC_FUNC(sub_82867828)
{
    T535Nat(ctx, 0x82867828);
    __imp__sub_82867828(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82868288);
PPC_FUNC(sub_82868288)
{
    T535Nat(ctx, 0x82868288);
    __imp__sub_82868288(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82868B00);
PPC_FUNC(sub_82868B00)
{
    T535Nat(ctx, 0x82868B00);
    __imp__sub_82868B00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82871B30);
PPC_FUNC(sub_82871B30)
{
    T535Nat(ctx, 0x82871B30);
    __imp__sub_82871B30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82878470);
PPC_FUNC(sub_82878470)
{
    T535Nat(ctx, 0x82878470);
    __imp__sub_82878470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82878518);
PPC_FUNC(sub_82878518)
{
    T535Nat(ctx, 0x82878518);
    __imp__sub_82878518(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828785C0);
PPC_FUNC(sub_828785C0)
{
    T535Nat(ctx, 0x828785C0);
    __imp__sub_828785C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82878668);
PPC_FUNC(sub_82878668)
{
    T535Nat(ctx, 0x82878668);
    __imp__sub_82878668(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82878708);
PPC_FUNC(sub_82878708)
{
    T535Nat(ctx, 0x82878708);
    __imp__sub_82878708(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82878740);
PPC_FUNC(sub_82878740)
{
    T535Nat(ctx, 0x82878740);
    __imp__sub_82878740(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828787A0);
PPC_FUNC(sub_828787A0)
{
    T535Nat(ctx, 0x828787A0);
    __imp__sub_828787A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828797F8);
PPC_FUNC(sub_828797F8)
{
    T535Nat(ctx, 0x828797F8);
    __imp__sub_828797F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82879868);
PPC_FUNC(sub_82879868)
{
    T535Nat(ctx, 0x82879868);
    __imp__sub_82879868(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828798C8);
PPC_FUNC(sub_828798C8)
{
    T535Nat(ctx, 0x828798C8);
    __imp__sub_828798C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82879968);
PPC_FUNC(sub_82879968)
{
    T535Nat(ctx, 0x82879968);
    __imp__sub_82879968(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828799C0);
PPC_FUNC(sub_828799C0)
{
    T535Nat(ctx, 0x828799C0);
    __imp__sub_828799C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82879A40);
PPC_FUNC(sub_82879A40)
{
    T535Nat(ctx, 0x82879A40);
    __imp__sub_82879A40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82879AC0);
PPC_FUNC(sub_82879AC0)
{
    T535Nat(ctx, 0x82879AC0);
    __imp__sub_82879AC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82879FC0);
PPC_FUNC(sub_82879FC0)
{
    T535Nat(ctx, 0x82879FC0);
    __imp__sub_82879FC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82879FF8);
PPC_FUNC(sub_82879FF8)
{
    T535Nat(ctx, 0x82879FF8);
    __imp__sub_82879FF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287A058);
PPC_FUNC(sub_8287A058)
{
    T535Nat(ctx, 0x8287A058);
    __imp__sub_8287A058(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287A098);
PPC_FUNC(sub_8287A098)
{
    T535Nat(ctx, 0x8287A098);
    __imp__sub_8287A098(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287A138);
PPC_FUNC(sub_8287A138)
{
    T535Nat(ctx, 0x8287A138);
    __imp__sub_8287A138(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287A170);
PPC_FUNC(sub_8287A170)
{
    T535Nat(ctx, 0x8287A170);
    __imp__sub_8287A170(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287A1D0);
PPC_FUNC(sub_8287A1D0)
{
    T535Nat(ctx, 0x8287A1D0);
    __imp__sub_8287A1D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287A230);
PPC_FUNC(sub_8287A230)
{
    T535Nat(ctx, 0x8287A230);
    __imp__sub_8287A230(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287A7E0);
PPC_FUNC(sub_8287A7E0)
{
    T535Nat(ctx, 0x8287A7E0);
    __imp__sub_8287A7E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287AEE0);
PPC_FUNC(sub_8287AEE0)
{
    T535Nat(ctx, 0x8287AEE0);
    __imp__sub_8287AEE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287B040);
PPC_FUNC(sub_8287B040)
{
    T535Nat(ctx, 0x8287B040);
    __imp__sub_8287B040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287B7A8);
PPC_FUNC(sub_8287B7A8)
{
    T535Nat(ctx, 0x8287B7A8);
    __imp__sub_8287B7A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287B928);
PPC_FUNC(sub_8287B928)
{
    T535Nat(ctx, 0x8287B928);
    __imp__sub_8287B928(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287BBD0);
PPC_FUNC(sub_8287BBD0)
{
    T535Nat(ctx, 0x8287BBD0);
    __imp__sub_8287BBD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287BD50);
PPC_FUNC(sub_8287BD50)
{
    T535Nat(ctx, 0x8287BD50);
    __imp__sub_8287BD50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8287D988);
PPC_FUNC(sub_8287D988)
{
    T535Nat(ctx, 0x8287D988);
    __imp__sub_8287D988(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828829F0);
PPC_FUNC(sub_828829F0)
{
    T535Nat(ctx, 0x828829F0);
    __imp__sub_828829F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886150);
PPC_FUNC(sub_82886150)
{
    T535Nat(ctx, 0x82886150);
    __imp__sub_82886150(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828861F0);
PPC_FUNC(sub_828861F0)
{
    T535Nat(ctx, 0x828861F0);
    __imp__sub_828861F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886290);
PPC_FUNC(sub_82886290)
{
    T535Nat(ctx, 0x82886290);
    __imp__sub_82886290(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886330);
PPC_FUNC(sub_82886330)
{
    T535Nat(ctx, 0x82886330);
    __imp__sub_82886330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828863D0);
PPC_FUNC(sub_828863D0)
{
    T535Nat(ctx, 0x828863D0);
    __imp__sub_828863D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886440);
PPC_FUNC(sub_82886440)
{
    T535Nat(ctx, 0x82886440);
    __imp__sub_82886440(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828864B0);
PPC_FUNC(sub_828864B0)
{
    T535Nat(ctx, 0x828864B0);
    __imp__sub_828864B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886520);
PPC_FUNC(sub_82886520)
{
    T535Nat(ctx, 0x82886520);
    __imp__sub_82886520(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886588);
PPC_FUNC(sub_82886588)
{
    T535Nat(ctx, 0x82886588);
    __imp__sub_82886588(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886630);
PPC_FUNC(sub_82886630)
{
    T535Nat(ctx, 0x82886630);
    __imp__sub_82886630(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886698);
PPC_FUNC(sub_82886698)
{
    T535Nat(ctx, 0x82886698);
    __imp__sub_82886698(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886760);
PPC_FUNC(sub_82886760)
{
    T535Nat(ctx, 0x82886760);
    __imp__sub_82886760(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886870);
PPC_FUNC(sub_82886870)
{
    T535Nat(ctx, 0x82886870);
    __imp__sub_82886870(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886918);
PPC_FUNC(sub_82886918)
{
    T535Nat(ctx, 0x82886918);
    __imp__sub_82886918(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828869B8);
PPC_FUNC(sub_828869B8)
{
    T535Nat(ctx, 0x828869B8);
    __imp__sub_828869B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886F58);
PPC_FUNC(sub_82886F58)
{
    T535Nat(ctx, 0x82886F58);
    __imp__sub_82886F58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82886FB8);
PPC_FUNC(sub_82886FB8)
{
    T535Nat(ctx, 0x82886FB8);
    __imp__sub_82886FB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887058);
PPC_FUNC(sub_82887058)
{
    T535Nat(ctx, 0x82887058);
    __imp__sub_82887058(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828870F8);
PPC_FUNC(sub_828870F8)
{
    T535Nat(ctx, 0x828870F8);
    __imp__sub_828870F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828871A0);
PPC_FUNC(sub_828871A0)
{
    T535Nat(ctx, 0x828871A0);
    __imp__sub_828871A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887248);
PPC_FUNC(sub_82887248)
{
    T535Nat(ctx, 0x82887248);
    __imp__sub_82887248(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828872F0);
PPC_FUNC(sub_828872F0)
{
    T535Nat(ctx, 0x828872F0);
    __imp__sub_828872F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887398);
PPC_FUNC(sub_82887398)
{
    T535Nat(ctx, 0x82887398);
    __imp__sub_82887398(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828874D8);
PPC_FUNC(sub_828874D8)
{
    T535Nat(ctx, 0x828874D8);
    __imp__sub_828874D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887580);
PPC_FUNC(sub_82887580)
{
    T535Nat(ctx, 0x82887580);
    __imp__sub_82887580(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887628);
PPC_FUNC(sub_82887628)
{
    T535Nat(ctx, 0x82887628);
    __imp__sub_82887628(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828876C8);
PPC_FUNC(sub_828876C8)
{
    T535Nat(ctx, 0x828876C8);
    __imp__sub_828876C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887728);
PPC_FUNC(sub_82887728)
{
    T535Nat(ctx, 0x82887728);
    __imp__sub_82887728(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887788);
PPC_FUNC(sub_82887788)
{
    T535Nat(ctx, 0x82887788);
    __imp__sub_82887788(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828877C0);
PPC_FUNC(sub_828877C0)
{
    T535Nat(ctx, 0x828877C0);
    __imp__sub_828877C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887800);
PPC_FUNC(sub_82887800)
{
    T535Nat(ctx, 0x82887800);
    __imp__sub_82887800(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828878A8);
PPC_FUNC(sub_828878A8)
{
    T535Nat(ctx, 0x828878A8);
    __imp__sub_828878A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887950);
PPC_FUNC(sub_82887950)
{
    T535Nat(ctx, 0x82887950);
    __imp__sub_82887950(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828879F0);
PPC_FUNC(sub_828879F0)
{
    T535Nat(ctx, 0x828879F0);
    __imp__sub_828879F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887EE0);
PPC_FUNC(sub_82887EE0)
{
    T535Nat(ctx, 0x82887EE0);
    __imp__sub_82887EE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82887F80);
PPC_FUNC(sub_82887F80)
{
    T535Nat(ctx, 0x82887F80);
    __imp__sub_82887F80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888000);
PPC_FUNC(sub_82888000)
{
    T535Nat(ctx, 0x82888000);
    __imp__sub_82888000(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888138);
PPC_FUNC(sub_82888138)
{
    T535Nat(ctx, 0x82888138);
    __imp__sub_82888138(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828881F0);
PPC_FUNC(sub_828881F0)
{
    T535Nat(ctx, 0x828881F0);
    __imp__sub_828881F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888250);
PPC_FUNC(sub_82888250)
{
    T535Nat(ctx, 0x82888250);
    __imp__sub_82888250(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888288);
PPC_FUNC(sub_82888288)
{
    T535Nat(ctx, 0x82888288);
    __imp__sub_82888288(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828882C8);
PPC_FUNC(sub_828882C8)
{
    T535Nat(ctx, 0x828882C8);
    __imp__sub_828882C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888368);
PPC_FUNC(sub_82888368)
{
    T535Nat(ctx, 0x82888368);
    __imp__sub_82888368(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828886C0);
PPC_FUNC(sub_828886C0)
{
    T535Nat(ctx, 0x828886C0);
    __imp__sub_828886C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888728);
PPC_FUNC(sub_82888728)
{
    T535Nat(ctx, 0x82888728);
    __imp__sub_82888728(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888790);
PPC_FUNC(sub_82888790)
{
    T535Nat(ctx, 0x82888790);
    __imp__sub_82888790(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888830);
PPC_FUNC(sub_82888830)
{
    T535Nat(ctx, 0x82888830);
    __imp__sub_82888830(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888DD8);
PPC_FUNC(sub_82888DD8)
{
    T535Nat(ctx, 0x82888DD8);
    __imp__sub_82888DD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82888E38);
PPC_FUNC(sub_82888E38)
{
    T535Nat(ctx, 0x82888E38);
    __imp__sub_82888E38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82889548);
PPC_FUNC(sub_82889548)
{
    T535Nat(ctx, 0x82889548);
    __imp__sub_82889548(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82889E18);
PPC_FUNC(sub_82889E18)
{
    T535Nat(ctx, 0x82889E18);
    __imp__sub_82889E18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8288A080);
PPC_FUNC(sub_8288A080)
{
    T535Nat(ctx, 0x8288A080);
    __imp__sub_8288A080(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8288C4B8);
PPC_FUNC(sub_8288C4B8)
{
    T535Nat(ctx, 0x8288C4B8);
    __imp__sub_8288C4B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8288C518);
PPC_FUNC(sub_8288C518)
{
    T535Nat(ctx, 0x8288C518);
    __imp__sub_8288C518(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828936B8);
PPC_FUNC(sub_828936B8)
{
    T535Nat(ctx, 0x828936B8);
    __imp__sub_828936B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82893718);
PPC_FUNC(sub_82893718)
{
    T535Nat(ctx, 0x82893718);
    __imp__sub_82893718(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82893ED8);
PPC_FUNC(sub_82893ED8)
{
    T535Nat(ctx, 0x82893ED8);
    __imp__sub_82893ED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82894588);
PPC_FUNC(sub_82894588)
{
    T535Nat(ctx, 0x82894588);
    __imp__sub_82894588(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82898D88);
PPC_FUNC(sub_82898D88)
{
    T535Nat(ctx, 0x82898D88);
    __imp__sub_82898D88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82898DF8);
PPC_FUNC(sub_82898DF8)
{
    T535Nat(ctx, 0x82898DF8);
    __imp__sub_82898DF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82898E38);
PPC_FUNC(sub_82898E38)
{
    T535Nat(ctx, 0x82898E38);
    __imp__sub_82898E38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82898ED0);
PPC_FUNC(sub_82898ED0)
{
    T535Nat(ctx, 0x82898ED0);
    __imp__sub_82898ED0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82898F30);
PPC_FUNC(sub_82898F30)
{
    T535Nat(ctx, 0x82898F30);
    __imp__sub_82898F30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82898FC8);
PPC_FUNC(sub_82898FC8)
{
    T535Nat(ctx, 0x82898FC8);
    __imp__sub_82898FC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899020);
PPC_FUNC(sub_82899020)
{
    T535Nat(ctx, 0x82899020);
    __imp__sub_82899020(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899090);
PPC_FUNC(sub_82899090)
{
    T535Nat(ctx, 0x82899090);
    __imp__sub_82899090(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899108);
PPC_FUNC(sub_82899108)
{
    T535Nat(ctx, 0x82899108);
    __imp__sub_82899108(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828991A0);
PPC_FUNC(sub_828991A0)
{
    T535Nat(ctx, 0x828991A0);
    __imp__sub_828991A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828991F8);
PPC_FUNC(sub_828991F8)
{
    T535Nat(ctx, 0x828991F8);
    __imp__sub_828991F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899268);
PPC_FUNC(sub_82899268)
{
    T535Nat(ctx, 0x82899268);
    __imp__sub_82899268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828992E0);
PPC_FUNC(sub_828992E0)
{
    T535Nat(ctx, 0x828992E0);
    __imp__sub_828992E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899378);
PPC_FUNC(sub_82899378)
{
    T535Nat(ctx, 0x82899378);
    __imp__sub_82899378(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828993D0);
PPC_FUNC(sub_828993D0)
{
    T535Nat(ctx, 0x828993D0);
    __imp__sub_828993D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899428);
PPC_FUNC(sub_82899428)
{
    T535Nat(ctx, 0x82899428);
    __imp__sub_82899428(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899488);
PPC_FUNC(sub_82899488)
{
    T535Nat(ctx, 0x82899488);
    __imp__sub_82899488(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899520);
PPC_FUNC(sub_82899520)
{
    T535Nat(ctx, 0x82899520);
    __imp__sub_82899520(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899580);
PPC_FUNC(sub_82899580)
{
    T535Nat(ctx, 0x82899580);
    __imp__sub_82899580(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899618);
PPC_FUNC(sub_82899618)
{
    T535Nat(ctx, 0x82899618);
    __imp__sub_82899618(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899678);
PPC_FUNC(sub_82899678)
{
    T535Nat(ctx, 0x82899678);
    __imp__sub_82899678(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899718);
PPC_FUNC(sub_82899718)
{
    T535Nat(ctx, 0x82899718);
    __imp__sub_82899718(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899778);
PPC_FUNC(sub_82899778)
{
    T535Nat(ctx, 0x82899778);
    __imp__sub_82899778(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899810);
PPC_FUNC(sub_82899810)
{
    T535Nat(ctx, 0x82899810);
    __imp__sub_82899810(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899870);
PPC_FUNC(sub_82899870)
{
    T535Nat(ctx, 0x82899870);
    __imp__sub_82899870(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899908);
PPC_FUNC(sub_82899908)
{
    T535Nat(ctx, 0x82899908);
    __imp__sub_82899908(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899960);
PPC_FUNC(sub_82899960)
{
    T535Nat(ctx, 0x82899960);
    __imp__sub_82899960(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828999D0);
PPC_FUNC(sub_828999D0)
{
    T535Nat(ctx, 0x828999D0);
    __imp__sub_828999D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899A70);
PPC_FUNC(sub_82899A70)
{
    T535Nat(ctx, 0x82899A70);
    __imp__sub_82899A70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899AD0);
PPC_FUNC(sub_82899AD0)
{
    T535Nat(ctx, 0x82899AD0);
    __imp__sub_82899AD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899B70);
PPC_FUNC(sub_82899B70)
{
    T535Nat(ctx, 0x82899B70);
    __imp__sub_82899B70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899BD0);
PPC_FUNC(sub_82899BD0)
{
    T535Nat(ctx, 0x82899BD0);
    __imp__sub_82899BD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899C70);
PPC_FUNC(sub_82899C70)
{
    T535Nat(ctx, 0x82899C70);
    __imp__sub_82899C70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899CC8);
PPC_FUNC(sub_82899CC8)
{
    T535Nat(ctx, 0x82899CC8);
    __imp__sub_82899CC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899D28);
PPC_FUNC(sub_82899D28)
{
    T535Nat(ctx, 0x82899D28);
    __imp__sub_82899D28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82899DC0);
PPC_FUNC(sub_82899DC0)
{
    T535Nat(ctx, 0x82899DC0);
    __imp__sub_82899DC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A0B8);
PPC_FUNC(sub_8289A0B8)
{
    T535Nat(ctx, 0x8289A0B8);
    __imp__sub_8289A0B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A118);
PPC_FUNC(sub_8289A118)
{
    T535Nat(ctx, 0x8289A118);
    __imp__sub_8289A118(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A1C0);
PPC_FUNC(sub_8289A1C0)
{
    T535Nat(ctx, 0x8289A1C0);
    __imp__sub_8289A1C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A268);
PPC_FUNC(sub_8289A268)
{
    T535Nat(ctx, 0x8289A268);
    __imp__sub_8289A268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A308);
PPC_FUNC(sub_8289A308)
{
    T535Nat(ctx, 0x8289A308);
    __imp__sub_8289A308(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A370);
PPC_FUNC(sub_8289A370)
{
    T535Nat(ctx, 0x8289A370);
    __imp__sub_8289A370(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A468);
PPC_FUNC(sub_8289A468)
{
    T535Nat(ctx, 0x8289A468);
    __imp__sub_8289A468(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A510);
PPC_FUNC(sub_8289A510)
{
    T535Nat(ctx, 0x8289A510);
    __imp__sub_8289A510(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A5B8);
PPC_FUNC(sub_8289A5B8)
{
    T535Nat(ctx, 0x8289A5B8);
    __imp__sub_8289A5B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A658);
PPC_FUNC(sub_8289A658)
{
    T535Nat(ctx, 0x8289A658);
    __imp__sub_8289A658(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A6B8);
PPC_FUNC(sub_8289A6B8)
{
    T535Nat(ctx, 0x8289A6B8);
    __imp__sub_8289A6B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A718);
PPC_FUNC(sub_8289A718)
{
    T535Nat(ctx, 0x8289A718);
    __imp__sub_8289A718(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A780);
PPC_FUNC(sub_8289A780)
{
    T535Nat(ctx, 0x8289A780);
    __imp__sub_8289A780(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A820);
PPC_FUNC(sub_8289A820)
{
    T535Nat(ctx, 0x8289A820);
    __imp__sub_8289A820(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A888);
PPC_FUNC(sub_8289A888)
{
    T535Nat(ctx, 0x8289A888);
    __imp__sub_8289A888(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A928);
PPC_FUNC(sub_8289A928)
{
    T535Nat(ctx, 0x8289A928);
    __imp__sub_8289A928(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A988);
PPC_FUNC(sub_8289A988)
{
    T535Nat(ctx, 0x8289A988);
    __imp__sub_8289A988(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289A9E8);
PPC_FUNC(sub_8289A9E8)
{
    T535Nat(ctx, 0x8289A9E8);
    __imp__sub_8289A9E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AA28);
PPC_FUNC(sub_8289AA28)
{
    T535Nat(ctx, 0x8289AA28);
    __imp__sub_8289AA28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AAC8);
PPC_FUNC(sub_8289AAC8)
{
    T535Nat(ctx, 0x8289AAC8);
    __imp__sub_8289AAC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AB28);
PPC_FUNC(sub_8289AB28)
{
    T535Nat(ctx, 0x8289AB28);
    __imp__sub_8289AB28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289ABC8);
PPC_FUNC(sub_8289ABC8)
{
    T535Nat(ctx, 0x8289ABC8);
    __imp__sub_8289ABC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AC28);
PPC_FUNC(sub_8289AC28)
{
    T535Nat(ctx, 0x8289AC28);
    __imp__sub_8289AC28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AC88);
PPC_FUNC(sub_8289AC88)
{
    T535Nat(ctx, 0x8289AC88);
    __imp__sub_8289AC88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289ACF0);
PPC_FUNC(sub_8289ACF0)
{
    T535Nat(ctx, 0x8289ACF0);
    __imp__sub_8289ACF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AD90);
PPC_FUNC(sub_8289AD90)
{
    T535Nat(ctx, 0x8289AD90);
    __imp__sub_8289AD90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289ADF0);
PPC_FUNC(sub_8289ADF0)
{
    T535Nat(ctx, 0x8289ADF0);
    __imp__sub_8289ADF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AE50);
PPC_FUNC(sub_8289AE50)
{
    T535Nat(ctx, 0x8289AE50);
    __imp__sub_8289AE50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AEB0);
PPC_FUNC(sub_8289AEB0)
{
    T535Nat(ctx, 0x8289AEB0);
    __imp__sub_8289AEB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AF18);
PPC_FUNC(sub_8289AF18)
{
    T535Nat(ctx, 0x8289AF18);
    __imp__sub_8289AF18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289AFC0);
PPC_FUNC(sub_8289AFC0)
{
    T535Nat(ctx, 0x8289AFC0);
    __imp__sub_8289AFC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289B060);
PPC_FUNC(sub_8289B060)
{
    T535Nat(ctx, 0x8289B060);
    __imp__sub_8289B060(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289B670);
PPC_FUNC(sub_8289B670)
{
    T535Nat(ctx, 0x8289B670);
    __imp__sub_8289B670(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289B6D0);
PPC_FUNC(sub_8289B6D0)
{
    T535Nat(ctx, 0x8289B6D0);
    __imp__sub_8289B6D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289B730);
PPC_FUNC(sub_8289B730)
{
    T535Nat(ctx, 0x8289B730);
    __imp__sub_8289B730(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289BBB8);
PPC_FUNC(sub_8289BBB8)
{
    T535Nat(ctx, 0x8289BBB8);
    __imp__sub_8289BBB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289BC18);
PPC_FUNC(sub_8289BC18)
{
    T535Nat(ctx, 0x8289BC18);
    __imp__sub_8289BC18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289BC58);
PPC_FUNC(sub_8289BC58)
{
    T535Nat(ctx, 0x8289BC58);
    __imp__sub_8289BC58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289BE68);
PPC_FUNC(sub_8289BE68)
{
    T535Nat(ctx, 0x8289BE68);
    __imp__sub_8289BE68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289BEC8);
PPC_FUNC(sub_8289BEC8)
{
    T535Nat(ctx, 0x8289BEC8);
    __imp__sub_8289BEC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289C920);
PPC_FUNC(sub_8289C920)
{
    T535Nat(ctx, 0x8289C920);
    __imp__sub_8289C920(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289C988);
PPC_FUNC(sub_8289C988)
{
    T535Nat(ctx, 0x8289C988);
    __imp__sub_8289C988(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289C9F8);
PPC_FUNC(sub_8289C9F8)
{
    T535Nat(ctx, 0x8289C9F8);
    __imp__sub_8289C9F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CAA0);
PPC_FUNC(sub_8289CAA0)
{
    T535Nat(ctx, 0x8289CAA0);
    __imp__sub_8289CAA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CB48);
PPC_FUNC(sub_8289CB48)
{
    T535Nat(ctx, 0x8289CB48);
    __imp__sub_8289CB48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CBE8);
PPC_FUNC(sub_8289CBE8)
{
    T535Nat(ctx, 0x8289CBE8);
    __imp__sub_8289CBE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CC70);
PPC_FUNC(sub_8289CC70)
{
    T535Nat(ctx, 0x8289CC70);
    __imp__sub_8289CC70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CD10);
PPC_FUNC(sub_8289CD10)
{
    T535Nat(ctx, 0x8289CD10);
    __imp__sub_8289CD10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CD98);
PPC_FUNC(sub_8289CD98)
{
    T535Nat(ctx, 0x8289CD98);
    __imp__sub_8289CD98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CE38);
PPC_FUNC(sub_8289CE38)
{
    T535Nat(ctx, 0x8289CE38);
    __imp__sub_8289CE38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CEC0);
PPC_FUNC(sub_8289CEC0)
{
    T535Nat(ctx, 0x8289CEC0);
    __imp__sub_8289CEC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CF60);
PPC_FUNC(sub_8289CF60)
{
    T535Nat(ctx, 0x8289CF60);
    __imp__sub_8289CF60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289CFE8);
PPC_FUNC(sub_8289CFE8)
{
    T535Nat(ctx, 0x8289CFE8);
    __imp__sub_8289CFE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D088);
PPC_FUNC(sub_8289D088)
{
    T535Nat(ctx, 0x8289D088);
    __imp__sub_8289D088(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D110);
PPC_FUNC(sub_8289D110)
{
    T535Nat(ctx, 0x8289D110);
    __imp__sub_8289D110(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D1B0);
PPC_FUNC(sub_8289D1B0)
{
    T535Nat(ctx, 0x8289D1B0);
    __imp__sub_8289D1B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D238);
PPC_FUNC(sub_8289D238)
{
    T535Nat(ctx, 0x8289D238);
    __imp__sub_8289D238(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D2D8);
PPC_FUNC(sub_8289D2D8)
{
    T535Nat(ctx, 0x8289D2D8);
    __imp__sub_8289D2D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D360);
PPC_FUNC(sub_8289D360)
{
    T535Nat(ctx, 0x8289D360);
    __imp__sub_8289D360(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D408);
PPC_FUNC(sub_8289D408)
{
    T535Nat(ctx, 0x8289D408);
    __imp__sub_8289D408(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D4A8);
PPC_FUNC(sub_8289D4A8)
{
    T535Nat(ctx, 0x8289D4A8);
    __imp__sub_8289D4A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D508);
PPC_FUNC(sub_8289D508)
{
    T535Nat(ctx, 0x8289D508);
    __imp__sub_8289D508(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D550);
PPC_FUNC(sub_8289D550)
{
    T535Nat(ctx, 0x8289D550);
    __imp__sub_8289D550(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D5F0);
PPC_FUNC(sub_8289D5F0)
{
    T535Nat(ctx, 0x8289D5F0);
    __imp__sub_8289D5F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D658);
PPC_FUNC(sub_8289D658)
{
    T535Nat(ctx, 0x8289D658);
    __imp__sub_8289D658(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D6C0);
PPC_FUNC(sub_8289D6C0)
{
    T535Nat(ctx, 0x8289D6C0);
    __imp__sub_8289D6C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289D790);
PPC_FUNC(sub_8289D790)
{
    T535Nat(ctx, 0x8289D790);
    __imp__sub_8289D790(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289DDA8);
PPC_FUNC(sub_8289DDA8)
{
    T535Nat(ctx, 0x8289DDA8);
    __imp__sub_8289DDA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289DF28);
PPC_FUNC(sub_8289DF28)
{
    T535Nat(ctx, 0x8289DF28);
    __imp__sub_8289DF28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8289E5B0);
PPC_FUNC(sub_8289E5B0)
{
    T535Nat(ctx, 0x8289E5B0);
    __imp__sub_8289E5B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A2DA8);
PPC_FUNC(sub_828A2DA8)
{
    T535Nat(ctx, 0x828A2DA8);
    __imp__sub_828A2DA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A2F28);
PPC_FUNC(sub_828A2F28)
{
    T535Nat(ctx, 0x828A2F28);
    __imp__sub_828A2F28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A30A8);
PPC_FUNC(sub_828A30A8)
{
    T535Nat(ctx, 0x828A30A8);
    __imp__sub_828A30A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A3230);
PPC_FUNC(sub_828A3230)
{
    T535Nat(ctx, 0x828A3230);
    __imp__sub_828A3230(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A3290);
PPC_FUNC(sub_828A3290)
{
    T535Nat(ctx, 0x828A3290);
    __imp__sub_828A3290(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A3368);
PPC_FUNC(sub_828A3368)
{
    T535Nat(ctx, 0x828A3368);
    __imp__sub_828A3368(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A7110);
PPC_FUNC(sub_828A7110)
{
    T535Nat(ctx, 0x828A7110);
    __imp__sub_828A7110(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A8828);
PPC_FUNC(sub_828A8828)
{
    T535Nat(ctx, 0x828A8828);
    __imp__sub_828A8828(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828A89A8);
PPC_FUNC(sub_828A89A8)
{
    T535Nat(ctx, 0x828A89A8);
    __imp__sub_828A89A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AD7D0);
PPC_FUNC(sub_828AD7D0)
{
    T535Nat(ctx, 0x828AD7D0);
    __imp__sub_828AD7D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AD868);
PPC_FUNC(sub_828AD868)
{
    T535Nat(ctx, 0x828AD868);
    __imp__sub_828AD868(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828ADA40);
PPC_FUNC(sub_828ADA40)
{
    T535Nat(ctx, 0x828ADA40);
    __imp__sub_828ADA40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828ADF50);
PPC_FUNC(sub_828ADF50)
{
    T535Nat(ctx, 0x828ADF50);
    __imp__sub_828ADF50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828ADFD0);
PPC_FUNC(sub_828ADFD0)
{
    T535Nat(ctx, 0x828ADFD0);
    __imp__sub_828ADFD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AE0A0);
PPC_FUNC(sub_828AE0A0)
{
    T535Nat(ctx, 0x828AE0A0);
    __imp__sub_828AE0A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AE1B8);
PPC_FUNC(sub_828AE1B8)
{
    T535Nat(ctx, 0x828AE1B8);
    __imp__sub_828AE1B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AE310);
PPC_FUNC(sub_828AE310)
{
    T535Nat(ctx, 0x828AE310);
    __imp__sub_828AE310(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AE350);
PPC_FUNC(sub_828AE350)
{
    T535Nat(ctx, 0x828AE350);
    __imp__sub_828AE350(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AE3B0);
PPC_FUNC(sub_828AE3B0)
{
    T535Nat(ctx, 0x828AE3B0);
    __imp__sub_828AE3B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AE410);
PPC_FUNC(sub_828AE410)
{
    T535Nat(ctx, 0x828AE410);
    __imp__sub_828AE410(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEA48);
PPC_FUNC(sub_828AEA48)
{
    T535Nat(ctx, 0x828AEA48);
    __imp__sub_828AEA48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEAA0);
PPC_FUNC(sub_828AEAA0)
{
    T535Nat(ctx, 0x828AEAA0);
    __imp__sub_828AEAA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEB20);
PPC_FUNC(sub_828AEB20)
{
    T535Nat(ctx, 0x828AEB20);
    __imp__sub_828AEB20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEB60);
PPC_FUNC(sub_828AEB60)
{
    T535Nat(ctx, 0x828AEB60);
    __imp__sub_828AEB60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEBC0);
PPC_FUNC(sub_828AEBC0)
{
    T535Nat(ctx, 0x828AEBC0);
    __imp__sub_828AEBC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEC20);
PPC_FUNC(sub_828AEC20)
{
    T535Nat(ctx, 0x828AEC20);
    __imp__sub_828AEC20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEC58);
PPC_FUNC(sub_828AEC58)
{
    T535Nat(ctx, 0x828AEC58);
    __imp__sub_828AEC58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AECD8);
PPC_FUNC(sub_828AECD8)
{
    T535Nat(ctx, 0x828AECD8);
    __imp__sub_828AECD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AED78);
PPC_FUNC(sub_828AED78)
{
    T535Nat(ctx, 0x828AED78);
    __imp__sub_828AED78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEDD8);
PPC_FUNC(sub_828AEDD8)
{
    T535Nat(ctx, 0x828AEDD8);
    __imp__sub_828AEDD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEF80);
PPC_FUNC(sub_828AEF80)
{
    T535Nat(ctx, 0x828AEF80);
    __imp__sub_828AEF80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AEFE8);
PPC_FUNC(sub_828AEFE8)
{
    T535Nat(ctx, 0x828AEFE8);
    __imp__sub_828AEFE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AF550);
PPC_FUNC(sub_828AF550)
{
    T535Nat(ctx, 0x828AF550);
    __imp__sub_828AF550(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AFD30);
PPC_FUNC(sub_828AFD30)
{
    T535Nat(ctx, 0x828AFD30);
    __imp__sub_828AFD30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AFDD0);
PPC_FUNC(sub_828AFDD0)
{
    T535Nat(ctx, 0x828AFDD0);
    __imp__sub_828AFDD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828AFE70);
PPC_FUNC(sub_828AFE70)
{
    T535Nat(ctx, 0x828AFE70);
    __imp__sub_828AFE70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B0A08);
PPC_FUNC(sub_828B0A08)
{
    T535Nat(ctx, 0x828B0A08);
    __imp__sub_828B0A08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B0B88);
PPC_FUNC(sub_828B0B88)
{
    T535Nat(ctx, 0x828B0B88);
    __imp__sub_828B0B88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B7CC0);
PPC_FUNC(sub_828B7CC0)
{
    T535Nat(ctx, 0x828B7CC0);
    __imp__sub_828B7CC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B7D28);
PPC_FUNC(sub_828B7D28)
{
    T535Nat(ctx, 0x828B7D28);
    __imp__sub_828B7D28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B7D98);
PPC_FUNC(sub_828B7D98)
{
    T535Nat(ctx, 0x828B7D98);
    __imp__sub_828B7D98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B7E40);
PPC_FUNC(sub_828B7E40)
{
    T535Nat(ctx, 0x828B7E40);
    __imp__sub_828B7E40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B7EE0);
PPC_FUNC(sub_828B7EE0)
{
    T535Nat(ctx, 0x828B7EE0);
    __imp__sub_828B7EE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B8008);
PPC_FUNC(sub_828B8008)
{
    T535Nat(ctx, 0x828B8008);
    __imp__sub_828B8008(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B80A8);
PPC_FUNC(sub_828B80A8)
{
    T535Nat(ctx, 0x828B80A8);
    __imp__sub_828B80A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B82F8);
PPC_FUNC(sub_828B82F8)
{
    T535Nat(ctx, 0x828B82F8);
    __imp__sub_828B82F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B8330);
PPC_FUNC(sub_828B8330)
{
    T535Nat(ctx, 0x828B8330);
    __imp__sub_828B8330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B8368);
PPC_FUNC(sub_828B8368)
{
    T535Nat(ctx, 0x828B8368);
    __imp__sub_828B8368(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828B9590);
PPC_FUNC(sub_828B9590)
{
    T535Nat(ctx, 0x828B9590);
    __imp__sub_828B9590(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BF540);
PPC_FUNC(sub_828BF540)
{
    T535Nat(ctx, 0x828BF540);
    __imp__sub_828BF540(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BF5E8);
PPC_FUNC(sub_828BF5E8)
{
    T535Nat(ctx, 0x828BF5E8);
    __imp__sub_828BF5E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BF808);
PPC_FUNC(sub_828BF808)
{
    T535Nat(ctx, 0x828BF808);
    __imp__sub_828BF808(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BF870);
PPC_FUNC(sub_828BF870)
{
    T535Nat(ctx, 0x828BF870);
    __imp__sub_828BF870(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BF910);
PPC_FUNC(sub_828BF910)
{
    T535Nat(ctx, 0x828BF910);
    __imp__sub_828BF910(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BF988);
PPC_FUNC(sub_828BF988)
{
    T535Nat(ctx, 0x828BF988);
    __imp__sub_828BF988(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFA48);
PPC_FUNC(sub_828BFA48)
{
    T535Nat(ctx, 0x828BFA48);
    __imp__sub_828BFA48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFA80);
PPC_FUNC(sub_828BFA80)
{
    T535Nat(ctx, 0x828BFA80);
    __imp__sub_828BFA80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFAB8);
PPC_FUNC(sub_828BFAB8)
{
    T535Nat(ctx, 0x828BFAB8);
    __imp__sub_828BFAB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFAF0);
PPC_FUNC(sub_828BFAF0)
{
    T535Nat(ctx, 0x828BFAF0);
    __imp__sub_828BFAF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFB28);
PPC_FUNC(sub_828BFB28)
{
    T535Nat(ctx, 0x828BFB28);
    __imp__sub_828BFB28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFB60);
PPC_FUNC(sub_828BFB60)
{
    T535Nat(ctx, 0x828BFB60);
    __imp__sub_828BFB60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFB98);
PPC_FUNC(sub_828BFB98)
{
    T535Nat(ctx, 0x828BFB98);
    __imp__sub_828BFB98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFBD0);
PPC_FUNC(sub_828BFBD0)
{
    T535Nat(ctx, 0x828BFBD0);
    __imp__sub_828BFBD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFC08);
PPC_FUNC(sub_828BFC08)
{
    T535Nat(ctx, 0x828BFC08);
    __imp__sub_828BFC08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFDF0);
PPC_FUNC(sub_828BFDF0)
{
    T535Nat(ctx, 0x828BFDF0);
    __imp__sub_828BFDF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFE98);
PPC_FUNC(sub_828BFE98)
{
    T535Nat(ctx, 0x828BFE98);
    __imp__sub_828BFE98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFF40);
PPC_FUNC(sub_828BFF40)
{
    T535Nat(ctx, 0x828BFF40);
    __imp__sub_828BFF40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828BFFE8);
PPC_FUNC(sub_828BFFE8)
{
    T535Nat(ctx, 0x828BFFE8);
    __imp__sub_828BFFE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0090);
PPC_FUNC(sub_828C0090)
{
    T535Nat(ctx, 0x828C0090);
    __imp__sub_828C0090(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0138);
PPC_FUNC(sub_828C0138)
{
    T535Nat(ctx, 0x828C0138);
    __imp__sub_828C0138(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C01E0);
PPC_FUNC(sub_828C01E0)
{
    T535Nat(ctx, 0x828C01E0);
    __imp__sub_828C01E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0288);
PPC_FUNC(sub_828C0288)
{
    T535Nat(ctx, 0x828C0288);
    __imp__sub_828C0288(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0330);
PPC_FUNC(sub_828C0330)
{
    T535Nat(ctx, 0x828C0330);
    __imp__sub_828C0330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C03E8);
PPC_FUNC(sub_828C03E8)
{
    T535Nat(ctx, 0x828C03E8);
    __imp__sub_828C03E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0450);
PPC_FUNC(sub_828C0450)
{
    T535Nat(ctx, 0x828C0450);
    __imp__sub_828C0450(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C04F8);
PPC_FUNC(sub_828C04F8)
{
    T535Nat(ctx, 0x828C04F8);
    __imp__sub_828C04F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C05A0);
PPC_FUNC(sub_828C05A0)
{
    T535Nat(ctx, 0x828C05A0);
    __imp__sub_828C05A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0648);
PPC_FUNC(sub_828C0648)
{
    T535Nat(ctx, 0x828C0648);
    __imp__sub_828C0648(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C06F8);
PPC_FUNC(sub_828C06F8)
{
    T535Nat(ctx, 0x828C06F8);
    __imp__sub_828C06F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0970);
PPC_FUNC(sub_828C0970)
{
    T535Nat(ctx, 0x828C0970);
    __imp__sub_828C0970(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0A18);
PPC_FUNC(sub_828C0A18)
{
    T535Nat(ctx, 0x828C0A18);
    __imp__sub_828C0A18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0AD0);
PPC_FUNC(sub_828C0AD0)
{
    T535Nat(ctx, 0x828C0AD0);
    __imp__sub_828C0AD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0F38);
PPC_FUNC(sub_828C0F38)
{
    T535Nat(ctx, 0x828C0F38);
    __imp__sub_828C0F38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0F90);
PPC_FUNC(sub_828C0F90)
{
    T535Nat(ctx, 0x828C0F90);
    __imp__sub_828C0F90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C0FE8);
PPC_FUNC(sub_828C0FE8)
{
    T535Nat(ctx, 0x828C0FE8);
    __imp__sub_828C0FE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1040);
PPC_FUNC(sub_828C1040)
{
    T535Nat(ctx, 0x828C1040);
    __imp__sub_828C1040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1098);
PPC_FUNC(sub_828C1098)
{
    T535Nat(ctx, 0x828C1098);
    __imp__sub_828C1098(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C10F0);
PPC_FUNC(sub_828C10F0)
{
    T535Nat(ctx, 0x828C10F0);
    __imp__sub_828C10F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1150);
PPC_FUNC(sub_828C1150)
{
    T535Nat(ctx, 0x828C1150);
    __imp__sub_828C1150(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1208);
PPC_FUNC(sub_828C1208)
{
    T535Nat(ctx, 0x828C1208);
    __imp__sub_828C1208(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C12A8);
PPC_FUNC(sub_828C12A8)
{
    T535Nat(ctx, 0x828C12A8);
    __imp__sub_828C12A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1338);
PPC_FUNC(sub_828C1338)
{
    T535Nat(ctx, 0x828C1338);
    __imp__sub_828C1338(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C13B0);
PPC_FUNC(sub_828C13B0)
{
    T535Nat(ctx, 0x828C13B0);
    __imp__sub_828C13B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C13E8);
PPC_FUNC(sub_828C13E8)
{
    T535Nat(ctx, 0x828C13E8);
    __imp__sub_828C13E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1420);
PPC_FUNC(sub_828C1420)
{
    T535Nat(ctx, 0x828C1420);
    __imp__sub_828C1420(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1458);
PPC_FUNC(sub_828C1458)
{
    T535Nat(ctx, 0x828C1458);
    __imp__sub_828C1458(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1498);
PPC_FUNC(sub_828C1498)
{
    T535Nat(ctx, 0x828C1498);
    __imp__sub_828C1498(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1540);
PPC_FUNC(sub_828C1540)
{
    T535Nat(ctx, 0x828C1540);
    __imp__sub_828C1540(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C15E8);
PPC_FUNC(sub_828C15E8)
{
    T535Nat(ctx, 0x828C15E8);
    __imp__sub_828C15E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1688);
PPC_FUNC(sub_828C1688)
{
    T535Nat(ctx, 0x828C1688);
    __imp__sub_828C1688(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C16E8);
PPC_FUNC(sub_828C16E8)
{
    T535Nat(ctx, 0x828C16E8);
    __imp__sub_828C16E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1720);
PPC_FUNC(sub_828C1720)
{
    T535Nat(ctx, 0x828C1720);
    __imp__sub_828C1720(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1758);
PPC_FUNC(sub_828C1758)
{
    T535Nat(ctx, 0x828C1758);
    __imp__sub_828C1758(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C17C8);
PPC_FUNC(sub_828C17C8)
{
    T535Nat(ctx, 0x828C17C8);
    __imp__sub_828C17C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1828);
PPC_FUNC(sub_828C1828)
{
    T535Nat(ctx, 0x828C1828);
    __imp__sub_828C1828(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1898);
PPC_FUNC(sub_828C1898)
{
    T535Nat(ctx, 0x828C1898);
    __imp__sub_828C1898(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C18F8);
PPC_FUNC(sub_828C18F8)
{
    T535Nat(ctx, 0x828C18F8);
    __imp__sub_828C18F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1970);
PPC_FUNC(sub_828C1970)
{
    T535Nat(ctx, 0x828C1970);
    __imp__sub_828C1970(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C19D0);
PPC_FUNC(sub_828C19D0)
{
    T535Nat(ctx, 0x828C19D0);
    __imp__sub_828C19D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1CA0);
PPC_FUNC(sub_828C1CA0)
{
    T535Nat(ctx, 0x828C1CA0);
    __imp__sub_828C1CA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C1D20);
PPC_FUNC(sub_828C1D20)
{
    T535Nat(ctx, 0x828C1D20);
    __imp__sub_828C1D20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2110);
PPC_FUNC(sub_828C2110)
{
    T535Nat(ctx, 0x828C2110);
    __imp__sub_828C2110(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2A40);
PPC_FUNC(sub_828C2A40)
{
    T535Nat(ctx, 0x828C2A40);
    __imp__sub_828C2A40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2A78);
PPC_FUNC(sub_828C2A78)
{
    T535Nat(ctx, 0x828C2A78);
    __imp__sub_828C2A78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2AB8);
PPC_FUNC(sub_828C2AB8)
{
    T535Nat(ctx, 0x828C2AB8);
    __imp__sub_828C2AB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2B60);
PPC_FUNC(sub_828C2B60)
{
    T535Nat(ctx, 0x828C2B60);
    __imp__sub_828C2B60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2C08);
PPC_FUNC(sub_828C2C08)
{
    T535Nat(ctx, 0x828C2C08);
    __imp__sub_828C2C08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2CB0);
PPC_FUNC(sub_828C2CB0)
{
    T535Nat(ctx, 0x828C2CB0);
    __imp__sub_828C2CB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2D58);
PPC_FUNC(sub_828C2D58)
{
    T535Nat(ctx, 0x828C2D58);
    __imp__sub_828C2D58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2E00);
PPC_FUNC(sub_828C2E00)
{
    T535Nat(ctx, 0x828C2E00);
    __imp__sub_828C2E00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2EA0);
PPC_FUNC(sub_828C2EA0)
{
    T535Nat(ctx, 0x828C2EA0);
    __imp__sub_828C2EA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2ED8);
PPC_FUNC(sub_828C2ED8)
{
    T535Nat(ctx, 0x828C2ED8);
    __imp__sub_828C2ED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2F10);
PPC_FUNC(sub_828C2F10)
{
    T535Nat(ctx, 0x828C2F10);
    __imp__sub_828C2F10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2F50);
PPC_FUNC(sub_828C2F50)
{
    T535Nat(ctx, 0x828C2F50);
    __imp__sub_828C2F50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828C2FE8);
PPC_FUNC(sub_828C2FE8)
{
    T535Nat(ctx, 0x828C2FE8);
    __imp__sub_828C2FE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D01E0);
PPC_FUNC(sub_828D01E0)
{
    T535Nat(ctx, 0x828D01E0);
    __imp__sub_828D01E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0268);
PPC_FUNC(sub_828D0268)
{
    T535Nat(ctx, 0x828D0268);
    __imp__sub_828D0268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D02D8);
PPC_FUNC(sub_828D02D8)
{
    T535Nat(ctx, 0x828D02D8);
    __imp__sub_828D02D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0310);
PPC_FUNC(sub_828D0310)
{
    T535Nat(ctx, 0x828D0310);
    __imp__sub_828D0310(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0348);
PPC_FUNC(sub_828D0348)
{
    T535Nat(ctx, 0x828D0348);
    __imp__sub_828D0348(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0388);
PPC_FUNC(sub_828D0388)
{
    T535Nat(ctx, 0x828D0388);
    __imp__sub_828D0388(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0428);
PPC_FUNC(sub_828D0428)
{
    T535Nat(ctx, 0x828D0428);
    __imp__sub_828D0428(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0490);
PPC_FUNC(sub_828D0490)
{
    T535Nat(ctx, 0x828D0490);
    __imp__sub_828D0490(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0530);
PPC_FUNC(sub_828D0530)
{
    T535Nat(ctx, 0x828D0530);
    __imp__sub_828D0530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0590);
PPC_FUNC(sub_828D0590)
{
    T535Nat(ctx, 0x828D0590);
    __imp__sub_828D0590(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D05F0);
PPC_FUNC(sub_828D05F0)
{
    T535Nat(ctx, 0x828D05F0);
    __imp__sub_828D05F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0650);
PPC_FUNC(sub_828D0650)
{
    T535Nat(ctx, 0x828D0650);
    __imp__sub_828D0650(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D06B0);
PPC_FUNC(sub_828D06B0)
{
    T535Nat(ctx, 0x828D06B0);
    __imp__sub_828D06B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D06E8);
PPC_FUNC(sub_828D06E8)
{
    T535Nat(ctx, 0x828D06E8);
    __imp__sub_828D06E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0748);
PPC_FUNC(sub_828D0748)
{
    T535Nat(ctx, 0x828D0748);
    __imp__sub_828D0748(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D07A8);
PPC_FUNC(sub_828D07A8)
{
    T535Nat(ctx, 0x828D07A8);
    __imp__sub_828D07A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0810);
PPC_FUNC(sub_828D0810)
{
    T535Nat(ctx, 0x828D0810);
    __imp__sub_828D0810(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D08B0);
PPC_FUNC(sub_828D08B0)
{
    T535Nat(ctx, 0x828D08B0);
    __imp__sub_828D08B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0918);
PPC_FUNC(sub_828D0918)
{
    T535Nat(ctx, 0x828D0918);
    __imp__sub_828D0918(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D09B8);
PPC_FUNC(sub_828D09B8)
{
    T535Nat(ctx, 0x828D09B8);
    __imp__sub_828D09B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0A20);
PPC_FUNC(sub_828D0A20)
{
    T535Nat(ctx, 0x828D0A20);
    __imp__sub_828D0A20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0AE0);
PPC_FUNC(sub_828D0AE0)
{
    T535Nat(ctx, 0x828D0AE0);
    __imp__sub_828D0AE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0B40);
PPC_FUNC(sub_828D0B40)
{
    T535Nat(ctx, 0x828D0B40);
    __imp__sub_828D0B40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0BA0);
PPC_FUNC(sub_828D0BA0)
{
    T535Nat(ctx, 0x828D0BA0);
    __imp__sub_828D0BA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0BD8);
PPC_FUNC(sub_828D0BD8)
{
    T535Nat(ctx, 0x828D0BD8);
    __imp__sub_828D0BD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0C38);
PPC_FUNC(sub_828D0C38)
{
    T535Nat(ctx, 0x828D0C38);
    __imp__sub_828D0C38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0CA0);
PPC_FUNC(sub_828D0CA0)
{
    T535Nat(ctx, 0x828D0CA0);
    __imp__sub_828D0CA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0D70);
PPC_FUNC(sub_828D0D70)
{
    T535Nat(ctx, 0x828D0D70);
    __imp__sub_828D0D70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0E18);
PPC_FUNC(sub_828D0E18)
{
    T535Nat(ctx, 0x828D0E18);
    __imp__sub_828D0E18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0EC0);
PPC_FUNC(sub_828D0EC0)
{
    T535Nat(ctx, 0x828D0EC0);
    __imp__sub_828D0EC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D0F68);
PPC_FUNC(sub_828D0F68)
{
    T535Nat(ctx, 0x828D0F68);
    __imp__sub_828D0F68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1010);
PPC_FUNC(sub_828D1010)
{
    T535Nat(ctx, 0x828D1010);
    __imp__sub_828D1010(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D10B8);
PPC_FUNC(sub_828D10B8)
{
    T535Nat(ctx, 0x828D10B8);
    __imp__sub_828D10B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1158);
PPC_FUNC(sub_828D1158)
{
    T535Nat(ctx, 0x828D1158);
    __imp__sub_828D1158(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D11C0);
PPC_FUNC(sub_828D11C0)
{
    T535Nat(ctx, 0x828D11C0);
    __imp__sub_828D11C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1260);
PPC_FUNC(sub_828D1260)
{
    T535Nat(ctx, 0x828D1260);
    __imp__sub_828D1260(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1298);
PPC_FUNC(sub_828D1298)
{
    T535Nat(ctx, 0x828D1298);
    __imp__sub_828D1298(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D12F8);
PPC_FUNC(sub_828D12F8)
{
    T535Nat(ctx, 0x828D12F8);
    __imp__sub_828D12F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1360);
PPC_FUNC(sub_828D1360)
{
    T535Nat(ctx, 0x828D1360);
    __imp__sub_828D1360(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1400);
PPC_FUNC(sub_828D1400)
{
    T535Nat(ctx, 0x828D1400);
    __imp__sub_828D1400(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1438);
PPC_FUNC(sub_828D1438)
{
    T535Nat(ctx, 0x828D1438);
    __imp__sub_828D1438(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D14A8);
PPC_FUNC(sub_828D14A8)
{
    T535Nat(ctx, 0x828D14A8);
    __imp__sub_828D14A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1520);
PPC_FUNC(sub_828D1520)
{
    T535Nat(ctx, 0x828D1520);
    __imp__sub_828D1520(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D15B8);
PPC_FUNC(sub_828D15B8)
{
    T535Nat(ctx, 0x828D15B8);
    __imp__sub_828D15B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1618);
PPC_FUNC(sub_828D1618)
{
    T535Nat(ctx, 0x828D1618);
    __imp__sub_828D1618(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D16B0);
PPC_FUNC(sub_828D16B0)
{
    T535Nat(ctx, 0x828D16B0);
    __imp__sub_828D16B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1710);
PPC_FUNC(sub_828D1710)
{
    T535Nat(ctx, 0x828D1710);
    __imp__sub_828D1710(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D17A8);
PPC_FUNC(sub_828D17A8)
{
    T535Nat(ctx, 0x828D17A8);
    __imp__sub_828D17A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1808);
PPC_FUNC(sub_828D1808)
{
    T535Nat(ctx, 0x828D1808);
    __imp__sub_828D1808(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D18A0);
PPC_FUNC(sub_828D18A0)
{
    T535Nat(ctx, 0x828D18A0);
    __imp__sub_828D18A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1900);
PPC_FUNC(sub_828D1900)
{
    T535Nat(ctx, 0x828D1900);
    __imp__sub_828D1900(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1998);
PPC_FUNC(sub_828D1998)
{
    T535Nat(ctx, 0x828D1998);
    __imp__sub_828D1998(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1A08);
PPC_FUNC(sub_828D1A08)
{
    T535Nat(ctx, 0x828D1A08);
    __imp__sub_828D1A08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1AA8);
PPC_FUNC(sub_828D1AA8)
{
    T535Nat(ctx, 0x828D1AA8);
    __imp__sub_828D1AA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1B08);
PPC_FUNC(sub_828D1B08)
{
    T535Nat(ctx, 0x828D1B08);
    __imp__sub_828D1B08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1BA0);
PPC_FUNC(sub_828D1BA0)
{
    T535Nat(ctx, 0x828D1BA0);
    __imp__sub_828D1BA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1C00);
PPC_FUNC(sub_828D1C00)
{
    T535Nat(ctx, 0x828D1C00);
    __imp__sub_828D1C00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1C98);
PPC_FUNC(sub_828D1C98)
{
    T535Nat(ctx, 0x828D1C98);
    __imp__sub_828D1C98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1CF0);
PPC_FUNC(sub_828D1CF0)
{
    T535Nat(ctx, 0x828D1CF0);
    __imp__sub_828D1CF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1D48);
PPC_FUNC(sub_828D1D48)
{
    T535Nat(ctx, 0x828D1D48);
    __imp__sub_828D1D48(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1DA8);
PPC_FUNC(sub_828D1DA8)
{
    T535Nat(ctx, 0x828D1DA8);
    __imp__sub_828D1DA8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1F80);
PPC_FUNC(sub_828D1F80)
{
    T535Nat(ctx, 0x828D1F80);
    __imp__sub_828D1F80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D1FD8);
PPC_FUNC(sub_828D1FD8)
{
    T535Nat(ctx, 0x828D1FD8);
    __imp__sub_828D1FD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2040);
PPC_FUNC(sub_828D2040)
{
    T535Nat(ctx, 0x828D2040);
    __imp__sub_828D2040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D20A8);
PPC_FUNC(sub_828D20A8)
{
    T535Nat(ctx, 0x828D20A8);
    __imp__sub_828D20A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2130);
PPC_FUNC(sub_828D2130)
{
    T535Nat(ctx, 0x828D2130);
    __imp__sub_828D2130(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2198);
PPC_FUNC(sub_828D2198)
{
    T535Nat(ctx, 0x828D2198);
    __imp__sub_828D2198(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2200);
PPC_FUNC(sub_828D2200)
{
    T535Nat(ctx, 0x828D2200);
    __imp__sub_828D2200(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2268);
PPC_FUNC(sub_828D2268)
{
    T535Nat(ctx, 0x828D2268);
    __imp__sub_828D2268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D22F8);
PPC_FUNC(sub_828D22F8)
{
    T535Nat(ctx, 0x828D22F8);
    __imp__sub_828D22F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2330);
PPC_FUNC(sub_828D2330)
{
    T535Nat(ctx, 0x828D2330);
    __imp__sub_828D2330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2368);
PPC_FUNC(sub_828D2368)
{
    T535Nat(ctx, 0x828D2368);
    __imp__sub_828D2368(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D23A0);
PPC_FUNC(sub_828D23A0)
{
    T535Nat(ctx, 0x828D23A0);
    __imp__sub_828D23A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D23D8);
PPC_FUNC(sub_828D23D8)
{
    T535Nat(ctx, 0x828D23D8);
    __imp__sub_828D23D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2438);
PPC_FUNC(sub_828D2438)
{
    T535Nat(ctx, 0x828D2438);
    __imp__sub_828D2438(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2470);
PPC_FUNC(sub_828D2470)
{
    T535Nat(ctx, 0x828D2470);
    __imp__sub_828D2470(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D24D0);
PPC_FUNC(sub_828D24D0)
{
    T535Nat(ctx, 0x828D24D0);
    __imp__sub_828D24D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2530);
PPC_FUNC(sub_828D2530)
{
    T535Nat(ctx, 0x828D2530);
    __imp__sub_828D2530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2568);
PPC_FUNC(sub_828D2568)
{
    T535Nat(ctx, 0x828D2568);
    __imp__sub_828D2568(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D25C8);
PPC_FUNC(sub_828D25C8)
{
    T535Nat(ctx, 0x828D25C8);
    __imp__sub_828D25C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2638);
PPC_FUNC(sub_828D2638)
{
    T535Nat(ctx, 0x828D2638);
    __imp__sub_828D2638(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D26A8);
PPC_FUNC(sub_828D26A8)
{
    T535Nat(ctx, 0x828D26A8);
    __imp__sub_828D26A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2708);
PPC_FUNC(sub_828D2708)
{
    T535Nat(ctx, 0x828D2708);
    __imp__sub_828D2708(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D27A0);
PPC_FUNC(sub_828D27A0)
{
    T535Nat(ctx, 0x828D27A0);
    __imp__sub_828D27A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D2800);
PPC_FUNC(sub_828D2800)
{
    T535Nat(ctx, 0x828D2800);
    __imp__sub_828D2800(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D3858);
PPC_FUNC(sub_828D3858)
{
    T535Nat(ctx, 0x828D3858);
    __imp__sub_828D3858(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D3C68);
PPC_FUNC(sub_828D3C68)
{
    T535Nat(ctx, 0x828D3C68);
    __imp__sub_828D3C68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D3CA0);
PPC_FUNC(sub_828D3CA0)
{
    T535Nat(ctx, 0x828D3CA0);
    __imp__sub_828D3CA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D3E70);
PPC_FUNC(sub_828D3E70)
{
    T535Nat(ctx, 0x828D3E70);
    __imp__sub_828D3E70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D3F20);
PPC_FUNC(sub_828D3F20)
{
    T535Nat(ctx, 0x828D3F20);
    __imp__sub_828D3F20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D3FE0);
PPC_FUNC(sub_828D3FE0)
{
    T535Nat(ctx, 0x828D3FE0);
    __imp__sub_828D3FE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4088);
PPC_FUNC(sub_828D4088)
{
    T535Nat(ctx, 0x828D4088);
    __imp__sub_828D4088(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4120);
PPC_FUNC(sub_828D4120)
{
    T535Nat(ctx, 0x828D4120);
    __imp__sub_828D4120(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4190);
PPC_FUNC(sub_828D4190)
{
    T535Nat(ctx, 0x828D4190);
    __imp__sub_828D4190(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4228);
PPC_FUNC(sub_828D4228)
{
    T535Nat(ctx, 0x828D4228);
    __imp__sub_828D4228(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4298);
PPC_FUNC(sub_828D4298)
{
    T535Nat(ctx, 0x828D4298);
    __imp__sub_828D4298(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4338);
PPC_FUNC(sub_828D4338)
{
    T535Nat(ctx, 0x828D4338);
    __imp__sub_828D4338(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D43D0);
PPC_FUNC(sub_828D43D0)
{
    T535Nat(ctx, 0x828D43D0);
    __imp__sub_828D43D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4440);
PPC_FUNC(sub_828D4440)
{
    T535Nat(ctx, 0x828D4440);
    __imp__sub_828D4440(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D44D8);
PPC_FUNC(sub_828D44D8)
{
    T535Nat(ctx, 0x828D44D8);
    __imp__sub_828D44D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4548);
PPC_FUNC(sub_828D4548)
{
    T535Nat(ctx, 0x828D4548);
    __imp__sub_828D4548(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D45E0);
PPC_FUNC(sub_828D45E0)
{
    T535Nat(ctx, 0x828D45E0);
    __imp__sub_828D45E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4648);
PPC_FUNC(sub_828D4648)
{
    T535Nat(ctx, 0x828D4648);
    __imp__sub_828D4648(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4688);
PPC_FUNC(sub_828D4688)
{
    T535Nat(ctx, 0x828D4688);
    __imp__sub_828D4688(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D46F0);
PPC_FUNC(sub_828D46F0)
{
    T535Nat(ctx, 0x828D46F0);
    __imp__sub_828D46F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4760);
PPC_FUNC(sub_828D4760)
{
    T535Nat(ctx, 0x828D4760);
    __imp__sub_828D4760(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D47F8);
PPC_FUNC(sub_828D47F8)
{
    T535Nat(ctx, 0x828D47F8);
    __imp__sub_828D47F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4860);
PPC_FUNC(sub_828D4860)
{
    T535Nat(ctx, 0x828D4860);
    __imp__sub_828D4860(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4980);
PPC_FUNC(sub_828D4980)
{
    T535Nat(ctx, 0x828D4980);
    __imp__sub_828D4980(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D49F0);
PPC_FUNC(sub_828D49F0)
{
    T535Nat(ctx, 0x828D49F0);
    __imp__sub_828D49F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4B50);
PPC_FUNC(sub_828D4B50)
{
    T535Nat(ctx, 0x828D4B50);
    __imp__sub_828D4B50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4D68);
PPC_FUNC(sub_828D4D68)
{
    T535Nat(ctx, 0x828D4D68);
    __imp__sub_828D4D68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D4DD0);
PPC_FUNC(sub_828D4DD0)
{
    T535Nat(ctx, 0x828D4DD0);
    __imp__sub_828D4DD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D5688);
PPC_FUNC(sub_828D5688)
{
    T535Nat(ctx, 0x828D5688);
    __imp__sub_828D5688(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D5728);
PPC_FUNC(sub_828D5728)
{
    T535Nat(ctx, 0x828D5728);
    __imp__sub_828D5728(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D5E18);
PPC_FUNC(sub_828D5E18)
{
    T535Nat(ctx, 0x828D5E18);
    __imp__sub_828D5E18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D5E78);
PPC_FUNC(sub_828D5E78)
{
    T535Nat(ctx, 0x828D5E78);
    __imp__sub_828D5E78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D5ED8);
PPC_FUNC(sub_828D5ED8)
{
    T535Nat(ctx, 0x828D5ED8);
    __imp__sub_828D5ED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D5F60);
PPC_FUNC(sub_828D5F60)
{
    T535Nat(ctx, 0x828D5F60);
    __imp__sub_828D5F60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D60E0);
PPC_FUNC(sub_828D60E0)
{
    T535Nat(ctx, 0x828D60E0);
    __imp__sub_828D60E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828D6260);
PPC_FUNC(sub_828D6260)
{
    T535Nat(ctx, 0x828D6260);
    __imp__sub_828D6260(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828DE7B8);
PPC_FUNC(sub_828DE7B8)
{
    T535Nat(ctx, 0x828DE7B8);
    __imp__sub_828DE7B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828DE938);
PPC_FUNC(sub_828DE938)
{
    T535Nat(ctx, 0x828DE938);
    __imp__sub_828DE938(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828DEAB8);
PPC_FUNC(sub_828DEAB8)
{
    T535Nat(ctx, 0x828DEAB8);
    __imp__sub_828DEAB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828DEB90);
PPC_FUNC(sub_828DEB90)
{
    T535Nat(ctx, 0x828DEB90);
    __imp__sub_828DEB90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828DED10);
PPC_FUNC(sub_828DED10)
{
    T535Nat(ctx, 0x828DED10);
    __imp__sub_828DED10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828DEDE8);
PPC_FUNC(sub_828DEDE8)
{
    T535Nat(ctx, 0x828DEDE8);
    __imp__sub_828DEDE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828DEF68);
PPC_FUNC(sub_828DEF68)
{
    T535Nat(ctx, 0x828DEF68);
    __imp__sub_828DEF68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8AB8);
PPC_FUNC(sub_828E8AB8)
{
    T535Nat(ctx, 0x828E8AB8);
    __imp__sub_828E8AB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8AF0);
PPC_FUNC(sub_828E8AF0)
{
    T535Nat(ctx, 0x828E8AF0);
    __imp__sub_828E8AF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8B28);
PPC_FUNC(sub_828E8B28)
{
    T535Nat(ctx, 0x828E8B28);
    __imp__sub_828E8B28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8B60);
PPC_FUNC(sub_828E8B60)
{
    T535Nat(ctx, 0x828E8B60);
    __imp__sub_828E8B60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8B98);
PPC_FUNC(sub_828E8B98)
{
    T535Nat(ctx, 0x828E8B98);
    __imp__sub_828E8B98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8BD8);
PPC_FUNC(sub_828E8BD8)
{
    T535Nat(ctx, 0x828E8BD8);
    __imp__sub_828E8BD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8C78);
PPC_FUNC(sub_828E8C78)
{
    T535Nat(ctx, 0x828E8C78);
    __imp__sub_828E8C78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E8D78);
PPC_FUNC(sub_828E8D78)
{
    T535Nat(ctx, 0x828E8D78);
    __imp__sub_828E8D78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9270);
PPC_FUNC(sub_828E9270)
{
    T535Nat(ctx, 0x828E9270);
    __imp__sub_828E9270(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E92D0);
PPC_FUNC(sub_828E92D0)
{
    T535Nat(ctx, 0x828E92D0);
    __imp__sub_828E92D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9330);
PPC_FUNC(sub_828E9330)
{
    T535Nat(ctx, 0x828E9330);
    __imp__sub_828E9330(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9390);
PPC_FUNC(sub_828E9390)
{
    T535Nat(ctx, 0x828E9390);
    __imp__sub_828E9390(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E93F8);
PPC_FUNC(sub_828E93F8)
{
    T535Nat(ctx, 0x828E93F8);
    __imp__sub_828E93F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9590);
PPC_FUNC(sub_828E9590)
{
    T535Nat(ctx, 0x828E9590);
    __imp__sub_828E9590(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9638);
PPC_FUNC(sub_828E9638)
{
    T535Nat(ctx, 0x828E9638);
    __imp__sub_828E9638(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E96D8);
PPC_FUNC(sub_828E96D8)
{
    T535Nat(ctx, 0x828E96D8);
    __imp__sub_828E96D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9738);
PPC_FUNC(sub_828E9738)
{
    T535Nat(ctx, 0x828E9738);
    __imp__sub_828E9738(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E97A0);
PPC_FUNC(sub_828E97A0)
{
    T535Nat(ctx, 0x828E97A0);
    __imp__sub_828E97A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9808);
PPC_FUNC(sub_828E9808)
{
    T535Nat(ctx, 0x828E9808);
    __imp__sub_828E9808(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9868);
PPC_FUNC(sub_828E9868)
{
    T535Nat(ctx, 0x828E9868);
    __imp__sub_828E9868(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E98D0);
PPC_FUNC(sub_828E98D0)
{
    T535Nat(ctx, 0x828E98D0);
    __imp__sub_828E98D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9C00);
PPC_FUNC(sub_828E9C00)
{
    T535Nat(ctx, 0x828E9C00);
    __imp__sub_828E9C00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9E10);
PPC_FUNC(sub_828E9E10)
{
    T535Nat(ctx, 0x828E9E10);
    __imp__sub_828E9E10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9EB0);
PPC_FUNC(sub_828E9EB0)
{
    T535Nat(ctx, 0x828E9EB0);
    __imp__sub_828E9EB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828E9F10);
PPC_FUNC(sub_828E9F10)
{
    T535Nat(ctx, 0x828E9F10);
    __imp__sub_828E9F10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EA1E8);
PPC_FUNC(sub_828EA1E8)
{
    T535Nat(ctx, 0x828EA1E8);
    __imp__sub_828EA1E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EA388);
PPC_FUNC(sub_828EA388)
{
    T535Nat(ctx, 0x828EA388);
    __imp__sub_828EA388(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EACF8);
PPC_FUNC(sub_828EACF8)
{
    T535Nat(ctx, 0x828EACF8);
    __imp__sub_828EACF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EAD60);
PPC_FUNC(sub_828EAD60)
{
    T535Nat(ctx, 0x828EAD60);
    __imp__sub_828EAD60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EADC8);
PPC_FUNC(sub_828EADC8)
{
    T535Nat(ctx, 0x828EADC8);
    __imp__sub_828EADC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EAE30);
PPC_FUNC(sub_828EAE30)
{
    T535Nat(ctx, 0x828EAE30);
    __imp__sub_828EAE30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EAE90);
PPC_FUNC(sub_828EAE90)
{
    T535Nat(ctx, 0x828EAE90);
    __imp__sub_828EAE90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EAEF8);
PPC_FUNC(sub_828EAEF8)
{
    T535Nat(ctx, 0x828EAEF8);
    __imp__sub_828EAEF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EAF60);
PPC_FUNC(sub_828EAF60)
{
    T535Nat(ctx, 0x828EAF60);
    __imp__sub_828EAF60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EAFC8);
PPC_FUNC(sub_828EAFC8)
{
    T535Nat(ctx, 0x828EAFC8);
    __imp__sub_828EAFC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EB3F0);
PPC_FUNC(sub_828EB3F0)
{
    T535Nat(ctx, 0x828EB3F0);
    __imp__sub_828EB3F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828EB570);
PPC_FUNC(sub_828EB570)
{
    T535Nat(ctx, 0x828EB570);
    __imp__sub_828EB570(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F14D0);
PPC_FUNC(sub_828F14D0)
{
    T535Nat(ctx, 0x828F14D0);
    __imp__sub_828F14D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F1650);
PPC_FUNC(sub_828F1650)
{
    T535Nat(ctx, 0x828F1650);
    __imp__sub_828F1650(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F50C0);
PPC_FUNC(sub_828F50C0)
{
    T535Nat(ctx, 0x828F50C0);
    __imp__sub_828F50C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F5120);
PPC_FUNC(sub_828F5120)
{
    T535Nat(ctx, 0x828F5120);
    __imp__sub_828F5120(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F5170);
PPC_FUNC(sub_828F5170)
{
    T535Nat(ctx, 0x828F5170);
    __imp__sub_828F5170(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F5240);
PPC_FUNC(sub_828F5240)
{
    T535Nat(ctx, 0x828F5240);
    __imp__sub_828F5240(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F52E8);
PPC_FUNC(sub_828F52E8)
{
    T535Nat(ctx, 0x828F52E8);
    __imp__sub_828F52E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_828F6000);
PPC_FUNC(sub_828F6000)
{
    T535Nat(ctx, 0x828F6000);
    __imp__sub_828F6000(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82902650);
PPC_FUNC(sub_82902650)
{
    T535Nat(ctx, 0x82902650);
    __imp__sub_82902650(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829026F8);
PPC_FUNC(sub_829026F8)
{
    T535Nat(ctx, 0x829026F8);
    __imp__sub_829026F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904CC0);
PPC_FUNC(sub_82904CC0)
{
    T535Nat(ctx, 0x82904CC0);
    __imp__sub_82904CC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904D00);
PPC_FUNC(sub_82904D00)
{
    T535Nat(ctx, 0x82904D00);
    __imp__sub_82904D00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904D60);
PPC_FUNC(sub_82904D60)
{
    T535Nat(ctx, 0x82904D60);
    __imp__sub_82904D60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904DC0);
PPC_FUNC(sub_82904DC0)
{
    T535Nat(ctx, 0x82904DC0);
    __imp__sub_82904DC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904E28);
PPC_FUNC(sub_82904E28)
{
    T535Nat(ctx, 0x82904E28);
    __imp__sub_82904E28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904EC0);
PPC_FUNC(sub_82904EC0)
{
    T535Nat(ctx, 0x82904EC0);
    __imp__sub_82904EC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904F20);
PPC_FUNC(sub_82904F20)
{
    T535Nat(ctx, 0x82904F20);
    __imp__sub_82904F20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82904FD8);
PPC_FUNC(sub_82904FD8)
{
    T535Nat(ctx, 0x82904FD8);
    __imp__sub_82904FD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905038);
PPC_FUNC(sub_82905038)
{
    T535Nat(ctx, 0x82905038);
    __imp__sub_82905038(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905098);
PPC_FUNC(sub_82905098)
{
    T535Nat(ctx, 0x82905098);
    __imp__sub_82905098(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905100);
PPC_FUNC(sub_82905100)
{
    T535Nat(ctx, 0x82905100);
    __imp__sub_82905100(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829051A0);
PPC_FUNC(sub_829051A0)
{
    T535Nat(ctx, 0x829051A0);
    __imp__sub_829051A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905728);
PPC_FUNC(sub_82905728)
{
    T535Nat(ctx, 0x82905728);
    __imp__sub_82905728(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829057C8);
PPC_FUNC(sub_829057C8)
{
    T535Nat(ctx, 0x829057C8);
    __imp__sub_829057C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905868);
PPC_FUNC(sub_82905868)
{
    T535Nat(ctx, 0x82905868);
    __imp__sub_82905868(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905900);
PPC_FUNC(sub_82905900)
{
    T535Nat(ctx, 0x82905900);
    __imp__sub_82905900(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905958);
PPC_FUNC(sub_82905958)
{
    T535Nat(ctx, 0x82905958);
    __imp__sub_82905958(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829059C0);
PPC_FUNC(sub_829059C0)
{
    T535Nat(ctx, 0x829059C0);
    __imp__sub_829059C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905A68);
PPC_FUNC(sub_82905A68)
{
    T535Nat(ctx, 0x82905A68);
    __imp__sub_82905A68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82905B10);
PPC_FUNC(sub_82905B10)
{
    T535Nat(ctx, 0x82905B10);
    __imp__sub_82905B10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82910190);
PPC_FUNC(sub_82910190)
{
    T535Nat(ctx, 0x82910190);
    __imp__sub_82910190(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82910238);
PPC_FUNC(sub_82910238)
{
    T535Nat(ctx, 0x82910238);
    __imp__sub_82910238(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829140B0);
PPC_FUNC(sub_829140B0)
{
    T535Nat(ctx, 0x829140B0);
    __imp__sub_829140B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914138);
PPC_FUNC(sub_82914138)
{
    T535Nat(ctx, 0x82914138);
    __imp__sub_82914138(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829141E8);
PPC_FUNC(sub_829141E8)
{
    T535Nat(ctx, 0x829141E8);
    __imp__sub_829141E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914268);
PPC_FUNC(sub_82914268)
{
    T535Nat(ctx, 0x82914268);
    __imp__sub_82914268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914310);
PPC_FUNC(sub_82914310)
{
    T535Nat(ctx, 0x82914310);
    __imp__sub_82914310(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829143B8);
PPC_FUNC(sub_829143B8)
{
    T535Nat(ctx, 0x829143B8);
    __imp__sub_829143B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914460);
PPC_FUNC(sub_82914460)
{
    T535Nat(ctx, 0x82914460);
    __imp__sub_82914460(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914530);
PPC_FUNC(sub_82914530)
{
    T535Nat(ctx, 0x82914530);
    __imp__sub_82914530(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829145B0);
PPC_FUNC(sub_829145B0)
{
    T535Nat(ctx, 0x829145B0);
    __imp__sub_829145B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914608);
PPC_FUNC(sub_82914608)
{
    T535Nat(ctx, 0x82914608);
    __imp__sub_82914608(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914660);
PPC_FUNC(sub_82914660)
{
    T535Nat(ctx, 0x82914660);
    __imp__sub_82914660(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829146B8);
PPC_FUNC(sub_829146B8)
{
    T535Nat(ctx, 0x829146B8);
    __imp__sub_829146B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914718);
PPC_FUNC(sub_82914718)
{
    T535Nat(ctx, 0x82914718);
    __imp__sub_82914718(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914750);
PPC_FUNC(sub_82914750)
{
    T535Nat(ctx, 0x82914750);
    __imp__sub_82914750(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914AC0);
PPC_FUNC(sub_82914AC0)
{
    T535Nat(ctx, 0x82914AC0);
    __imp__sub_82914AC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914AF8);
PPC_FUNC(sub_82914AF8)
{
    T535Nat(ctx, 0x82914AF8);
    __imp__sub_82914AF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914B30);
PPC_FUNC(sub_82914B30)
{
    T535Nat(ctx, 0x82914B30);
    __imp__sub_82914B30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914B68);
PPC_FUNC(sub_82914B68)
{
    T535Nat(ctx, 0x82914B68);
    __imp__sub_82914B68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914BA0);
PPC_FUNC(sub_82914BA0)
{
    T535Nat(ctx, 0x82914BA0);
    __imp__sub_82914BA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82914BD8);
PPC_FUNC(sub_82914BD8)
{
    T535Nat(ctx, 0x82914BD8);
    __imp__sub_82914BD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82915028);
PPC_FUNC(sub_82915028)
{
    T535Nat(ctx, 0x82915028);
    __imp__sub_82915028(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829150D0);
PPC_FUNC(sub_829150D0)
{
    T535Nat(ctx, 0x829150D0);
    __imp__sub_829150D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82915170);
PPC_FUNC(sub_82915170)
{
    T535Nat(ctx, 0x82915170);
    __imp__sub_82915170(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82915200);
PPC_FUNC(sub_82915200)
{
    T535Nat(ctx, 0x82915200);
    __imp__sub_82915200(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82915308);
PPC_FUNC(sub_82915308)
{
    T535Nat(ctx, 0x82915308);
    __imp__sub_82915308(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918088);
PPC_FUNC(sub_82918088)
{
    T535Nat(ctx, 0x82918088);
    __imp__sub_82918088(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918168);
PPC_FUNC(sub_82918168)
{
    T535Nat(ctx, 0x82918168);
    __imp__sub_82918168(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918238);
PPC_FUNC(sub_82918238)
{
    T535Nat(ctx, 0x82918238);
    __imp__sub_82918238(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918300);
PPC_FUNC(sub_82918300)
{
    T535Nat(ctx, 0x82918300);
    __imp__sub_82918300(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829183C8);
PPC_FUNC(sub_829183C8)
{
    T535Nat(ctx, 0x829183C8);
    __imp__sub_829183C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918480);
PPC_FUNC(sub_82918480)
{
    T535Nat(ctx, 0x82918480);
    __imp__sub_82918480(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829185E0);
PPC_FUNC(sub_829185E0)
{
    T535Nat(ctx, 0x829185E0);
    __imp__sub_829185E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918630);
PPC_FUNC(sub_82918630)
{
    T535Nat(ctx, 0x82918630);
    __imp__sub_82918630(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829187A8);
PPC_FUNC(sub_829187A8)
{
    T535Nat(ctx, 0x829187A8);
    __imp__sub_829187A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918898);
PPC_FUNC(sub_82918898)
{
    T535Nat(ctx, 0x82918898);
    __imp__sub_82918898(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918938);
PPC_FUNC(sub_82918938)
{
    T535Nat(ctx, 0x82918938);
    __imp__sub_82918938(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829189B8);
PPC_FUNC(sub_829189B8)
{
    T535Nat(ctx, 0x829189B8);
    __imp__sub_829189B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918B18);
PPC_FUNC(sub_82918B18)
{
    T535Nat(ctx, 0x82918B18);
    __imp__sub_82918B18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918D20);
PPC_FUNC(sub_82918D20)
{
    T535Nat(ctx, 0x82918D20);
    __imp__sub_82918D20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918D80);
PPC_FUNC(sub_82918D80)
{
    T535Nat(ctx, 0x82918D80);
    __imp__sub_82918D80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918DE8);
PPC_FUNC(sub_82918DE8)
{
    T535Nat(ctx, 0x82918DE8);
    __imp__sub_82918DE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918E80);
PPC_FUNC(sub_82918E80)
{
    T535Nat(ctx, 0x82918E80);
    __imp__sub_82918E80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918F18);
PPC_FUNC(sub_82918F18)
{
    T535Nat(ctx, 0x82918F18);
    __imp__sub_82918F18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82918FB0);
PPC_FUNC(sub_82918FB0)
{
    T535Nat(ctx, 0x82918FB0);
    __imp__sub_82918FB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919010);
PPC_FUNC(sub_82919010)
{
    T535Nat(ctx, 0x82919010);
    __imp__sub_82919010(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919070);
PPC_FUNC(sub_82919070)
{
    T535Nat(ctx, 0x82919070);
    __imp__sub_82919070(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829190E0);
PPC_FUNC(sub_829190E0)
{
    T535Nat(ctx, 0x829190E0);
    __imp__sub_829190E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919158);
PPC_FUNC(sub_82919158)
{
    T535Nat(ctx, 0x82919158);
    __imp__sub_82919158(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829191C8);
PPC_FUNC(sub_829191C8)
{
    T535Nat(ctx, 0x829191C8);
    __imp__sub_829191C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919230);
PPC_FUNC(sub_82919230)
{
    T535Nat(ctx, 0x82919230);
    __imp__sub_82919230(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829192A0);
PPC_FUNC(sub_829192A0)
{
    T535Nat(ctx, 0x829192A0);
    __imp__sub_829192A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919360);
PPC_FUNC(sub_82919360)
{
    T535Nat(ctx, 0x82919360);
    __imp__sub_82919360(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829193C0);
PPC_FUNC(sub_829193C0)
{
    T535Nat(ctx, 0x829193C0);
    __imp__sub_829193C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919428);
PPC_FUNC(sub_82919428)
{
    T535Nat(ctx, 0x82919428);
    __imp__sub_82919428(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829194D0);
PPC_FUNC(sub_829194D0)
{
    T535Nat(ctx, 0x829194D0);
    __imp__sub_829194D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919570);
PPC_FUNC(sub_82919570)
{
    T535Nat(ctx, 0x82919570);
    __imp__sub_82919570(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829195E8);
PPC_FUNC(sub_829195E8)
{
    T535Nat(ctx, 0x829195E8);
    __imp__sub_829195E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919678);
PPC_FUNC(sub_82919678)
{
    T535Nat(ctx, 0x82919678);
    __imp__sub_82919678(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919710);
PPC_FUNC(sub_82919710)
{
    T535Nat(ctx, 0x82919710);
    __imp__sub_82919710(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919780);
PPC_FUNC(sub_82919780)
{
    T535Nat(ctx, 0x82919780);
    __imp__sub_82919780(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829199E8);
PPC_FUNC(sub_829199E8)
{
    T535Nat(ctx, 0x829199E8);
    __imp__sub_829199E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919A50);
PPC_FUNC(sub_82919A50)
{
    T535Nat(ctx, 0x82919A50);
    __imp__sub_82919A50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919AC0);
PPC_FUNC(sub_82919AC0)
{
    T535Nat(ctx, 0x82919AC0);
    __imp__sub_82919AC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919B28);
PPC_FUNC(sub_82919B28)
{
    T535Nat(ctx, 0x82919B28);
    __imp__sub_82919B28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919B98);
PPC_FUNC(sub_82919B98)
{
    T535Nat(ctx, 0x82919B98);
    __imp__sub_82919B98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919C00);
PPC_FUNC(sub_82919C00)
{
    T535Nat(ctx, 0x82919C00);
    __imp__sub_82919C00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919C70);
PPC_FUNC(sub_82919C70)
{
    T535Nat(ctx, 0x82919C70);
    __imp__sub_82919C70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919CF0);
PPC_FUNC(sub_82919CF0)
{
    T535Nat(ctx, 0x82919CF0);
    __imp__sub_82919CF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919D78);
PPC_FUNC(sub_82919D78)
{
    T535Nat(ctx, 0x82919D78);
    __imp__sub_82919D78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919DF0);
PPC_FUNC(sub_82919DF0)
{
    T535Nat(ctx, 0x82919DF0);
    __imp__sub_82919DF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919E40);
PPC_FUNC(sub_82919E40)
{
    T535Nat(ctx, 0x82919E40);
    __imp__sub_82919E40(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919EC0);
PPC_FUNC(sub_82919EC0)
{
    T535Nat(ctx, 0x82919EC0);
    __imp__sub_82919EC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919F18);
PPC_FUNC(sub_82919F18)
{
    T535Nat(ctx, 0x82919F18);
    __imp__sub_82919F18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919F88);
PPC_FUNC(sub_82919F88)
{
    T535Nat(ctx, 0x82919F88);
    __imp__sub_82919F88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82919FF8);
PPC_FUNC(sub_82919FF8)
{
    T535Nat(ctx, 0x82919FF8);
    __imp__sub_82919FF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A068);
PPC_FUNC(sub_8291A068)
{
    T535Nat(ctx, 0x8291A068);
    __imp__sub_8291A068(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A0E0);
PPC_FUNC(sub_8291A0E0)
{
    T535Nat(ctx, 0x8291A0E0);
    __imp__sub_8291A0E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A168);
PPC_FUNC(sub_8291A168)
{
    T535Nat(ctx, 0x8291A168);
    __imp__sub_8291A168(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A1E0);
PPC_FUNC(sub_8291A1E0)
{
    T535Nat(ctx, 0x8291A1E0);
    __imp__sub_8291A1E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A260);
PPC_FUNC(sub_8291A260)
{
    T535Nat(ctx, 0x8291A260);
    __imp__sub_8291A260(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A308);
PPC_FUNC(sub_8291A308)
{
    T535Nat(ctx, 0x8291A308);
    __imp__sub_8291A308(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A410);
PPC_FUNC(sub_8291A410)
{
    T535Nat(ctx, 0x8291A410);
    __imp__sub_8291A410(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A4A0);
PPC_FUNC(sub_8291A4A0)
{
    T535Nat(ctx, 0x8291A4A0);
    __imp__sub_8291A4A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A538);
PPC_FUNC(sub_8291A538)
{
    T535Nat(ctx, 0x8291A538);
    __imp__sub_8291A538(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A5F8);
PPC_FUNC(sub_8291A5F8)
{
    T535Nat(ctx, 0x8291A5F8);
    __imp__sub_8291A5F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A6C0);
PPC_FUNC(sub_8291A6C0)
{
    T535Nat(ctx, 0x8291A6C0);
    __imp__sub_8291A6C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A758);
PPC_FUNC(sub_8291A758)
{
    T535Nat(ctx, 0x8291A758);
    __imp__sub_8291A758(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A7F0);
PPC_FUNC(sub_8291A7F0)
{
    T535Nat(ctx, 0x8291A7F0);
    __imp__sub_8291A7F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A850);
PPC_FUNC(sub_8291A850)
{
    T535Nat(ctx, 0x8291A850);
    __imp__sub_8291A850(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A8B0);
PPC_FUNC(sub_8291A8B0)
{
    T535Nat(ctx, 0x8291A8B0);
    __imp__sub_8291A8B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A910);
PPC_FUNC(sub_8291A910)
{
    T535Nat(ctx, 0x8291A910);
    __imp__sub_8291A910(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A988);
PPC_FUNC(sub_8291A988)
{
    T535Nat(ctx, 0x8291A988);
    __imp__sub_8291A988(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291A9F8);
PPC_FUNC(sub_8291A9F8)
{
    T535Nat(ctx, 0x8291A9F8);
    __imp__sub_8291A9F8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AA68);
PPC_FUNC(sub_8291AA68)
{
    T535Nat(ctx, 0x8291AA68);
    __imp__sub_8291AA68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AB18);
PPC_FUNC(sub_8291AB18)
{
    T535Nat(ctx, 0x8291AB18);
    __imp__sub_8291AB18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291ABB8);
PPC_FUNC(sub_8291ABB8)
{
    T535Nat(ctx, 0x8291ABB8);
    __imp__sub_8291ABB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AC18);
PPC_FUNC(sub_8291AC18)
{
    T535Nat(ctx, 0x8291AC18);
    __imp__sub_8291AC18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AC90);
PPC_FUNC(sub_8291AC90)
{
    T535Nat(ctx, 0x8291AC90);
    __imp__sub_8291AC90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291ACF8);
PPC_FUNC(sub_8291ACF8)
{
    T535Nat(ctx, 0x8291ACF8);
    __imp__sub_8291ACF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291ADA0);
PPC_FUNC(sub_8291ADA0)
{
    T535Nat(ctx, 0x8291ADA0);
    __imp__sub_8291ADA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AE68);
PPC_FUNC(sub_8291AE68)
{
    T535Nat(ctx, 0x8291AE68);
    __imp__sub_8291AE68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AED0);
PPC_FUNC(sub_8291AED0)
{
    T535Nat(ctx, 0x8291AED0);
    __imp__sub_8291AED0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AF38);
PPC_FUNC(sub_8291AF38)
{
    T535Nat(ctx, 0x8291AF38);
    __imp__sub_8291AF38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291AFC0);
PPC_FUNC(sub_8291AFC0)
{
    T535Nat(ctx, 0x8291AFC0);
    __imp__sub_8291AFC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B040);
PPC_FUNC(sub_8291B040)
{
    T535Nat(ctx, 0x8291B040);
    __imp__sub_8291B040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B0A8);
PPC_FUNC(sub_8291B0A8)
{
    T535Nat(ctx, 0x8291B0A8);
    __imp__sub_8291B0A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B100);
PPC_FUNC(sub_8291B100)
{
    T535Nat(ctx, 0x8291B100);
    __imp__sub_8291B100(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B160);
PPC_FUNC(sub_8291B160)
{
    T535Nat(ctx, 0x8291B160);
    __imp__sub_8291B160(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B1C8);
PPC_FUNC(sub_8291B1C8)
{
    T535Nat(ctx, 0x8291B1C8);
    __imp__sub_8291B1C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B230);
PPC_FUNC(sub_8291B230)
{
    T535Nat(ctx, 0x8291B230);
    __imp__sub_8291B230(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B298);
PPC_FUNC(sub_8291B298)
{
    T535Nat(ctx, 0x8291B298);
    __imp__sub_8291B298(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B7A0);
PPC_FUNC(sub_8291B7A0)
{
    T535Nat(ctx, 0x8291B7A0);
    __imp__sub_8291B7A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B810);
PPC_FUNC(sub_8291B810)
{
    T535Nat(ctx, 0x8291B810);
    __imp__sub_8291B810(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B880);
PPC_FUNC(sub_8291B880)
{
    T535Nat(ctx, 0x8291B880);
    __imp__sub_8291B880(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B8F0);
PPC_FUNC(sub_8291B8F0)
{
    T535Nat(ctx, 0x8291B8F0);
    __imp__sub_8291B8F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291B9A8);
PPC_FUNC(sub_8291B9A8)
{
    T535Nat(ctx, 0x8291B9A8);
    __imp__sub_8291B9A8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BA10);
PPC_FUNC(sub_8291BA10)
{
    T535Nat(ctx, 0x8291BA10);
    __imp__sub_8291BA10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BAA0);
PPC_FUNC(sub_8291BAA0)
{
    T535Nat(ctx, 0x8291BAA0);
    __imp__sub_8291BAA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BB58);
PPC_FUNC(sub_8291BB58)
{
    T535Nat(ctx, 0x8291BB58);
    __imp__sub_8291BB58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BC18);
PPC_FUNC(sub_8291BC18)
{
    T535Nat(ctx, 0x8291BC18);
    __imp__sub_8291BC18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BC78);
PPC_FUNC(sub_8291BC78)
{
    T535Nat(ctx, 0x8291BC78);
    __imp__sub_8291BC78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BD00);
PPC_FUNC(sub_8291BD00)
{
    T535Nat(ctx, 0x8291BD00);
    __imp__sub_8291BD00(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BD68);
PPC_FUNC(sub_8291BD68)
{
    T535Nat(ctx, 0x8291BD68);
    __imp__sub_8291BD68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BDF8);
PPC_FUNC(sub_8291BDF8)
{
    T535Nat(ctx, 0x8291BDF8);
    __imp__sub_8291BDF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BE58);
PPC_FUNC(sub_8291BE58)
{
    T535Nat(ctx, 0x8291BE58);
    __imp__sub_8291BE58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BED8);
PPC_FUNC(sub_8291BED8)
{
    T535Nat(ctx, 0x8291BED8);
    __imp__sub_8291BED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BF68);
PPC_FUNC(sub_8291BF68)
{
    T535Nat(ctx, 0x8291BF68);
    __imp__sub_8291BF68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291BFA0);
PPC_FUNC(sub_8291BFA0)
{
    T535Nat(ctx, 0x8291BFA0);
    __imp__sub_8291BFA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C008);
PPC_FUNC(sub_8291C008)
{
    T535Nat(ctx, 0x8291C008);
    __imp__sub_8291C008(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C040);
PPC_FUNC(sub_8291C040)
{
    T535Nat(ctx, 0x8291C040);
    __imp__sub_8291C040(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C0A0);
PPC_FUNC(sub_8291C0A0)
{
    T535Nat(ctx, 0x8291C0A0);
    __imp__sub_8291C0A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C108);
PPC_FUNC(sub_8291C108)
{
    T535Nat(ctx, 0x8291C108);
    __imp__sub_8291C108(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C170);
PPC_FUNC(sub_8291C170)
{
    T535Nat(ctx, 0x8291C170);
    __imp__sub_8291C170(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C1D0);
PPC_FUNC(sub_8291C1D0)
{
    T535Nat(ctx, 0x8291C1D0);
    __imp__sub_8291C1D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C238);
PPC_FUNC(sub_8291C238)
{
    T535Nat(ctx, 0x8291C238);
    __imp__sub_8291C238(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C298);
PPC_FUNC(sub_8291C298)
{
    T535Nat(ctx, 0x8291C298);
    __imp__sub_8291C298(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C300);
PPC_FUNC(sub_8291C300)
{
    T535Nat(ctx, 0x8291C300);
    __imp__sub_8291C300(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C368);
PPC_FUNC(sub_8291C368)
{
    T535Nat(ctx, 0x8291C368);
    __imp__sub_8291C368(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C3D0);
PPC_FUNC(sub_8291C3D0)
{
    T535Nat(ctx, 0x8291C3D0);
    __imp__sub_8291C3D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C438);
PPC_FUNC(sub_8291C438)
{
    T535Nat(ctx, 0x8291C438);
    __imp__sub_8291C438(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C4A0);
PPC_FUNC(sub_8291C4A0)
{
    T535Nat(ctx, 0x8291C4A0);
    __imp__sub_8291C4A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C500);
PPC_FUNC(sub_8291C500)
{
    T535Nat(ctx, 0x8291C500);
    __imp__sub_8291C500(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C560);
PPC_FUNC(sub_8291C560)
{
    T535Nat(ctx, 0x8291C560);
    __imp__sub_8291C560(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C5C8);
PPC_FUNC(sub_8291C5C8)
{
    T535Nat(ctx, 0x8291C5C8);
    __imp__sub_8291C5C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C628);
PPC_FUNC(sub_8291C628)
{
    T535Nat(ctx, 0x8291C628);
    __imp__sub_8291C628(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C688);
PPC_FUNC(sub_8291C688)
{
    T535Nat(ctx, 0x8291C688);
    __imp__sub_8291C688(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C6F0);
PPC_FUNC(sub_8291C6F0)
{
    T535Nat(ctx, 0x8291C6F0);
    __imp__sub_8291C6F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C758);
PPC_FUNC(sub_8291C758)
{
    T535Nat(ctx, 0x8291C758);
    __imp__sub_8291C758(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C7C8);
PPC_FUNC(sub_8291C7C8)
{
    T535Nat(ctx, 0x8291C7C8);
    __imp__sub_8291C7C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C868);
PPC_FUNC(sub_8291C868)
{
    T535Nat(ctx, 0x8291C868);
    __imp__sub_8291C868(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C8D0);
PPC_FUNC(sub_8291C8D0)
{
    T535Nat(ctx, 0x8291C8D0);
    __imp__sub_8291C8D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C938);
PPC_FUNC(sub_8291C938)
{
    T535Nat(ctx, 0x8291C938);
    __imp__sub_8291C938(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291C978);
PPC_FUNC(sub_8291C978)
{
    T535Nat(ctx, 0x8291C978);
    __imp__sub_8291C978(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CA30);
PPC_FUNC(sub_8291CA30)
{
    T535Nat(ctx, 0x8291CA30);
    __imp__sub_8291CA30(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CAE0);
PPC_FUNC(sub_8291CAE0)
{
    T535Nat(ctx, 0x8291CAE0);
    __imp__sub_8291CAE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CBA0);
PPC_FUNC(sub_8291CBA0)
{
    T535Nat(ctx, 0x8291CBA0);
    __imp__sub_8291CBA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CC70);
PPC_FUNC(sub_8291CC70)
{
    T535Nat(ctx, 0x8291CC70);
    __imp__sub_8291CC70(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CD28);
PPC_FUNC(sub_8291CD28)
{
    T535Nat(ctx, 0x8291CD28);
    __imp__sub_8291CD28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CDD8);
PPC_FUNC(sub_8291CDD8)
{
    T535Nat(ctx, 0x8291CDD8);
    __imp__sub_8291CDD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CE98);
PPC_FUNC(sub_8291CE98)
{
    T535Nat(ctx, 0x8291CE98);
    __imp__sub_8291CE98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291CF68);
PPC_FUNC(sub_8291CF68)
{
    T535Nat(ctx, 0x8291CF68);
    __imp__sub_8291CF68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D030);
PPC_FUNC(sub_8291D030)
{
    T535Nat(ctx, 0x8291D030);
    __imp__sub_8291D030(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D108);
PPC_FUNC(sub_8291D108)
{
    T535Nat(ctx, 0x8291D108);
    __imp__sub_8291D108(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D1F0);
PPC_FUNC(sub_8291D1F0)
{
    T535Nat(ctx, 0x8291D1F0);
    __imp__sub_8291D1F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D2E8);
PPC_FUNC(sub_8291D2E8)
{
    T535Nat(ctx, 0x8291D2E8);
    __imp__sub_8291D2E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D398);
PPC_FUNC(sub_8291D398)
{
    T535Nat(ctx, 0x8291D398);
    __imp__sub_8291D398(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D458);
PPC_FUNC(sub_8291D458)
{
    T535Nat(ctx, 0x8291D458);
    __imp__sub_8291D458(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D528);
PPC_FUNC(sub_8291D528)
{
    T535Nat(ctx, 0x8291D528);
    __imp__sub_8291D528(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D608);
PPC_FUNC(sub_8291D608)
{
    T535Nat(ctx, 0x8291D608);
    __imp__sub_8291D608(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D6C0);
PPC_FUNC(sub_8291D6C0)
{
    T535Nat(ctx, 0x8291D6C0);
    __imp__sub_8291D6C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D770);
PPC_FUNC(sub_8291D770)
{
    T535Nat(ctx, 0x8291D770);
    __imp__sub_8291D770(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D830);
PPC_FUNC(sub_8291D830)
{
    T535Nat(ctx, 0x8291D830);
    __imp__sub_8291D830(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D900);
PPC_FUNC(sub_8291D900)
{
    T535Nat(ctx, 0x8291D900);
    __imp__sub_8291D900(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291D9B8);
PPC_FUNC(sub_8291D9B8)
{
    T535Nat(ctx, 0x8291D9B8);
    __imp__sub_8291D9B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291DA68);
PPC_FUNC(sub_8291DA68)
{
    T535Nat(ctx, 0x8291DA68);
    __imp__sub_8291DA68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291DB28);
PPC_FUNC(sub_8291DB28)
{
    T535Nat(ctx, 0x8291DB28);
    __imp__sub_8291DB28(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291DBF8);
PPC_FUNC(sub_8291DBF8)
{
    T535Nat(ctx, 0x8291DBF8);
    __imp__sub_8291DBF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291DCC0);
PPC_FUNC(sub_8291DCC0)
{
    T535Nat(ctx, 0x8291DCC0);
    __imp__sub_8291DCC0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291DD98);
PPC_FUNC(sub_8291DD98)
{
    T535Nat(ctx, 0x8291DD98);
    __imp__sub_8291DD98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291DE80);
PPC_FUNC(sub_8291DE80)
{
    T535Nat(ctx, 0x8291DE80);
    __imp__sub_8291DE80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291DF78);
PPC_FUNC(sub_8291DF78)
{
    T535Nat(ctx, 0x8291DF78);
    __imp__sub_8291DF78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E028);
PPC_FUNC(sub_8291E028)
{
    T535Nat(ctx, 0x8291E028);
    __imp__sub_8291E028(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E0E8);
PPC_FUNC(sub_8291E0E8)
{
    T535Nat(ctx, 0x8291E0E8);
    __imp__sub_8291E0E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E1B8);
PPC_FUNC(sub_8291E1B8)
{
    T535Nat(ctx, 0x8291E1B8);
    __imp__sub_8291E1B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E290);
PPC_FUNC(sub_8291E290)
{
    T535Nat(ctx, 0x8291E290);
    __imp__sub_8291E290(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E2F0);
PPC_FUNC(sub_8291E2F0)
{
    T535Nat(ctx, 0x8291E2F0);
    __imp__sub_8291E2F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E358);
PPC_FUNC(sub_8291E358)
{
    T535Nat(ctx, 0x8291E358);
    __imp__sub_8291E358(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E3B0);
PPC_FUNC(sub_8291E3B0)
{
    T535Nat(ctx, 0x8291E3B0);
    __imp__sub_8291E3B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E438);
PPC_FUNC(sub_8291E438)
{
    T535Nat(ctx, 0x8291E438);
    __imp__sub_8291E438(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E4B8);
PPC_FUNC(sub_8291E4B8)
{
    T535Nat(ctx, 0x8291E4B8);
    __imp__sub_8291E4B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E520);
PPC_FUNC(sub_8291E520)
{
    T535Nat(ctx, 0x8291E520);
    __imp__sub_8291E520(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E578);
PPC_FUNC(sub_8291E578)
{
    T535Nat(ctx, 0x8291E578);
    __imp__sub_8291E578(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E600);
PPC_FUNC(sub_8291E600)
{
    T535Nat(ctx, 0x8291E600);
    __imp__sub_8291E600(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291E9A0);
PPC_FUNC(sub_8291E9A0)
{
    T535Nat(ctx, 0x8291E9A0);
    __imp__sub_8291E9A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EA08);
PPC_FUNC(sub_8291EA08)
{
    T535Nat(ctx, 0x8291EA08);
    __imp__sub_8291EA08(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EA60);
PPC_FUNC(sub_8291EA60)
{
    T535Nat(ctx, 0x8291EA60);
    __imp__sub_8291EA60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EAC8);
PPC_FUNC(sub_8291EAC8)
{
    T535Nat(ctx, 0x8291EAC8);
    __imp__sub_8291EAC8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EB20);
PPC_FUNC(sub_8291EB20)
{
    T535Nat(ctx, 0x8291EB20);
    __imp__sub_8291EB20(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EB88);
PPC_FUNC(sub_8291EB88)
{
    T535Nat(ctx, 0x8291EB88);
    __imp__sub_8291EB88(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EBE8);
PPC_FUNC(sub_8291EBE8)
{
    T535Nat(ctx, 0x8291EBE8);
    __imp__sub_8291EBE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EC50);
PPC_FUNC(sub_8291EC50)
{
    T535Nat(ctx, 0x8291EC50);
    __imp__sub_8291EC50(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291ECB0);
PPC_FUNC(sub_8291ECB0)
{
    T535Nat(ctx, 0x8291ECB0);
    __imp__sub_8291ECB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291ED18);
PPC_FUNC(sub_8291ED18)
{
    T535Nat(ctx, 0x8291ED18);
    __imp__sub_8291ED18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291ED78);
PPC_FUNC(sub_8291ED78)
{
    T535Nat(ctx, 0x8291ED78);
    __imp__sub_8291ED78(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EDD8);
PPC_FUNC(sub_8291EDD8)
{
    T535Nat(ctx, 0x8291EDD8);
    __imp__sub_8291EDD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EE38);
PPC_FUNC(sub_8291EE38)
{
    T535Nat(ctx, 0x8291EE38);
    __imp__sub_8291EE38(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EE98);
PPC_FUNC(sub_8291EE98)
{
    T535Nat(ctx, 0x8291EE98);
    __imp__sub_8291EE98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EEF8);
PPC_FUNC(sub_8291EEF8)
{
    T535Nat(ctx, 0x8291EEF8);
    __imp__sub_8291EEF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EF68);
PPC_FUNC(sub_8291EF68)
{
    T535Nat(ctx, 0x8291EF68);
    __imp__sub_8291EF68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291EFD8);
PPC_FUNC(sub_8291EFD8)
{
    T535Nat(ctx, 0x8291EFD8);
    __imp__sub_8291EFD8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F048);
PPC_FUNC(sub_8291F048)
{
    T535Nat(ctx, 0x8291F048);
    __imp__sub_8291F048(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F0B8);
PPC_FUNC(sub_8291F0B8)
{
    T535Nat(ctx, 0x8291F0B8);
    __imp__sub_8291F0B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F148);
PPC_FUNC(sub_8291F148)
{
    T535Nat(ctx, 0x8291F148);
    __imp__sub_8291F148(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F380);
PPC_FUNC(sub_8291F380)
{
    T535Nat(ctx, 0x8291F380);
    __imp__sub_8291F380(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F3E0);
PPC_FUNC(sub_8291F3E0)
{
    T535Nat(ctx, 0x8291F3E0);
    __imp__sub_8291F3E0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F440);
PPC_FUNC(sub_8291F440)
{
    T535Nat(ctx, 0x8291F440);
    __imp__sub_8291F440(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F4A0);
PPC_FUNC(sub_8291F4A0)
{
    T535Nat(ctx, 0x8291F4A0);
    __imp__sub_8291F4A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F500);
PPC_FUNC(sub_8291F500)
{
    T535Nat(ctx, 0x8291F500);
    __imp__sub_8291F500(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F560);
PPC_FUNC(sub_8291F560)
{
    T535Nat(ctx, 0x8291F560);
    __imp__sub_8291F560(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F5C8);
PPC_FUNC(sub_8291F5C8)
{
    T535Nat(ctx, 0x8291F5C8);
    __imp__sub_8291F5C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F668);
PPC_FUNC(sub_8291F668)
{
    T535Nat(ctx, 0x8291F668);
    __imp__sub_8291F668(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F6C8);
PPC_FUNC(sub_8291F6C8)
{
    T535Nat(ctx, 0x8291F6C8);
    __imp__sub_8291F6C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F780);
PPC_FUNC(sub_8291F780)
{
    T535Nat(ctx, 0x8291F780);
    __imp__sub_8291F780(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F838);
PPC_FUNC(sub_8291F838)
{
    T535Nat(ctx, 0x8291F838);
    __imp__sub_8291F838(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F8E8);
PPC_FUNC(sub_8291F8E8)
{
    T535Nat(ctx, 0x8291F8E8);
    __imp__sub_8291F8E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F990);
PPC_FUNC(sub_8291F990)
{
    T535Nat(ctx, 0x8291F990);
    __imp__sub_8291F990(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291F9F0);
PPC_FUNC(sub_8291F9F0)
{
    T535Nat(ctx, 0x8291F9F0);
    __imp__sub_8291F9F0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291FA60);
PPC_FUNC(sub_8291FA60)
{
    T535Nat(ctx, 0x8291FA60);
    __imp__sub_8291FA60(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291FAD0);
PPC_FUNC(sub_8291FAD0)
{
    T535Nat(ctx, 0x8291FAD0);
    __imp__sub_8291FAD0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291FC68);
PPC_FUNC(sub_8291FC68)
{
    T535Nat(ctx, 0x8291FC68);
    __imp__sub_8291FC68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8291FFA0);
PPC_FUNC(sub_8291FFA0)
{
    T535Nat(ctx, 0x8291FFA0);
    __imp__sub_8291FFA0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82920050);
PPC_FUNC(sub_82920050)
{
    T535Nat(ctx, 0x82920050);
    __imp__sub_82920050(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829200B0);
PPC_FUNC(sub_829200B0)
{
    T535Nat(ctx, 0x829200B0);
    __imp__sub_829200B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82922400);
PPC_FUNC(sub_82922400)
{
    T535Nat(ctx, 0x82922400);
    __imp__sub_82922400(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82922490);
PPC_FUNC(sub_82922490)
{
    T535Nat(ctx, 0x82922490);
    __imp__sub_82922490(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82922520);
PPC_FUNC(sub_82922520)
{
    T535Nat(ctx, 0x82922520);
    __imp__sub_82922520(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829225A0);
PPC_FUNC(sub_829225A0)
{
    T535Nat(ctx, 0x829225A0);
    __imp__sub_829225A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82922648);
PPC_FUNC(sub_82922648)
{
    T535Nat(ctx, 0x82922648);
    __imp__sub_82922648(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829226C8);
PPC_FUNC(sub_829226C8)
{
    T535Nat(ctx, 0x829226C8);
    __imp__sub_829226C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82922AB8);
PPC_FUNC(sub_82922AB8)
{
    T535Nat(ctx, 0x82922AB8);
    __imp__sub_82922AB8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82922D98);
PPC_FUNC(sub_82922D98)
{
    T535Nat(ctx, 0x82922D98);
    __imp__sub_82922D98(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82923CF0);
PPC_FUNC(sub_82923CF0)
{
    T535Nat(ctx, 0x82923CF0);
    __imp__sub_82923CF0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82923DE0);
PPC_FUNC(sub_82923DE0)
{
    T535Nat(ctx, 0x82923DE0);
    __imp__sub_82923DE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82923E80);
PPC_FUNC(sub_82923E80)
{
    T535Nat(ctx, 0x82923E80);
    __imp__sub_82923E80(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82923EF8);
PPC_FUNC(sub_82923EF8)
{
    T535Nat(ctx, 0x82923EF8);
    __imp__sub_82923EF8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924098);
PPC_FUNC(sub_82924098)
{
    T535Nat(ctx, 0x82924098);
    __imp__sub_82924098(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924198);
PPC_FUNC(sub_82924198)
{
    T535Nat(ctx, 0x82924198);
    __imp__sub_82924198(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924238);
PPC_FUNC(sub_82924238)
{
    T535Nat(ctx, 0x82924238);
    __imp__sub_82924238(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829242A0);
PPC_FUNC(sub_829242A0)
{
    T535Nat(ctx, 0x829242A0);
    __imp__sub_829242A0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924320);
PPC_FUNC(sub_82924320)
{
    T535Nat(ctx, 0x82924320);
    __imp__sub_82924320(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829243B0);
PPC_FUNC(sub_829243B0)
{
    T535Nat(ctx, 0x829243B0);
    __imp__sub_829243B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924430);
PPC_FUNC(sub_82924430)
{
    T535Nat(ctx, 0x82924430);
    __imp__sub_82924430(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829244C0);
PPC_FUNC(sub_829244C0)
{
    T535Nat(ctx, 0x829244C0);
    __imp__sub_829244C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924540);
PPC_FUNC(sub_82924540)
{
    T535Nat(ctx, 0x82924540);
    __imp__sub_82924540(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829245D8);
PPC_FUNC(sub_829245D8)
{
    T535Nat(ctx, 0x829245D8);
    __imp__sub_829245D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924690);
PPC_FUNC(sub_82924690)
{
    T535Nat(ctx, 0x82924690);
    __imp__sub_82924690(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924700);
PPC_FUNC(sub_82924700)
{
    T535Nat(ctx, 0x82924700);
    __imp__sub_82924700(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924780);
PPC_FUNC(sub_82924780)
{
    T535Nat(ctx, 0x82924780);
    __imp__sub_82924780(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924818);
PPC_FUNC(sub_82924818)
{
    T535Nat(ctx, 0x82924818);
    __imp__sub_82924818(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924898);
PPC_FUNC(sub_82924898)
{
    T535Nat(ctx, 0x82924898);
    __imp__sub_82924898(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924950);
PPC_FUNC(sub_82924950)
{
    T535Nat(ctx, 0x82924950);
    __imp__sub_82924950(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924A10);
PPC_FUNC(sub_82924A10)
{
    T535Nat(ctx, 0x82924A10);
    __imp__sub_82924A10(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924AE0);
PPC_FUNC(sub_82924AE0)
{
    T535Nat(ctx, 0x82924AE0);
    __imp__sub_82924AE0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924BB0);
PPC_FUNC(sub_82924BB0)
{
    T535Nat(ctx, 0x82924BB0);
    __imp__sub_82924BB0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924C58);
PPC_FUNC(sub_82924C58)
{
    T535Nat(ctx, 0x82924C58);
    __imp__sub_82924C58(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924CE8);
PPC_FUNC(sub_82924CE8)
{
    T535Nat(ctx, 0x82924CE8);
    __imp__sub_82924CE8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924D68);
PPC_FUNC(sub_82924D68)
{
    T535Nat(ctx, 0x82924D68);
    __imp__sub_82924D68(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924E18);
PPC_FUNC(sub_82924E18)
{
    T535Nat(ctx, 0x82924E18);
    __imp__sub_82924E18(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924ED8);
PPC_FUNC(sub_82924ED8)
{
    T535Nat(ctx, 0x82924ED8);
    __imp__sub_82924ED8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82924F90);
PPC_FUNC(sub_82924F90)
{
    T535Nat(ctx, 0x82924F90);
    __imp__sub_82924F90(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925058);
PPC_FUNC(sub_82925058)
{
    T535Nat(ctx, 0x82925058);
    __imp__sub_82925058(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925100);
PPC_FUNC(sub_82925100)
{
    T535Nat(ctx, 0x82925100);
    __imp__sub_82925100(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925168);
PPC_FUNC(sub_82925168)
{
    T535Nat(ctx, 0x82925168);
    __imp__sub_82925168(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829251D0);
PPC_FUNC(sub_829251D0)
{
    T535Nat(ctx, 0x829251D0);
    __imp__sub_829251D0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925258);
PPC_FUNC(sub_82925258)
{
    T535Nat(ctx, 0x82925258);
    __imp__sub_82925258(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829252D8);
PPC_FUNC(sub_829252D8)
{
    T535Nat(ctx, 0x829252D8);
    __imp__sub_829252D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925338);
PPC_FUNC(sub_82925338)
{
    T535Nat(ctx, 0x82925338);
    __imp__sub_82925338(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829253D8);
PPC_FUNC(sub_829253D8)
{
    T535Nat(ctx, 0x829253D8);
    __imp__sub_829253D8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925448);
PPC_FUNC(sub_82925448)
{
    T535Nat(ctx, 0x82925448);
    __imp__sub_82925448(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829254C8);
PPC_FUNC(sub_829254C8)
{
    T535Nat(ctx, 0x829254C8);
    __imp__sub_829254C8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925548);
PPC_FUNC(sub_82925548)
{
    T535Nat(ctx, 0x82925548);
    __imp__sub_82925548(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925608);
PPC_FUNC(sub_82925608)
{
    T535Nat(ctx, 0x82925608);
    __imp__sub_82925608(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829256C0);
PPC_FUNC(sub_829256C0)
{
    T535Nat(ctx, 0x829256C0);
    __imp__sub_829256C0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925730);
PPC_FUNC(sub_82925730)
{
    T535Nat(ctx, 0x82925730);
    __imp__sub_82925730(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829257B0);
PPC_FUNC(sub_829257B0)
{
    T535Nat(ctx, 0x829257B0);
    __imp__sub_829257B0(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925820);
PPC_FUNC(sub_82925820)
{
    T535Nat(ctx, 0x82925820);
    __imp__sub_82925820(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925880);
PPC_FUNC(sub_82925880)
{
    T535Nat(ctx, 0x82925880);
    __imp__sub_82925880(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829258E8);
PPC_FUNC(sub_829258E8)
{
    T535Nat(ctx, 0x829258E8);
    __imp__sub_829258E8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82925968);
PPC_FUNC(sub_82925968)
{
    T535Nat(ctx, 0x82925968);
    __imp__sub_82925968(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82926268);
PPC_FUNC(sub_82926268)
{
    T535Nat(ctx, 0x82926268);
    __imp__sub_82926268(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82926960);
PPC_FUNC(sub_82926960)
{
    T535Nat(ctx, 0x82926960);
    __imp__sub_82926960(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8293B948);
PPC_FUNC(sub_8293B948)
{
    T535Nat(ctx, 0x8293B948);
    __imp__sub_8293B948(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82940538);
PPC_FUNC(sub_82940538)
{
    T535Nat(ctx, 0x82940538);
    __imp__sub_82940538(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_829407B8);
PPC_FUNC(sub_829407B8)
{
    T535Nat(ctx, 0x829407B8);
    __imp__sub_829407B8(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82940938);
PPC_FUNC(sub_82940938)
{
    T535Nat(ctx, 0x82940938);
    __imp__sub_82940938(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_8294E668);
PPC_FUNC(sub_8294E668)
{
    T535Nat(ctx, 0x8294E668);
    __imp__sub_8294E668(ctx, base);
} // T535
PPC_FUNC_IMPL(__imp__sub_82ABFBF0);
PPC_FUNC(sub_82ABFBF0)
{
    T535Nat(ctx, 0x82ABFBF0);
    __imp__sub_82ABFBF0(ctx, base);
} // T535
