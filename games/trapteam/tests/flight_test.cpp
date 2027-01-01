// The flight's pull at 30 and 60 frames a second (flight.h): no disc, translated code or window.
#include "flight.h"
#include <cmath>
#include <cstdio>

namespace
{
    // The speed after one second of the game's pull, a fixed step a frame.
    float SpeedAfterOneSecond(int fps)
    {
        float speed = 0;
        for (int frame = 0; frame < fps; frame++)
            speed += 3.0f * trapteam::FlightPullShare(1.0f / float(fps));
        return speed;
    }
}

int main()
{
    int failures = 0;
    const auto Check = [&](bool condition, const char* text) {
        if (!condition)
        {
            fprintf(stderr, "FAIL: %s\n", text);
            ++failures;
        }
    };
    const float console = SpeedAfterOneSecond(30);
    Check(std::abs(console - 90.0f) < 0.01f, "30 FPS keeps the game's pull");
    Check(std::abs(SpeedAfterOneSecond(60) - console) < 0.01f, "60 FPS pulls as hard as 30 over a second");
    Check(trapteam::FlightPullShare(0.1f) == 1.0f, "a slow frame never pulls harder than the game's step");
    Check(trapteam::FlightPullShare(0.0f) == 0.0f, "no game time, no pull");
    return failures == 0 ? 0 : 1;
}
