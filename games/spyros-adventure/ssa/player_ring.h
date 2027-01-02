#pragma once

// Players 3 and 4's rings in Spyro's Adventure (extra_players.cpp): the game has a ring picture for Player 1 and one
// for Player 2, the same but for their colour and their number. A third and a fourth are made from them while the
// game runs: Player 1's picture with its colour turned, its number erased (where Player 1's and Player 2's pictures
// differ) and ours drawn there. No game data here: the pictures are read from the game's memory.
#include <cstdint>
#include <vector>

namespace ssarings
{
    struct Picture
    {
        uint32_t width = 0, height = 0;
        std::vector<uint32_t> rgba; // R in the low byte, straight alpha
    };

    struct Box
    {
        uint32_t x = 0, y = 0, width = 0, height = 0; // empty: width 0
    };

    // Where the two pictures' numbers are: the pixels whose whiteness (the smallest channel, times alpha) differs by
    // more than a quarter between them, and one pixel around. Empty when the pictures do not differ.
    Box NumberBox(const Picture& player1, const Picture& player2);

    // Player 1's picture with every coloured pixel turned to `hue` (degrees; grey, white and black kept), and in `box`
    // the number of neither picture (the less white of their two pixels) with `digit` drawn over it: `digit` is the
    // coverage (0 to 1) of the new number in the box, row by row, filled with the pictures' whitest colour and edged
    // with their darkest, `outline` pixels wide.
    Picture PlayerRing(const Picture& player1, const Picture& player2, float hue, const Box& box,
        const std::vector<float>& digit, float outline);

    // DXT5 (BC3) blocks, 16 bytes each, rows of 4x4 blocks, little-endian; the picture's size a multiple of 4.
    std::vector<uint8_t> EncodeDxt5(const Picture& picture);
    Picture DecodeDxt5(const uint8_t* blocks, uint32_t width, uint32_t height);
}
