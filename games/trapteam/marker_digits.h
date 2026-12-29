#pragma once

// Players 3 and 4's marker numbers. The game's marker picture holds the parts of both players' markers, the number 1
// and the number 2 among them, white; Player 3's marker is Player 1's and Player 4's Player 2's (extra_players.cpp), so
// their draws get a copy of that picture with a 3 and a 4 in place of the 1 and the 2 (d3d/place_swap.h). Plain C++,
// checked by TTPlayersTest; no game data: the picture is read from the game's memory.
#include <cstdint>
#include <optional>
#include <vector>

namespace trapteam::markers
{
    struct Box
    {
        uint32_t x = 0, y = 0, width = 0, height = 0;
    };

    // The two numbers in a picture (RGBA8, R in the low byte): its two biggest white shapes (alpha and each channel
    // past 200 of 255), left one first. None when the picture is not one (they are small, wider than tall or of unlike
    // heights, or a third is about as big).
    std::optional<std::pair<Box, Box>> Numbers(const std::vector<uint32_t>& rgba, uint32_t width, uint32_t height);

    // `box` grown by `margin` made clear (the old number's soft edge goes too), then white where `coverage` (0 to 1, row
    // by row in `box`) is: a number drawn in its place.
    void Paint(std::vector<uint32_t>& rgba, uint32_t width, uint32_t height, const Box& box,
        const std::vector<float>& coverage, uint32_t margin);

    // `box` as wide as `width` (if wider), about the same centre, kept in a picture `imageWidth` wide.
    Box Widened(const Box& box, uint32_t width, uint32_t imageWidth);
}
