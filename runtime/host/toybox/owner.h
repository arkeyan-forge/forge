#pragma once

// Who drives the open Toy Box, wheel or F3 menu when two to four players share the screen (docs/runtime/host/toybox_ux.md,
// "Two players"): the player who opened it, until it closes, with their own pad and, when the keyboard is theirs, their
// keys and mouse. The others keep playing. When it opened by itself (a real toy's question), the keyboard and the
// first gamepad drive it, as with one player; when the game asked a player for a figure, that player, if they have a
// pad or the keyboard. No SDL: ArkeyanToyboxOwnerTest.
namespace toybox
{
    struct Owner
    {
        int keyboard = 0; // the player the keyboard and the mouse are
        int firstPad = 0; // the player of the first gamepad
        int player = -1;   // who opened it, -1: it opened by itself
        bool pads[4] = {}; // the player has a gamepad (Players 3 and 4 always their own)
        // The game's player (0 to 3) each user plays: a game may make Player 1 of the pad that started it
        // (game::Adapter::PlayerOfUser). Everything else here is a user; only the seats are the game's players.
        int plays[4] = { 0, 1, 2, 3 };

        int PlayerOf(int user) const { return user >= 0 && user <= 3 ? plays[user] : -1; }
        // The user who plays the game's player, -1: none.
        int UserOf(int gamePlayer) const
        {
            for (int user = 0; user < 4; user++)
                if (plays[user] == gamePlayer)
                    return user;
            return -1;
        }

        bool PadDrives(int user, bool open) const { return open && (player >= 0 ? player == user : user == firstPad); }
        bool KeysDrive(bool open) const { return open && (player < 0 || player == keyboard); }
        // The game asked player `asked` (0 to 3) for a figure and the Toy Box opened on their seat. Online, a session's
        // players are on other machines: as when it opens by itself.
        int ForPrompt(int asked, bool online) const
        {
            const int user = UserOf(asked);
            return !online && user >= 0 && (pads[user] || user == keyboard) ? user : -1;
        }
        // May the player who opened it change the figure on a seat of `seatPlayer` (1 to 4, 0: a shared seat)? Not
        // another player's while that player has a pad or the keyboard: they are playing it. With one player, or when
        // it opened by itself, every seat.
        bool MayChange(int seatPlayer) const
        {
            const int other = UserOf(seatPlayer - 1);
            return player < 0 || other < 0 || other == player || !(pads[other] || other == keyboard);
        }
        // Every frame: the players' devices. A player whose pad went away (unplugged; the other pad may now be the
        // first) no longer drives what they opened: the keyboard and the first gamepad take it, as when it opened by
        // itself.
        void Devices(int keyboardUser, int firstPadUser, bool pad0, bool pad1, bool pad2 = false, bool pad3 = false)
        {
            const bool now[4] = { pad0, pad1, pad2, pad3 };
            keyboard = keyboardUser;
            firstPad = firstPadUser;
            if (player >= 0 && player <= 3 && pads[player] && !now[player] && player != keyboard)
                player = -1;
            for (int i = 0; i < 4; i++)
                pads[i] = now[i];
        }
    };
}
