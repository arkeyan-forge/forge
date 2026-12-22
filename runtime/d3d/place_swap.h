#pragma once

// Small textures drawn repainted at a few places in the world: game code names the places (a player's marker) and a
// repaint, and the renderer gives the draws standing there the repainted copy, made once per texture content. The
// matching is plain C++, checked by ArkeyanPlaceSwapTest.
#include <cstdint>
#include <vector>

namespace d3d::placeswap
{
    // Changes a texture's base level (RGBA8, R in the low byte, rows as the guest stores them); false: not one to change.
    using Repaint = bool (*)(std::vector<uint32_t>& rgba, uint32_t width, uint32_t height);

    struct Rule
    {
        uint32_t positionConstant = 0; // the vertex shader constant that holds a draw's place (x, y, z)
        float radius = 0;
        uint32_t maxSize = 0; // only textures this wide and high or smaller
        Repaint repaint = nullptr; // null: no swap
    };
    constexpr uint32_t MaxPlaces = 4;

    // Once, before the places.
    void SetRule(const Rule& rule);
    // Any thread, as the places move; `count` 0: none.
    void SetPlaces(const float (*places)[3], uint32_t count);

    // The renderer's side.
    Rule CurrentRule();
    bool Near(const float at[3]);

    // Whether `at` is within `radius` of one of the `count` places.
    inline bool Within(const float (*places)[3], uint32_t count, float radius, const float at[3])
    {
        for (uint32_t i = 0; i < count; i++)
        {
            const float dx = places[i][0] - at[0], dy = places[i][1] - at[1], dz = places[i][2] - at[2];
            if (dx * dx + dy * dy + dz * dz <= radius * radius)
                return true;
        }
        return false;
    }
}
