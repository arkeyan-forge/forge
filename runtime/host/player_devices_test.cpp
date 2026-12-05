#include "host/player_devices.h"

#include <cstdio>
#include <cstdlib>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                                       \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

    bool Same(const playerdevices::Seat& seat, bool keyboard, int pad, bool alwaysConnected)
    {
        return seat.keyboard == keyboard && seat.pad == pad && seat.alwaysConnected == alwaysConnected;
    }
}

int main()
{
    using playerdevices::Assign;
    using playerdevices::Split;

    // Shared (the default): Player 1 has the keyboard and the first pad, Player 2 only a second pad.
    auto seats = Assign("shared", true, true, false);
    CHECK(!Split(seats));
    CHECK(Same(seats.user[0], true, 0, true) && Same(seats.user[1], false, 1, false));

    // The keyboard as Player 2: one gamepad is enough for two players.
    seats = Assign("player2", true, true, false);
    CHECK(Split(seats));
    CHECK(Same(seats.user[0], false, 0, true) && Same(seats.user[1], true, -1, true));

    // The keyboard as Player 1: the first gamepad is Player 2's.
    seats = Assign("player1", true, true, false);
    CHECK(Split(seats));
    CHECK(Same(seats.user[0], true, -1, true) && Same(seats.user[1], false, 0, false));

    // A split needs both devices: [input] device keyboard or gamepad shares.
    for (const char* value : { "player1", "player2" })
    {
        CHECK(!Split(Assign(value, true, false, false)));
        CHECK(Same(Assign(value, true, false, false).user[0], true, 0, true));
        CHECK(Same(Assign(value, false, true, false).user[0], false, 0, true));
        // Online, one local player: shared.
        CHECK(!Split(Assign(value, true, true, true)));
    }
    CHECK(Same(Assign("shared", true, false, false).user[0], true, 0, true));

    // Anything else reads as shared.
    CHECK(!Split(Assign("", true, true, false)) && !Split(Assign("bad", true, true, false)));

    if (g_failures != 0)
        return EXIT_FAILURE;
    std::puts("player devices: ok");
    return EXIT_SUCCESS;
}
