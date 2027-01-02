#pragma once

#include <cmath>

// Levelling a Skylander in flight (games/giants/giants/flight_level.cpp).
namespace giants
{
    // The game's own limit for turning an actor with the ground (sub_82254D58): 2.0944 radians a second.
    constexpr float TiltDegreesPerSecond = 120.0f;

    struct Lean
    {
        float pitch, roll; // degrees
    };

    // The lean after `seconds` more of flight: both angles shrink together, so the heading, a third angle, is untouched.
    // Only operations IEEE 754 rounds exactly: the two sides of an online game get the same bits.
    inline Lean LevelStep(Lean lean, float seconds)
    {
        const float angle = std::sqrt(lean.pitch * lean.pitch + lean.roll * lean.roll);
        const float step = TiltDegreesPerSecond * seconds;
        if (!(angle > 0.0f && step > 0.0f))
            return lean;
        const float left = angle > step ? (angle - step) / angle : 0.0f;
        return { lean.pitch * left, lean.roll * left };
    }
}
