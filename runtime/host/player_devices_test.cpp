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
    using playerdevices::Joiner;
    using playerdevices::Separated;

    // Automatic: Player 1 has the keyboard and the first pad, Players 2 to 4 the next pads.
    const auto automatic = playerdevices::Automatic();
    CHECK(Same(automatic.user[0], true, 0, true) && Same(automatic.user[1], false, 1, false));
    CHECK(Same(automatic.user[2], false, 2, false) && Same(automatic.user[3], false, 3, false));

    CHECK(Separated("separated", "shared", false));
    CHECK(!Separated("auto", "shared", false) && !Separated("keyboard", "", false) && !Separated("gamepad", "", false));
    // The former two-player entries read as separated.
    CHECK(Separated("auto", "player1", false) && Separated("auto", "player2", false));
    CHECK(!Separated("keyboard", "player2", false));
    // Online, one local player.
    CHECK(!Separated("separated", "shared", true) && !Separated("auto", "player2", true));

    // Separated: nobody pressed yet, Player 1 is connected and reads nothing.
    Joiner joiner;
    const uint32_t padA = 7, padB = 9;
    uint32_t pads[MaxUsers] = { padA, padB };
    auto seats = joiner.Assigned(pads);
    CHECK(Same(seats.user[0], false, -1, true) && Same(seats.user[1], false, -1, false));
    CHECK(Same(seats.user[3], false, -1, false));
    CHECK(joiner.SeatOrNext(Joiner::Keyboard) == 0 && joiner.SeatOrNext(padA) == 0);

    // The second pad pressed first is Player 1, then the keyboard Player 2; pressing again changes nothing.
    CHECK(joiner.Press(padB) == 0);
    CHECK(joiner.SeatOrNext(Joiner::Keyboard) == 1);
    CHECK(joiner.Press(Joiner::Keyboard) == 1);
    CHECK(joiner.Press(padB) == 0 && joiner.Press(Joiner::Keyboard) == 1);
    seats = joiner.Assigned(pads);
    CHECK(Same(seats.user[0], false, 1, true) && Same(seats.user[1], true, -1, true));

    // Players 3 and 4 the next devices; every seat taken: a fifth does not join.
    const uint32_t padC = 11, padD = 12, padE = 13;
    CHECK(joiner.Press(padD) == 2 && joiner.Press(padC) == 3);
    pads[2] = padC, pads[3] = padD;
    seats = joiner.Assigned(pads);
    CHECK(Same(seats.user[2], false, 3, true) && Same(seats.user[3], false, 2, true));
    CHECK(joiner.Press(padE) == -1 && joiner.SeatOf(padE) == -1 && joiner.SeatOrNext(padE) == 0);
    joiner.Remove(padC), joiner.Remove(padD);
    pads[2] = pads[3] = Joiner::None;
    CHECK(joiner.Press(padA) == 2);
    joiner.Remove(padA);

    // Player 1's pad unplugged: its seat frees (the first pad opened shifts to slot 0), the next press takes it.
    joiner.Remove(padB);
    pads[0] = padA, pads[1] = Joiner::None;
    seats = joiner.Assigned(pads);
    CHECK(Same(seats.user[0], false, -1, true) && Same(seats.user[1], true, -1, true));
    CHECK(joiner.Press(padA) == 0);
    seats = joiner.Assigned(pads);
    CHECK(Same(seats.user[0], false, 0, true) && Same(seats.user[1], true, -1, true));

    // A pad that joined but is not open (gone) gives no pad index.
    pads[0] = Joiner::None;
    CHECK(joiner.Assigned(pads).user[0].pad == -1);

    if (g_failures != 0)
        return EXIT_FAILURE;
    std::puts("player devices: ok");
    return EXIT_SUCCESS;
}
