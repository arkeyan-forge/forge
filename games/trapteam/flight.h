#pragma once
#include <algorithm>
#include <cstdint>

namespace trapteam
{
    // The share of the flight's pull for a frame of `seconds` of game time: the game adds the whole pull to the speed
    // every frame, tuned for 30 frames a second.
    constexpr float FlightPullShare(float seconds) { return std::clamp(seconds * 30.0f, 0.0f, 1.0f); }

    // Before a script 'use macro' (its op): the flight's pull cut to the frame's share (flight.cpp).
    void ScaleFlightPull(uint32_t op);
}
