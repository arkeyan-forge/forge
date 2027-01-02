// A jump's height and time at 30 and 60 FPS, and what must stay as it is (jump.h): no disc or translated code.
#include "jump.h"
#include <cmath>
#include <cstdio>

namespace
{
    int failures = 0;
    void Check(bool condition, const char* text)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL: %s\n", text);
            ++failures;
        }
    }

    struct Jump
    {
        float top = 0, seconds = 0;
    };

    // The script's updates of a jump (feet, seconds): the first moves at the full speed, the others take the gravity off
    // before they move.
    Jump Run(float fps)
    {
        constexpr float Gravity = 190.0f;
        const float dt = 1.0f / fps, step = dt * 1.02f;
        trapteam::JumpGravity jump;
        Jump run;
        float height = 0, speed = 60;
        for (bool first = true; first || height > 0; first = false)
        {
            jump.Start(1, step);
            if (!first)
                jump.InAir(speed);
            const float gravity = jump.Gravity(Gravity * step);
            if (!first)
                speed -= gravity;
            height += speed * dt;
            run.seconds += dt;
            run.top = std::fmax(run.top, height);
        }
        return run;
    }
}

int main()
{
    const Jump at30 = Run(30), at60 = Run(60);
    Check(std::fabs(at60.top - at30.top) < 0.1f, "a jump is as high at 60 as at 30");
    Check(std::fabs(at60.seconds - at30.seconds) < 0.02f, "a jump lasts as long at 60 as at 30");

    trapteam::JumpGravity jump;
    constexpr float Console = trapteam::JumpGravity::ConsoleStep, Half = Console / 2;
    const auto ground = [&](uint32_t mover) { jump.Start(mover, Half); };
    // An update in the air at this speed: the gravity it takes off, of 4.
    const auto air = [&](uint32_t mover, float speed, float step = Console / 2) {
        jump.Start(mover, step);
        jump.InAir(speed);
        return jump.Gravity(4.0f);
    };
    ground(1);
    Check(air(1, 60, Console) == 4.0f && air(1, 56, Console) == 4.0f, "30 FPS: every step is the script's own");
    ground(1);
    Check(jump.Gravity(4.0f) == 4.0f, "the gravity set by the step that starts a jump is left alone");
    ground(2);
    Check(air(1, 60) == 2.0f && air(2, 60) == 2.0f, "two characters jump in the same frame");
    Check(air(1, 58) == 4.0f && air(2, 58) == 4.0f, "one step only");
    Check(air(1, 90) == 4.0f, "a launch or a second jump in the air is left alone");
    Check(air(1, -40) == 4.0f, "the way down is left alone");
    ground(1);
    Check(air(1, 0) == 4.0f && air(1, -4) == 4.0f, "a fall off a ledge is left alone");
    ground(1);
    Check(air(1, 60) == 2.0f, "a jump after a fall");
    ground(1);
    Check(air(1, 60, Console * 1.5f) == 4.0f, "a slow frame is left alone");
    ground(1);
    jump.Start(1, Half);
    jump.InAir(60);
    Check(jump.Gravity(0.0f) == 0.0f, "no gravity stays none");
    for (uint32_t mover = 100; mover < 300; ++mover)
        air(mover, -1);
    ground(1);
    Check(air(1, 60) == 2.0f && air(1, 58) == 4.0f, "movers gone in the air do not block the next jumps");

    if (failures == 0)
        printf("OK: Trap Team's jumps\n");
    return failures == 0 ? 0 : 1;
}
