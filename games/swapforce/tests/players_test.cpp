// SFPlayersTest: the rules of Players 3 and 4 in Swap Force (extra_players.h).
#include "extra_players.h"
#include <cmath>
#include <cstdio>

namespace
{
    int g_failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            std::fprintf(stderr, "FAIL: %s\n", what);
            g_failures++;
        }
    }
}

bool sfplayers::FourPlayers() { return true; }

int main()
{
    using namespace sfplayers;
    static_assert(SpareOwner(0x21) == 0 && SpareOwner(0x26) == 0 && SpareOwner(0x27) == 1 && SpareOwner(0x1F) == 1);
    static_assert(SpareOwner(0x44) == -1 && SpareOwner(0x28) == -1 && SpareOwner(0) == -1);
    static_assert(SlotIdOf(0x24) == 0x47 && SlotIdOf(0x2E) == 0x46 && SlotIdOf(0x44) == 0x44);
    static_assert(SpareOf(0, 0x44) == 0x21 && SpareOf(1, 0x3B) == 0x1F && SpareOf(1, 0x50) == 0x50);
    for (int e = 0; e < 2; e++)
        for (uint32_t id : SlotIds)
            Check(SlotIdOf(SpareOf(e, id)) == id && SpareOwner(SpareOf(e, id)) == e, "spare ids round trip");

    Check(SpareKey("71:actors\\legs_aviator.igz", 0) == "36:actors\\legs_aviator.igz", "half key, Player 3");
    Check(SpareKey("68:models\\x", 1) == "39:models\\x", "hero key, Player 4");
    Check(SpareKey("77:models\\x", 0).empty(), "not a slot id");
    Check(SpareKey("models\\x", 0).empty() && SpareKey(":x", 0).empty() && SpareKey("7a:x", 0).empty(), "no id");
    for (int e = 0; e < 2; e++)
        for (uint32_t id : SlotIds)
        {
            const std::string key = std::to_string(id) + ":a";
            Check(SpareKey(key, e).size() == key.size(), "a spare key fits where the key was");
        }

    Check(MayJoin(2, 0, 1, -1, -1), "third controller with Players 1 and 2 playing");
    Check(!MayJoin(2, 0, -1, -1, -1), "Player 2's seat free: the game takes it");
    Check(!MayJoin(1, 0, 1, -1, -1), "Player 2's controller");
    Check(!MayJoin(3, 0, 1, 3, -1), "Player 3's controller");
    Check(MayJoin(3, 0, 1, 2, -1), "fourth controller with Player 3 playing");
    Check(ModeTakesFour(ModeStory), "Story mode takes four");
    Check(!ModeTakesFour(8) && !ModeTakesFour(1024) && !ModeTakesFour(2048) && !ModeTakesFour(0),
        "Battle Mode, Swap Zones, lock puzzles and no mode stay two");
    Check(!Settled(10.5, 10.0) && Settled(11.0, 10.0),
        "a figure is claimed once its tags settle (a swapper's second half)");
    Check(FreeExtra(false, false) == 0 && FreeExtra(true, false) == 1 && FreeExtra(false, true) == 0, "free extra");
    Check(FreeExtra(true, true) == -1, "both extra players play");

    const Spot p1{ 100, 200, 50 };
    {
        Spot now[4] = { p1, { 100, 300, 50 }, { 300, 200, 50 }, {} };
        const bool in[4] = { true, true, true, false };
        Check(HeldBy(now, in, 2, { 290, 200, 50 }) == -1, "within the stop: left alone");
        now[2] = { 100 + LeashStop + 30, 200, 60 };
        Check(HeldBy(now, in, 2, { 100 + LeashStop - 10, 200, 50 }) == 0, "Player 3 walking past the stop: held");
        Check(HeldBy(now, in, 0, { 110, 200, 50 }) == 2, "Player 1 walking away from Player 3: held too");
        Check(HeldBy(now, in, 2, { 100 + LeashStop + 50, 200, 50 }) == -1, "coming back is free");
        const Spot two[4] = { { 100, 200, 50 }, { 100 + LeashStop + 30, 200, 50 }, {}, {} };
        const bool onlyTwo[4] = { true, true, false, false };
        Check(HeldBy(two, onlyTwo, 1, { 100 + LeashStop - 10, 200, 50 }) == -1, "Players 1 and 2: the game's tether");
        now[2] = { 100 + LeashWarp + 100, 200, 50 };
        Check(LostFrom(now, in, 2) == 0, "too far from everyone: put by the nearest");
        now[1] = { 100 + LeashWarp + 150, 250, 50 };
        Check(LostFrom(now, in, 2) == -1, "near Player 2: not lost");
        now[2] = { 120, 200, 50 - LeashWarpHeight - 1 };
        now[1] = { 120, 260, 50 };
        Check(LostFrom(now, in, 2) == 0, "fell below everyone: lost");
        Check(!Warped({ 0, 0, 0 }, { 15, 0, 0 }, 1.0 / 30) && !Warped({ 0, 0, 0 }, { 90, 0, 0 }, 0.2),
            "a walk, a hitch: not the game's move");
        Check(Warped({ 0, 0, 0 }, { 300, 0, 0 }, 1.0 / 30), "a warp");
        Flight f;
        const double step = 1.0 / 30;
        Check(!Flying(f, 564, 0, step, 1.0) && !Flying(f, 572, 8, step, 1.03), "walking up a slope: not flying");
        bool jumped = false;
        float z = 572;
        for (const float rise : { 23.f, 21.f, 17.f, 13.f, 10.f, 7.f, 4.f, 1.f, -3.f, -7.f, -11.f, -15.f, -18.f })
            jumped = jumped || Flying(f, z += rise, rise, step, 1.1);
        Check(!jumped, "a jump (some 135 up): not flying");
        Flying(f, z, 0, step, 1.9); // landed
        Check(!Flying(f, z + 120, 120, step, 2.0) && !Flying(f, z + 240, 120, step, 2.03) &&
                  Flying(f, z + 360, 120, step, 2.07),
            "a launch: flying once well above a jump");
        Check(Flying(f, z + 100, -60, step, 2.5) && Flying(f, z, 0.2f, step, 3.0) && !Flying(f, z, 0.1f, step, 3.3),
            "flying until landed a while");
        Check(!Flying(f, z, 0, step, 4.0) && !Flying(f, z + 120, 120, step, 4.03) &&
                  Flying(f, z + 300, 180, step, 4.07) && !Flying(f, z + 300, 0, step, 4.07 + FlightFor),
            "flying ends at last");
        const Spot moved[4] = { { 5000, 200, 50 }, { 5000, 260, 50 }, { 300, 200, 50 }, { 5100, 200, 50 } };
        const bool four[4] = { true, true, true, true }, p1Warped[2] = { true, false }, none[2] = {};
        const Spot before[4] = { { 200, 200, 50 }, { 5000, 260, 50 }, {}, {} };
        Check(FollowWarp(moved, four, p1Warped, before, 2) == 0, "Player 3 left behind by a scene: follows Player 1");
        Check(FollowWarp(moved, four, p1Warped, before, 3) == -1, "Player 4 near them: stays");
        Check(FollowWarp(moved, four, none, before, 2) == -1, "no warp: no follow");
        const Spot oneLeft[4] = { { 5000, 200, 50 }, { 320, 200, 50 }, { 300, 200, 50 }, {} };
        Check(FollowWarp(oneLeft, four, p1Warped, before, 2) == -1, "Player 2 still by Player 3: stays");
        const Spot nudged[4] = { { 300 + LeashStop + 20, 200, 50 }, { 300 + LeashStop + 30, 260, 50 }, { 300, 200, 50 },
            {} };
        const Spot heldAt[4] = { { 300 + LeashStop - 10, 200, 50 }, {}, {}, {} };
        Check(FollowWarp(nudged, four, p1Warped, heldAt, 2) == -1, "a small move by the game past the stop: stays");
        const Spot at = Beside(p1, { 100 + LeashWarp + 100, 200, 50 });
        Check(std::fabs(at.x - (100 + LeashLanding)) < 0.01f && at.y == 200 && at.z > p1.z, "put beside, above");
    }
    Spot at;
    at = Behind(p1, 1.5707964f);
    Check(
        std::fabs(at.x - p1.x) < 0.01f && std::fabs(at.y - (p1.y - LeashLanding)) < 0.01f && at.z == p1.z + ArrivalRise,
        "arrives behind Player 1, above the floor");
    Check(InFrame(p1, { p1.x + LeashWarp - 1, p1.y, p1.z }) && !InFrame(p1, { p1.x + LeashWarp + 1, p1.y, p1.z }) &&
              !InFrame(p1, { p1.x, p1.y, p1.z - LeashWarpHeight - 1 }),
        "the camera counts a hero where the leash leaves it");
    Check(!FellThrough(564, 564) && !FellThrough(564, 564 - FallThroughDepth + 10) && FellThrough(564, 64),
        "landed on the floor, or fell through to the hold");

    {
        std::vector<uint32_t> blue(16 * 16, 0xFFD6BA62u), red(16 * 16, 0xFF000078u), grey(16 * 16, 0xFF808080u);
        Check(RepaintRing(blue, 16, 16) && blue[0] == 0xFF35D62Au && blue[255] == blue[0], "Player 1's ring: green");
        Check(RepaintRing(red, 16, 16) && red[0] == 0xFF00A8C0u, "Player 2's ring: yellow");
        Check(!RepaintRing(grey, 16, 16), "a grey picture is left");
        std::vector<uint32_t> big(32 * 32, 0xFFD6BA62u), mixed(16 * 16, 0xFFD6BA62u);
        mixed[7] = 0xFFFFFFFFu;
        Check(!RepaintRing(big, 32, 32) && !RepaintRing(mixed, 16, 16), "only small pictures of one colour");
    }
    {
        // A ring: a flat band triangle (y 1.27) and a raised number (a box x -1..5, z 40..62, y 5..7, its top only).
        using namespace sfplayers;
        std::vector<uint8_t> vertices;
        auto add = [&](float x, float y, float z) {
            vertices.resize(vertices.size() + RingVertexBytes);
            uint8_t* v = &vertices[vertices.size() - RingVertexBytes];
            PutBig(v, std::bit_cast<uint32_t>(x)), PutBig(v + 4, std::bit_cast<uint32_t>(y));
            PutBig(v + 8, std::bit_cast<uint32_t>(z)), PutBig(v + 20, 0x1FF002FEu);
        };
        add(-50, 1.27f, 0), add(50, 1.27f, 0), add(0, 1.27f, -50);
        add(-1, 7, 40), add(-1, 7, 62), add(5, 7, 62), add(5, 5, 40);
        const std::vector<uint16_t> ring = { 0, 1, 2, 3, 4, 5, 5, 6, 3 };
        std::vector<uint8_t> three = vertices, outline(vertices.begin(), vertices.begin() + 3 * RingVertexBytes);
        std::vector<uint16_t> threeIndices = ring, outlineIndices = { 0, 1, 2 };
        Check(ReshapeRing(0, three, RingVertexBytes, threeIndices), "Player 3's ring reshaped");
        Check(three.size() == (7 + 4 * 20) * RingVertexBytes, "a 3: four blocks of five faces");
        Check(threeIndices.size() == 3 + 4 * 30 && threeIndices[0] == 0 && threeIndices[2] == 2,
            "the band kept, the old number's triangles gone");
        bool inside = true, up = true, copied = true;
        for (size_t v = 7; v < three.size() / RingVertexBytes; v++)
        {
            const uint8_t* p = &three[v * RingVertexBytes];
            const float x = BigFloat(p), y = BigFloat(p + 4), z = BigFloat(p + 8);
            inside =
                inside && std::fabs(x - 2) <= 22 * DigitWidth / 2 + 0.01f && z >= 40 && z <= 62 && y >= 5 && y <= 7;
            copied = copied && p[20] == 0x1F && p[23] == 0xFE;
        }
        for (size_t t = 3; t < threeIndices.size(); t += 3)
        {
            const uint8_t *a = &three[threeIndices[t] * RingVertexBytes],
                          *b = &three[threeIndices[t + 1] * RingVertexBytes],
                          *c = &three[threeIndices[t + 2] * RingVertexBytes];
            const uint32_t normal = uint32_t(a[12]) << 24 | uint32_t(a[13]) << 16 | uint32_t(a[14]) << 8 | a[15];
            if (normal != 511u << 10)
                continue;
            const float ux = BigFloat(b) - BigFloat(a), uz = BigFloat(b + 8) - BigFloat(a + 8),
                        vx = BigFloat(c) - BigFloat(a), vz = BigFloat(c + 8) - BigFloat(a + 8);
            up = up && uz * vx - ux * vz > 0;
        }
        Check(inside, "the 3 in the old number's box");
        Check(up, "its top wound facing up");
        Check(copied, "the rest of each vertex copied");
        std::vector<uint8_t> four = vertices;
        std::vector<uint16_t> fourIndices = ring;
        Check(ReshapeRing(1, four, RingVertexBytes, fourIndices) && four.size() == (7 + 3 * 20) * RingVertexBytes,
            "Player 4's ring: a 4 of three blocks");
        Check(!ReshapeRing(0, outline, RingVertexBytes, outlineIndices), "a flat band is left");
        std::vector<uint8_t> lined;
        std::swap(lined, vertices);
        add(-50, -0.39f, 0), add(50, -0.39f, 0), add(0, 1.27f, -50), add(10, 1.27f, -50);
        std::swap(lined, vertices);
        std::vector<uint16_t> linedIndices = { 0, 1, 2, 2, 3, 0 };
        Check(!ReshapeRing(0, lined, RingVertexBytes, linedIndices), "the outline, partly higher, is left");
        Check(!ReshapeRing(2, three, RingVertexBytes, threeIndices), "only places 0 and 1");
        Check(!ReshapeRing(0, vertices, 28, threeIndices), "another vertex layout is left");
    }
    {
        Check(SetsEveryPlayer(0x38800002u) == 1, "li r4,2: every player");
        Check(SetsEveryPlayer(0x38800001u) == 0, "li r4,1: one player");
        Check(SetsEveryPlayer(0x7FA4EB78u) == 0, "mr r4,r29: a hero's number");
        Check(SetsEveryPlayer(0x809D0408u) == 0, "lwz r4,1032(r29): a hero's number");
        Check(SetsEveryPlayer(0x38A00001u) == -1, "li r5,1 leaves r4");
        Check(SetsEveryPlayer(0x4BFFF001u) == 0, "a call before: unknown, a variable");
    }
    if (g_failures == 0)
        std::printf("SFPlayersTest: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
