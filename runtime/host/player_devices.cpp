#include "host/player_devices.h"

namespace playerdevices
{
    Seats Assign(std::string_view keyboardPlayer, bool keyboard, bool gamepad, bool online)
    {
        Seats seats;
        const bool split = keyboard && gamepad && !online;
        if (split && keyboardPlayer == "player1")
        {
            seats.user[0] = { true, -1, true };
            seats.user[1] = { false, 0, false };
        }
        else if (split && keyboardPlayer == "player2")
        {
            seats.user[0] = { false, 0, true };
            seats.user[1] = { true, -1, true };
        }
        else
        {
            seats.user[0] = { keyboard, 0, true };
            seats.user[1] = { false, 1, false };
        }
        return seats;
    }

    bool Split(const Seats& seats)
    {
        for (const Seat& seat : seats.user)
            if (seat.keyboard && seat.pad >= 0)
                return false;
        return seats.user[0].keyboard || seats.user[1].keyboard;
    }
}
