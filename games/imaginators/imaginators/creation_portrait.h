#pragma once

// A made creation's own picture: the HUD portrait the game makes of it, saved in the collection for the Toy Box and the
// launcher (collection::SaveCreationPicture; games/imaginators/imaginators/docs/research.md, "The created character's portrait").
#include "host/collection/icons.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace imaginators
{
    // The game's image (4 bytes a pixel, its bottom row first, rows `pitch` bytes apart) the right way up and cut round, as
    // the disc's portraits. `red` is the first pixel's red byte, green and blue after it: the Xbox 360 has the alpha before
    // them, the Wii U after. The frame's alpha is not a mask.
    inline collection::Image PortraitImage(const uint8_t* red, int width, int height, int pitch)
    {
        collection::Image image{ width, height, std::vector<uint32_t>(size_t(width) * size_t(height)) };
        const float radius = std::min(width, height) / 2.0f;
        for (int y = 0; y < height; y++)
        {
            for (int x = 0; x < width; x++)
            {
                const uint8_t* p = red + size_t(height - 1 - y) * size_t(pitch) + size_t(x) * 4;
                const float dx = x + 0.5f - width / 2.0f, dy = y + 0.5f - height / 2.0f;
                const float inside = std::clamp(radius - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                image.rgba[size_t(y) * size_t(width) + size_t(x)] = uint32_t(p[0]) | uint32_t(p[1]) << 8 |
                                                                    uint32_t(p[2]) << 16 |
                                                                    uint32_t(std::lround(inside * 255)) << 24;
            }
        }
        return image;
    }
    // Saves it for the made crystal on the portal the portrait is of: the one that arrived last (the game makes it as the
    // character arrives). False when none was saved.
    bool SaveCreationPortrait(const collection::Image& image);
}
