#pragma once

#include "host/input.h"
#include <string_view>

// Which player the keyboard and the mouse drive ([input] keyboard_player, docs/runtime/xbox360/input.md, "Two players").
namespace playerdevices
{
    // What one user (0: Player 1, 1: Player 2) reads each frame.
    struct Seat
    {
        bool keyboard = false; // the keyboard and the mouse's held actions
        int pad = -1; // 0: the first gamepad opened, 1: the second one, -1: none
        bool alwaysConnected = false; // the title sees this controller even with no gamepad
    };

    // The players the keyboard and the first two gamepads drive; Players 3 and 4 take the third and fourth gamepads.
    constexpr int SeatedUsers = 2;

    struct Seats
    {
        Seat user[SeatedUsers];
    };

    // `keyboardPlayer`: "shared" (the keyboard, the mouse and the first gamepad are Player 1, a second gamepad Player 2),
    // "player1" (the keyboard and the mouse are Player 1, the first gamepad Player 2) or "player2" (the first gamepad is
    // Player 1, the keyboard and the mouse Player 2). `keyboard`, `gamepad`: what [input] device leaves on; a split needs
    // both. Online play sends one local player only, so it shares.
    Seats Assign(std::string_view keyboardPlayer, bool keyboard, bool gamepad, bool online);

    // Whether the keyboard has a player of its own.
    bool Split(const Seats& seats);
}
