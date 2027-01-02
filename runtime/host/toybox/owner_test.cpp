// Checks who drives the open Toy Box, wheel or F3 menu when two players share the screen (host/toybox/owner.h): the
// player who opened it, with their own pad (and keys, when the keyboard is theirs), while the other player keeps
// playing; when it opened by itself, the keyboard and the first gamepad, as with one player. usage:
// ArkeyanToyboxOwnerTest
#include "host/toybox/owner.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace
{
    int g_checks = 0, g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int main()
{
    using toybox::Owner;

    // Closed: nobody drives it, whoever opened it last.
    for (int player : { -1, 0, 1 })
    {
        const Owner closed{ 0, 0, player };
        CHECK(!closed.PadDrives(0, false) && !closed.PadDrives(1, false) && !closed.KeysDrive(false));
    }

    // Two gamepads, the keyboard with Player 1 (the default).
    Owner shared{ 0, 0, 1 };
    CHECK(shared.PadDrives(1, true)); // Player 2 opened it with their pad: theirs alone
    CHECK(!shared.PadDrives(0, true)); // Player 1's pad plays on
    CHECK(!shared.KeysDrive(true)); // and so do Player 1's keys and mouse
    shared.player = 0;
    CHECK(shared.PadDrives(0, true) && shared.KeysDrive(true) && !shared.PadDrives(1, true));
    shared.player = -1; // it opened by itself (a real toy's question): as with one player
    CHECK(shared.PadDrives(0, true) && shared.KeysDrive(true) && !shared.PadDrives(1, true));

    // The keyboard as Player 2, the first gamepad Player 1's.
    Owner split{ 1, 0, 0 };
    CHECK(split.PadDrives(0, true) && !split.KeysDrive(true)); // the pad opened it: the keyboard player plays on
    CHECK(!split.PadDrives(1, true));
    split.player = 1;
    CHECK(split.KeysDrive(true) && !split.PadDrives(0, true)); // the keys opened it: the pad player plays on
    split.player = -1;
    CHECK(split.KeysDrive(true) && split.PadDrives(0, true));

    // The game asks a player for a figure: theirs when they have a pad or the keyboard, else as when it opens by
    // itself.
    Owner prompt{ 0, 0 };
    prompt.pads[0] = true;
    CHECK(prompt.ForPrompt(0, false) == 0);
    CHECK(prompt.ForPrompt(1, false) == -1); // no second gamepad: Player 1's pad and keys answer for Player 2
    prompt.pads[1] = true;
    CHECK(prompt.ForPrompt(1, false) == 1);
    CHECK(prompt.ForPrompt(1, true) == -1 && prompt.ForPrompt(0, true) == -1); // online
    CHECK(prompt.ForPrompt(-1, false) == -1 && prompt.ForPrompt(2, false) == -1 && prompt.ForPrompt(4, false) == -1);
    Owner keys{ 1, 0 }; // the keyboard as Player 2, no second gamepad
    keys.pads[0] = true;
    CHECK(keys.ForPrompt(1, false) == 1);

    // Player 1's pad unplugged while Player 2 has it open: Player 2's pad is now the first one, and drives it.
    Owner unplugged;
    unplugged.Devices(0, 0, true, true);
    unplugged.player = 1;
    unplugged.Devices(0, 0, true, false);
    CHECK(unplugged.player == -1 && unplugged.PadDrives(0, true) && unplugged.KeysDrive(true));
    // A player with no pad of their own yet (a test script's presses) keeps it.
    Owner scripted;
    scripted.Devices(0, 0, false, false);
    scripted.player = 1;
    scripted.Devices(0, 0, false, false);
    CHECK(scripted.PadDrives(1, true) && !scripted.PadDrives(0, true));
    // The keyboard's player keeps theirs without a pad.
    Owner split2;
    split2.Devices(1, 0, true, true);
    split2.player = 1;
    split2.Devices(1, 0, true, false);
    CHECK(split2.player == 1 && split2.KeysDrive(true));

    // The keyboard as Player 1, the first gamepad Player 2's.
    Owner swapped{ 0, 1, 1 };
    CHECK(swapped.PadDrives(1, true) && !swapped.KeysDrive(true) && !swapped.PadDrives(0, true));
    swapped.player = -1;
    CHECK(swapped.PadDrives(1, true) && swapped.KeysDrive(true) && !swapped.PadDrives(0, true));

    // Four players: Player 3 opens it with their pad and drives it alone; asked for a figure, they answer with it.
    Owner four;
    four.Devices(0, 0, true, true, true, true);
    four.player = 2;
    CHECK(four.PadDrives(2, true) && !four.PadDrives(0, true) && !four.PadDrives(1, true) && !four.PadDrives(3, true));
    CHECK(!four.KeysDrive(true));
    CHECK(four.ForPrompt(2, false) == 2 && four.ForPrompt(3, false) == 3);
    four.Devices(0, 0, true, true, false, true); // Player 3's pad unplugged: the keyboard and the first gamepad take it
    CHECK(four.player == -1 && four.PadDrives(0, true) && four.ForPrompt(2, false) == -1);

    // Player 2 drives it: Player 1's seat is theirs while Player 1 has a pad or the keyboard.
    Owner seats;
    seats.Devices(0, 0, true, true);
    seats.player = 1;
    CHECK(!seats.MayChange(1) && seats.MayChange(2) && seats.MayChange(0)); // 0: a shared seat (trap, magic item)
    seats.player = 0;
    CHECK(seats.MayChange(1) && !seats.MayChange(2));
    seats.player = -1; // opened by itself: any seat
    CHECK(seats.MayChange(1) && seats.MayChange(2));
    Owner alone; // one player, one pad: Player 2's seat is free to set up
    alone.Devices(0, 0, true, false);
    alone.player = 0;
    CHECK(alone.MayChange(1) && alone.MayChange(2) && alone.MayChange(3));
    Owner keyboardP2{ 1, 0, 0 }; // Player 1 on the pad, the keyboard as Player 2
    keyboardP2.pads[0] = true;
    CHECK(!keyboardP2.MayChange(2) && keyboardP2.MayChange(1));

    // The second gamepad started the game: user 1 plays Player 1 and user 0 Player 2.
    Owner crossed;
    crossed.Devices(0, 0, true, true);
    crossed.plays[0] = 1;
    crossed.plays[1] = 0;
    CHECK(
        crossed.PlayerOf(1) == 0 && crossed.PlayerOf(0) == 1 && crossed.PlayerOf(2) == 2 && crossed.PlayerOf(-1) == -1);
    crossed.player = 1;
    CHECK(crossed.PadDrives(1, true) && !crossed.PadDrives(0, true)); // the pads stay the users'
    CHECK(crossed.MayChange(1) && !crossed.MayChange(2) && crossed.MayChange(0));
    crossed.player = 0;
    CHECK(!crossed.MayChange(1) && crossed.MayChange(2));
    CHECK(crossed.ForPrompt(0, false) == 1 && crossed.ForPrompt(1, false) == 0);
    CHECK(crossed.ForPrompt(0, true) == -1 && crossed.ForPrompt(4, false) == -1);
    crossed.pads[1] = false; // Player 1's pad is gone: their seat is free
    CHECK(crossed.MayChange(1) && crossed.ForPrompt(0, false) == -1);

    if (g_failures != 0)
    {
        fprintf(stderr, "toybox owner: %d of %d checks failed\n", g_failures, g_checks);
        return EXIT_FAILURE;
    }
    std::printf("toybox owner: ok (%d checks)\n", g_checks);
    return EXIT_SUCCESS;
}
