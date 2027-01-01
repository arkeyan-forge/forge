#pragma once

// Which player a user's pad and a portal slot's figure play in Spyro's Adventure (docs/engines/lux/players.md, "Pads"):
// record i of the game's pad records is Player i+1's, and the game swaps the pad that started it, or that joins, into
// its player's record.
#include <cstdint>
#include <utility>

namespace ssaplayers
{
    // The player (0 to 3) of a user, `users` the user each pad record reads. While Player 3 or 4 joins (`joining`: 2 or
    // 3, else 0) their pad has Player 2's record and Player 2's pad is on `joinRecord`, where theirs was: the answer is
    // the one the end of the join gives (RestorePlayer2, extra_players.cpp).
    inline int PlayerOfRecords(const uint32_t (&users)[4], uint32_t user, int joining, int joinRecord)
    {
        uint32_t of[4] = { users[0], users[1], users[2], users[3] };
        if (joining != 0)
        {
            std::swap(of[1], of[joinRecord]);
            std::swap(of[joinRecord], of[joining]);
        }
        for (int player = 0; player < 4; player++)
            if (of[player] == user)
                return player;
        return int(user);
    }

    // The figures on the portal as the game has them (docs/engines/lux/players.md, "Which figure is whose"). It reads
    // at most four, each into one of its own slots; Players 1 and 2's are the two it read first, whatever their slots.
    struct Figures
    {
        int portalSlot[4] = { -1, -1, -1, -1 }; // the portal's slot of the figure in each of the game's, -1: none
        int place[2] = { -1, -1 }; // the game's slot each of its two places holds, -1: none
        uint32_t player[2] = { 0, 1 }; // the player of each place
        int extra[2] = { -1, -1 }; // the game's slots of Players 3 and 4's figures (extra_players.cpp)
    };
    // The player (0 to 3) of the figure on the portal's slot, -1: nobody's.
    inline int PlayerOfFigure(const Figures& figures, int portalSlot)
    {
        for (int i = 0; i < 4; i++)
        {
            if (portalSlot < 0 || figures.portalSlot[i] != portalSlot)
                continue;
            for (int k = 0; k < 2; k++)
            {
                if (figures.extra[k] == i)
                    return 2 + k;
                if (figures.place[k] == i)
                    return figures.player[k] < 2 ? int(figures.player[k]) : -1;
            }
        }
        return -1;
    }

    // The same from the game's memory (game::Adapter::PlayerOfUser and PlayerOfSlot; extra_players.cpp).
    int PlayerOfUser(int user);
    int PlayerOfSlot(int slot);
}
