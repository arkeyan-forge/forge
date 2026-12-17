#pragma once

// Spyro's Adventure: whether Player 3 or 4 is too far from the others, by the game's own test for Players 1 and 2
// (extra_players.cpp, the co-op pull). No game data.
#include <cmath>

namespace ssapull
{
    struct Place
    {
        bool in = false; // a player in play the game may pull or pull towards
        float x = 0, y = 0, z = 0; // z: up
    };

    // The nearest other player in play to `player` (across, x and y), -1 when there is none; `distance` and `height` its
    // distance across and above or below.
    inline int Nearest(const Place (&places)[4], int player, float& distance, float& height)
    {
        int nearest = -1;
        for (int q = 0; q < 4; q++)
        {
            if (q == player || !places[q].in)
                continue;
            const float dx = places[q].x - places[player].x, dy = places[q].y - places[player].y;
            const float across = std::sqrt(dx * dx + dy * dy);
            if (nearest < 0 || across < distance)
            {
                nearest = q;
                distance = across;
                height = std::fabs(places[q].z - places[player].z);
            }
        }
        return nearest;
    }

    // Whether `player` (in play) is too far from the nearest other player: farther than `reach` across or `drop` above
    // or below. False with no other player.
    inline bool TooFar(const Place (&places)[4], int player, float reach, float drop)
    {
        float distance = 0, height = 0;
        return places[player].in && Nearest(places, player, distance, height) >= 0 &&
               (distance > reach || height > drop);
    }
}
