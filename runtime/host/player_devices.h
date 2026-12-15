#pragma once

#include "host/input.h"
#include <cstdint>
#include <string_view>

// Which player each device drives ([input] device, docs/runtime/xbox360/input.md, "Two players").
namespace playerdevices
{
    // What one user (0: Player 1 to 3: Player 4) reads each frame.
    struct Seat
    {
        bool keyboard = false; // the keyboard and the mouse's held actions
        int pad = -1; // the index of the gamepad opened (0: the first one), -1: none
        bool alwaysConnected = false; // the title sees this controller even with no gamepad
    };

    // The players the Toy Box, the touch buttons and the menu pointer know; Players 3 and 4 only play.
    constexpr int SeatedUsers = 2;

    struct Seats
    {
        Seat user[MaxUsers];
    };

    // Whether each device is a controller of its own: [input] device "separated", or the former two-player entries
    // ("auto" with keyboard_player "player1" or "player2"). Online play sends one local player: never.
    bool Separated(std::string_view device, std::string_view keyboardPlayer, bool online);

    // Automatic: Player 1 the keyboard, the mouse and the first gamepad, Players 2 to 4 the next gamepads.
    Seats Automatic();

    // Separated: a device takes the first free seat on its first press, and leaves it when unplugged.
    class Joiner
    {
    public:
        static constexpr uint32_t None = 0, Keyboard = UINT32_MAX; // else a gamepad's SDL id
        // The device's seat; it takes the first free one if it has none (-1: all taken).
        int Press(uint32_t device);
        void Remove(uint32_t device);
        int SeatOf(uint32_t device) const;
        // Where `device` is, else where it would join (Player 1 when every seat is taken).
        int SeatOrNext(uint32_t device) const;
        // The seats; `pads`: the ids of the gamepads opened, by index (None: not open).
        Seats Assigned(const uint32_t (&pads)[MaxUsers]) const;

    private:
        uint32_t m_seat[MaxUsers] = {};
    };
}
