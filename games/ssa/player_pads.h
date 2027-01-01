#pragma once

// Which player a user's pad plays in Spyro's Adventure (docs/engines/lux/players.md, "Pads"): record i of the game's pad
// records is Player i+1's, and the game swaps the pad that started it, or that joins, into its player's record.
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

    // The same from the game's memory (game::Adapter::PlayerOfUser; extra_players.cpp).
    int PlayerOfUser(int user);
}
