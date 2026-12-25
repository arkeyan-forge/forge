#pragma once

// The samples the game reads, made from a pad's state in the Xbox layout (host/input.h). The buttons go by position:
// the bottom one is the console's B, the right one its A.
#include "host/input.h"
#include <cstdint>

namespace wiiu::input
{
    constexpr uint32_t VpadStatusSize = 0xAC, KpadStatusSize = 0xF0;
    constexpr uint32_t ProController = 31; // WPADProbe's type, KPADStatus's too

    struct Touch
    {
        bool down = false;
        uint16_t x = 0, y = 0; // in 1280x720, from the top left
    };

    uint32_t VpadButtons(const GamepadState& state);
    uint32_t ProButtons(const GamepadState& state);

    // A stick without its dead zone, -1 to 1: the console's libraries give it so, and the game adds none.
    struct Stick
    {
        float x = 0, y = 0;
    };
    Stick StickOf(int16_t x, int16_t y);

    // Fills one VPADStatus or KPADStatus (extension 31) at the guest address `status`; `held` is the hold of the
    // sample before, for the buttons pressed and released since.
    void WriteVpad(uint32_t status, const GamepadState& state, const Touch& touch, uint32_t& held);
    void WritePro(uint32_t status, const GamepadState& state, uint32_t& held);
}
