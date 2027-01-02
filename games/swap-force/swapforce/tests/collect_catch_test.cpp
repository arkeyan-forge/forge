// A pickup's catch range (games/swap-force/swapforce/collect_catch.h, issue #221): a pickup the player passes near at speed is
// collected at 60 fps as it is at 30.
#include "collect_catch.h"
#include <cmath>
#include <cstdio>

static int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x), failures++))

// The game's pickup at the origin and a player running along x at `runSpeed`, `miss` units to its side: the pickup starts
// flying within `attractRadius` and is collected when a frame's step leaves it within `collectRadius` (+ the extra
// range when `fixed`). `held`: a pickup moved along its own path (a Speed Zone medal), put back on it every frame.
static bool Collected(float dt, bool fixed, float runSpeed, float miss, bool held)
{
    const float attractRadius = 125.0f, collectRadius = 10.0f, acceleration = 1200.0f;
    float px = -400.0f, mx = 0.0f, my = 0.0f, speed = 350.0f;
    bool attracting = false;
    for (int frame = 0; frame < int(3.0f / dt); ++frame)
    {
        px += runSpeed * dt;
        if (held)
            mx = my = 0.0f;
        const float dx = mx - px, dy = my - miss, distance = std::sqrt(dx * dx + dy * dy);
        if (!attracting)
        {
            attracting = distance <= attractRadius;
            continue;
        }
        const float left = std::fmax(distance - speed * dt, 0.0f);
        const float reach = collectRadius + (fixed ? collectcatch::ExtraRange(speed, dt) : 0.0f);
        speed += acceleration * dt;
        if (left <= reach)
            return true;
        mx = px + dx / distance * left;
        my = miss + dy / distance * left;
    }
    return false;
}

int main()
{
    // A medal on its path, passed 18 units to its side at 1000 units a second, and a free pickup passed 6 units away at
    // 2500: caught at 30, missed at 60 by the game alone.
    CHECK(Collected(1.0f / 30.0f, false, 1000.0f, 18.0f, true));
    CHECK(!Collected(1.0f / 60.0f, false, 1000.0f, 18.0f, true));
    CHECK(Collected(1.0f / 30.0f, false, 2500.0f, 6.0f, false));
    CHECK(!Collected(1.0f / 60.0f, false, 2500.0f, 6.0f, false));
    // With the extra range both are caught at 60 and 144 too, and 30 is unchanged.
    CHECK(Collected(1.0f / 60.0f, true, 1000.0f, 18.0f, true));
    CHECK(Collected(1.0f / 144.0f, true, 1000.0f, 18.0f, true));
    CHECK(Collected(1.0f / 60.0f, true, 2500.0f, 6.0f, false));
    CHECK(collectcatch::ExtraRange(350.0f, 1.0f / 30.0f) == 0.0f);
    // Passed 36 units away, a held pickup is missed at 30: the extra range does not catch it at 60 either.
    CHECK(!Collected(1.0f / 30.0f, false, 1000.0f, 36.0f, true));
    CHECK(!Collected(1.0f / 60.0f, true, 1000.0f, 36.0f, true));
    // A pause (dt 0), a long frame or no speed gives no extra range.
    CHECK(collectcatch::ExtraRange(350.0f, 0.0f) == 0.0f);
    CHECK(collectcatch::ExtraRange(350.0f, 0.1f) == 0.0f);
    CHECK(collectcatch::ExtraRange(0.0f, 1.0f / 60.0f) == 0.0f);
    CHECK(std::fabs(collectcatch::ExtraRange(600.0f, 1.0f / 60.0f) - 10.0f) < 1e-4f);
    if (failures == 0)
        printf("collect catch: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
