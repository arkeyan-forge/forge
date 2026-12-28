#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// Players 3 and 4 in Swap Force (extra_players.cpp, games/swapforce/docs/players.md): the rules the hooks follow,
// checked by SFPlayersTest.
namespace sfplayers
{
    // [swapforce] four_players, off in online play.
    bool FourPlayers();

    // The player (3 or 4) whose join waits for a figure, 0: none. Main thread: the adapter's portal prompt asks for it,
    // so the Toy Box opens on that player's seat for their controller.
    int WaitingPlayer();
    // The player the portal screen asks (its +0x148): Player 2's index stands for Player 3's or 4's while the screen
    // runs for them.
    uint32_t ScreenPlayer(uint32_t player);

    // The character manager keeps two players' characters: a hero slot and a sub for each swapper half, each with a
    // heap of its own named by an id (Player 1's hero 0x44, halves 0x46 0x47 ...). Players 3 and 4's characters
    // register in a slot of their own: the same ids are given to the game, the heaps behind them are the spare ids'.
    constexpr uint32_t SlotIds[6] = { 0x44, 0x38, 0x46, 0x47, 0x3A, 0x3B };
    constexpr uint32_t SpareIds[2][6] = { { 0x21, 0x22, 0x23, 0x24, 0x25, 0x26 },
        { 0x27, 0x29, 0x2E, 0x2F, 0x1E, 0x1F } };

    // Players 1 and 2's heroes live in heaps 0x42 and 0x43 (MP_HERO0, MP_HERO1); Players 3 and 4 get heaps of the
    // same size under ids the game leaves to its default heap.
    constexpr uint32_t PlayerTwoHeroHeap = 0x43;
    constexpr uint32_t HeroHeaps[2] = { 0x2C, 0x2D };
    // Their hats: the game keeps a hat heap and a hat record for each of two players (MP_HERO_HAT_0 and _1, 0x4A 0x4B);
    // Players 3 and 4's hats load under ids the game makes no heap for (its lookup still places them [?]), with records
    // of their own.
    constexpr uint32_t HatHeaps[2] = { 0x2A, 0x2B };
    // Players 3 and 4's character sounds go to MP_SOUND (heap 0x33, 3.5 MB; Players 1 and 2 have sound heaps of their
    // own): three swappers and a figure ran it out. With four players it gets this much more, and so does the pool it
    // comes from (the console's system reserve is free here).
    constexpr uint32_t SoundHeap = 0x33;
    constexpr uint32_t ExtraSoundBytes = 0x380000;
    constexpr uint32_t ExtraPoolBytes = 32u << 20; // the physical pool grows by this with four players

    // The extra player (0: Player 3, 1: Player 4) a spare id belongs to, or -1.
    constexpr int SpareOwner(uint32_t id)
    {
        for (int e = 0; e < 2; e++)
            for (uint32_t spare : SpareIds[e])
                if (id == spare)
                    return e;
        return -1;
    }
    // The slot id a spare id stands for, or the id itself.
    constexpr uint32_t SlotIdOf(uint32_t id)
    {
        for (const auto& ids : SpareIds)
            for (int i = 0; i < 6; i++)
                if (id == ids[i])
                    return SlotIds[i];
        return id;
    }
    // The spare id an extra player has for a slot id, or the id itself.
    constexpr uint32_t SpareOf(int extra, uint32_t id)
    {
        for (int i = 0; i < 6; i++)
            if (id == SlotIds[i])
                return SpareIds[extra][i];
        return id;
    }

    // An asset key is "<heap id>:<name>", the id in decimal. The key of the same asset in an extra player's heap, or
    // an empty string when the key names no slot id.
    inline std::string SpareKey(std::string_view key, int extra)
    {
        const size_t colon = key.find(':');
        if (colon == std::string_view::npos || colon == 0 || colon > 3)
            return {};
        uint32_t id = 0;
        for (size_t i = 0; i < colon; i++)
        {
            if (key[i] < '0' || key[i] > '9')
                return {};
            id = id * 10 + uint32_t(key[i] - '0');
        }
        const uint32_t spare = SpareOf(extra, id);
        if (spare == id)
            return {};
        return std::to_string(spare) + std::string(key.substr(colon));
    }

    // Which controller may join as Player 3 or 4: one the game gives no player (seat), that no extra player has, once
    // Players 1 and 2 both play (with Player 2's seat free the game takes the controller itself).
    constexpr bool MayJoin(int pad, int seatPad0, int seatPad1, int extraPad0, int extraPad1)
    {
        return seatPad0 >= 0 && seatPad1 >= 0 && pad != seatPad0 && pad != seatPad1 && pad != extraPad0 &&
               pad != extraPad1;
    }
    // Players 3 and 4 join and play in Story mode only (the game mode's flags, eGM_Story 1): Battle Mode and the other
    // arena modes stay one against one, the Swap Zones (eGM_TurboZones 1024) and lock puzzles (eGM_LockPick 2048) are
    // played alone.
    constexpr uint32_t ModeStory = 1;
    constexpr bool ModeTakesFour(uint32_t mode) { return mode == ModeStory; }
    // The extra player a join takes: Player 3 first, or -1 when both play.
    constexpr int FreeExtra(bool player3, bool player4) { return !player3 ? 0 : !player4 ? 1 : -1; }
    // A join waits this long for a figure, then lapses.
    constexpr double JoinWait = 60;
    // The figure is claimed once no tag changed for this long: a swapper's halves come one tag at a time, and the game
    // pairs them only while the entry they make is nobody's.
    constexpr double ClaimSettle = 1.0;
    constexpr bool Settled(double now, double tagChangedAt) { return now - tagChangedAt >= ClaimSettle; }

    // A place in the world: x and y across, z up (a hero's at +0x28).
    struct Spot
    {
        float x = 0, y = 0, z = 0;
    };
    // The tether between the four (the camera frames Players 1 and 2): no player's own move takes them past LeashStop
    // across from another; Player 3 or 4 left farther from every other player across or up or down (a fall, a lift that
    // took the others; a flying Player 1 hovers some 400 above the ground) is put back by the nearest, and so is one
    // whose controller was left idle HoldFor seconds while holding another back.
    constexpr float LeashStop = 900, LeashWarp = 1300, LeashWarpHeight = 1000, LeashLanding = 40, LandingRise = 20;
    // Fallen below the others: FallFor seconds for the game to catch the hero, then its fall respawn is asked and has
    // RespawnFor seconds before the put-back.
    constexpr double FallFor = 2, RespawnFor = 4;
    constexpr double HoldFor = 5;
    // A menu stays the player's who opened it until none has been open this long.
    constexpr double MenuGap = 0.5;
    // A Skylander out of health lies down this long before its player is asked for another figure.
    constexpr double DownFor = 3;
    // A hero just spawned stands at the world's origin until the game places it: no leash that long.
    constexpr double LeashAfterSpawn = 2;
    // The game's per-player control locks know players 0 and 1; 2 asks for every player. A call's player is a constant 2
    // (every player) or a hero's own number (Player 3 is 2 too): told apart by what set r4 before the call, read back
    // from the instruction just before the branch. 1: a constant 2, 0: anything else, -1: r4 is not set here.
    constexpr int SetsEveryPlayer(uint32_t word)
    {
        const uint32_t op = word >> 26, rd = (word >> 21) & 0x1F, ra = (word >> 16) & 0x1F;
        if (op == 18 || op == 16 || op == 19)
            return 0; // a branch: r4 came from further away, a variable
        if (op == 14 && rd == 4)
            return ra == 0 && (word & 0xFFFF) == 2 ? 1 : 0; // li r4,2 or another addi
        if (op == 31 && (rd == 4 || ra == 4))
            return 0; // mr r4,rS and the other register forms
        if (op >= 32 && op <= 35 && rd == 4)
            return 0; // a load
        return -1;
    }

    // Player 3's or 4's hero counts in the camera's aim only this near Players 1 and 2's centre: where the leash leaves
    // it.
    inline bool InFrame(Spot centre, Spot hero)
    {
        return std::hypot(hero.x - centre.x, hero.y - centre.y) <= LeashWarp &&
               std::fabs(hero.z - centre.z) <= LeashWarpHeight;
    }

    // Where Player 3's or 4's hero arrives: behind Player 1 (facing yaw: x cos, y sin), as high above as the game holds
    // an arriving Skylander (Player 2's, 150). Put just above the floor, it fell through the tutorial ship's deck once
    // the portal screen let it go.
    constexpr float ArrivalRise = 150;
    inline Spot Behind(Spot anchor, float yaw)
    {
        return { anchor.x - LeashLanding * std::cos(yaw), anchor.y - LeashLanding * std::sin(yaw),
            anchor.z + ArrivalRise };
    }

    // After arriving, a hero is watched this long; standing this far below the lower of Players 1 and 2 (a flying one
    // hovers some 400 up) it fell through the floor, and is put back up to this many times.
    constexpr double LandingWatch = 20;
    constexpr float FallThroughDepth = 300;
    constexpr int LandingTries = 2;
    constexpr bool FellThrough(float lowerZ, float z) { return z < lowerZ - FallThroughDepth; }

    inline float Across(Spot a, Spot b) { return std::hypot(a.x - b.x, a.y - b.y); }

    // The player (0 to 3, `in` play) whose distance across player p's move from `last` to now[p] takes past LeashStop,
    // -1 for none: p stays at `last` (no one is pulled along by another's move). Players 1 and 2 keep the game's own
    // tether between them.
    inline int HeldBy(const Spot (&now)[4], const bool (&in)[4], int p, Spot last)
    {
        for (int q = 0; q < 4; q++)
            if (q != p && in[q] && (p >= 2 || q >= 2))
                if (const float d = Across(now[p], now[q]); d > LeashStop && Across(last, now[q]) < d)
                    return q;
        return -1;
    }

    // The nearest other player in play to p, across, when p is farther than LeashWarp across or LeashWarpHeight up or
    // down from every one; -1: not lost.
    inline int LostFrom(const Spot (&now)[4], const bool (&in)[4], int p)
    {
        int nearest = -1;
        for (int q = 0; q < 4; q++)
        {
            if (q == p || !in[q])
                continue;
            if (Across(now[p], now[q]) <= LeashWarp && std::fabs(now[p].z - now[q].z) <= LeashWarpHeight)
                return -1;
            if (nearest < 0 || Across(now[p], now[q]) < Across(now[p], now[nearest]))
                nearest = q;
        }
        return nearest;
    }

    // The tether's step runs 30 times a second: a walk covers at most some 15 units (450 a second), a jump rises at
    // most some 800 a second. A step farther and faster than WarpStep and WarpSpeed is the game's move (a scene, a warp,
    // a respawn): it is not held, and Players 3 and 4 left behind follow. Since a hitch of a few frames lets a walk cover
    // 60, both are needed.
    constexpr float WarpStep = 60, WarpSpeed = 1500;
    inline bool Warped(Spot from, Spot to, double dt)
    {
        const float d = Across(from, to);
        return d > WarpStep && dt > 0 && d / dt > WarpSpeed;
    }

    // A hero carried higher than LaunchHeight above where it last moved slowly up or down (a jump rises some 135, a
    // walk up a slope less than SteadyRise a second) flies (a launch pad) until it stays level LevelFor (or FlightFor at
    // most): no one is held by or put next to a flying hero, or a pad's flight was stopped mid-air.
    constexpr float LaunchHeight = 250, SteadyRise = 300, LevelStep = 1;
    constexpr double LevelFor = 0.25, FlightFor = 4;
    struct Flight
    {
        float ground = 0;
        double since = 0, levelSince = 0;
    };
    inline bool Flying(Flight& f, float z, float rise, double dt, double now)
    {
        if (f.since == 0)
        {
            if (dt > 0 && std::fabs(rise) / dt < SteadyRise)
                f.ground = z;
            else if (z - f.ground > LaunchHeight)
                f.since = now;
            return f.since != 0;
        }
        if (std::fabs(rise) >= LevelStep)
            f.levelSince = 0;
        else if (f.levelSince == 0)
            f.levelSince = now;
        if ((f.levelSince != 0 && now - f.levelSince >= LevelFor) || now - f.since >= FlightFor)
            f = { z, 0, 0 };
        return f.since != 0;
    }

    // The one of Players 1 and 2 moved by the game (`warped`, from `before`) that took it more than WarpStep farther
    // from Player 3 or 4 (p), past LeashStop, with no other of them within LeashStop: p follows it. -1: p stays.
    inline int FollowWarp(
        const Spot (&now)[4], const bool (&in)[4], const bool (&warped)[2], const Spot (&before)[4], int p)
    {
        int to = -1;
        for (int q = 0; q < 2; q++)
        {
            if (!in[q])
                continue;
            if (Across(now[p], now[q]) <= LeashStop)
                return -1;
            if (warped[q] && to < 0 && Across(now[p], now[q]) > Across(now[p], before[q]) + WarpStep)
                to = q;
        }
        return to;
    }

    // Where a hero put back goes: LeashLanding from `anchor`, on its side, a little above.
    inline Spot Beside(Spot anchor, Spot from)
    {
        const float d = Across(anchor, from), k = d > 1 ? LeashLanding / d : 0;
        return { anchor.x + (from.x - anchor.x) * k, anchor.y + (from.y - anchor.y) * k, anchor.z + LandingRise };
    }

    // Rings: Players 3 and 4 get Players 1 and 2's (light blue and red, each a small picture of one colour, the number
    // is part of the ring's shape), and the renderer gives the draws at their feet that picture repainted green and
    // yellow (d3d/place_swap.h), as bright as the colour it replaces. RGBA8, R in the low byte. A ring goes to the
    // nearest of the four heroes across (it may stay on the floor under a jump, and its place lags a fast hero's).
    constexpr uint32_t RingPictureSize = 16;
    constexpr float RingPlaceRadius = 60;
    inline bool RepaintRing(std::vector<uint32_t>& rgba, uint32_t width, uint32_t height)
    {
        if (width > RingPictureSize || height > RingPictureSize || rgba.empty())
            return false;
        const uint32_t first = rgba[0];
        const int r = int(first & 0xFF), g = int((first >> 8) & 0xFF), b = int((first >> 16) & 0xFF);
        for (uint32_t v : rgba)
            if (std::abs(int(v & 0xFF) - r) > 8 || std::abs(int((v >> 8) & 0xFF) - g) > 8 ||
                std::abs(int((v >> 16) & 0xFF) - b) > 8)
                return false;
        const bool blue = b > r + 60 && g > r + 40, red = r > 2 * g + 40 && r > 2 * b + 40;
        if (!blue && !red)
            return false;
        const uint32_t peak = uint32_t(blue ? b : r);
        // Player 2's red is darker than it shows: the yellow is made brighter to show as bright.
        const uint32_t nr = blue ? peak / 5 : std::min(255u, peak * 8 / 5),
                       ng = blue ? peak : std::min(255u, peak * 7 / 5), nb = blue ? peak / 4 : 0;
        for (uint32_t& v : rgba)
            v = (v & 0xFF000000u) | (nb << 16) | (ng << 8) | nr;
        return true;
    }

    // A ring's number is part of its model: a block raised above the flat ring (model y up; the number reads with x to
    // its right, z down it). ReshapeRing takes the number's triangles out and puts Player 3's or 4's (place 0 or 1) in
    // its box, built of blocks as high as the old one, with the same top and side normals. Vertices: 24 bytes, position
    // (3 big-endian floats), normal (a big-endian word, 10 bits each, x lowest), then texture coordinates and tangent,
    // copied from the old number.
    struct Block
    {
        float left, top, right, bottom; // in heights of the number, from its top left
    };
    constexpr float DigitWidth = 0.62f;
    inline std::vector<Block> DigitBlocks(uint32_t digit)
    {
        constexpr float w = DigitWidth, s = 0.21f;
        if (digit == 3)
            return { { 0, 0, w, s }, { 0.12f, 0.5f - s / 2, w, 0.5f + s / 2 }, { 0, 1 - s, w, 1 }, { w - s, 0, w, 1 } };
        if (digit == 4)
            return { { 0, 0, s, 0.66f }, { 0, 0.66f - s, w, 0.66f }, { w - s, 0, w, 1 } };
        return {};
    }
    constexpr uint32_t RingVertexBytes = 24;
    constexpr float RaisedBy = 2.5f; // the number stands some 4 above the band, the band some 1.7 above the outline
    inline float BigFloat(const uint8_t* p)
    {
        const uint32_t word = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
        float f;
        std::memcpy(&f, &word, 4);
        return f;
    }
    inline void PutBig(uint8_t* p, uint32_t word)
    {
        p[0] = uint8_t(word >> 24), p[1] = uint8_t(word >> 16), p[2] = uint8_t(word >> 8), p[3] = uint8_t(word);
    }
    inline bool ReshapeRing(
        uint32_t place, std::vector<uint8_t>& vertices, uint32_t stride, std::vector<uint16_t>& indices)
    {
        const std::vector<Block> blocks = DigitBlocks(place + 3);
        const size_t count = vertices.size() / RingVertexBytes;
        if (stride != RingVertexBytes || blocks.empty() || count < 3 || indices.size() % 3 != 0)
            return false;
        auto at = [&](size_t v, int k) { return BigFloat(&vertices[v * RingVertexBytes + k * 4]); };
        float ringY = at(0, 1), minX = at(0, 0), maxX = at(0, 0);
        for (size_t v = 1; v < count; v++)
            ringY = std::min(ringY, at(v, 1)), minX = std::min(minX, at(v, 0)), maxX = std::max(maxX, at(v, 0));
        std::vector<bool> raised(count);
        size_t first = count;
        float left = 1e9f, right = -1e9f, top = 1e9f, bottom = -1e9f, low = 1e9f, high = -1e9f;
        for (size_t v = 0; v < count; v++)
            if (at(v, 1) > ringY + RaisedBy)
            {
                raised[v] = true;
                first = std::min(first, v);
                left = std::min(left, at(v, 0)), right = std::max(right, at(v, 0));
                top = std::min(top, at(v, 2)), bottom = std::max(bottom, at(v, 2));
                low = std::min(low, at(v, 1)), high = std::max(high, at(v, 1));
            }
        // The ring's outline is flat too, and lies lower than the band: the number is a small part of the ring.
        if (first == count || right - left > (maxX - minX) / 3 || count + blocks.size() * 20 > 0xFFFF)
            return false;
        std::vector<uint16_t> kept;
        for (size_t t = 0; t < indices.size(); t += 3)
        {
            if (indices[t] >= count || indices[t + 1] >= count || indices[t + 2] >= count)
                return false;
            if (!(raised[indices[t]] && raised[indices[t + 1]] && raised[indices[t + 2]]))
                kept.insert(kept.end(), indices.begin() + long(t), indices.begin() + long(t) + 3);
        }
        const float height = bottom - top, x0 = (left + right) / 2 - height * DigitWidth / 2;
        const std::vector<uint8_t> model(
            vertices.begin() + long(first * RingVertexBytes), vertices.begin() + long((first + 1) * RingVertexBytes));
        vertices.resize(count * RingVertexBytes);
        // Four corners facing `normal` (x, y, z: -1, 0 or 1), as two triangles wound as the model's.
        using Quad = std::array<std::array<float, 3>, 4>;
        auto face = [&](const Quad& p, int nx, int ny, int nz) {
            const auto base = uint16_t(vertices.size() / RingVertexBytes);
            for (const auto& c : p)
            {
                vertices.insert(vertices.end(), model.begin(), model.end());
                uint8_t* v = &vertices[vertices.size() - RingVertexBytes];
                for (int k = 0; k < 3; k++)
                    PutBig(v + k * 4, std::bit_cast<uint32_t>(c[k]));
                auto bits = [](int n) { return uint32_t(n > 0 ? 511 : n < 0 ? 513 : 0); };
                PutBig(v + 12, bits(nx) | bits(ny) << 10 | bits(nz) << 20);
            }
            const float a[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] },
                        b[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
            const float along = (a[1] * b[2] - a[2] * b[1]) * float(nx) + (a[2] * b[0] - a[0] * b[2]) * float(ny) +
                                (a[0] * b[1] - a[1] * b[0]) * float(nz);
            const uint16_t order[6] = { 0, 1, 2, 2, 3, 0 }, flipped[6] = { 0, 2, 1, 2, 0, 3 };
            for (uint16_t k : along > 0 ? order : flipped)
                kept.push_back(uint16_t(base + k));
        };
        for (const Block& k : blocks)
        {
            const float l = x0 + k.left * height, r = x0 + k.right * height, t = top + k.top * height,
                        b = top + k.bottom * height;
            face(Quad{ { { l, high, t }, { l, high, b }, { r, high, b }, { r, high, t } } }, 0, 1, 0);
            face(Quad{ { { l, high, t }, { r, high, t }, { r, low, t }, { l, low, t } } }, 0, 0, -1);
            face(Quad{ { { r, high, b }, { l, high, b }, { l, low, b }, { r, low, b } } }, 0, 0, 1);
            face(Quad{ { { l, high, b }, { l, high, t }, { l, low, t }, { l, low, b } } }, -1, 0, 0);
            face(Quad{ { { r, high, t }, { r, high, b }, { r, low, b }, { r, low, t } } }, 1, 0, 0);
        }
        indices = std::move(kept);
        return true;
    }
}
