#pragma once

// Small textures drawn repainted, and small meshes reshaped, at a few places in the world: game code names the places (a
// player's marker), a repaint and a reshape, and the renderer gives the draws standing there the repainted texture, made
// once per texture content, and the reshaped mesh, made once per mesh and place. The matching is plain C++, checked by
// ArkeyanPlaceSwapTest.
#include <cstdint>
#include <vector>

namespace d3d::placeswap
{
    // Changes a texture's base level (RGBA8, R in the low byte, rows as the guest stores them); false: not one to change.
    using Repaint = bool (*)(std::vector<uint32_t>& rgba, uint32_t width, uint32_t height);

    // Changes a triangle list drawn at place `place` (0: the first place given): its vertices as the guest stores them,
    // `stride` bytes apart, and its indices; false: not one to change.
    using Reshape = bool (*)(
        uint32_t place, std::vector<uint8_t>& vertices, uint32_t stride, std::vector<uint16_t>& indices);

    struct Rule
    {
        uint32_t positionConstant = 0; // the vertex shader constant that holds a draw's place (x, y, z)
        float radius = 0;
        int upAxis = -1; // an axis the distance leaves out (a marker on the floor under a jumping player), -1: none
        uint32_t maxSize = 0; // only textures this wide and high or smaller
        Repaint repaint = nullptr; // null: no swap
        Reshape reshape = nullptr; // null: meshes kept
        uint32_t meshSpace = 0, meshBytes = 0; // guest memory the reshaped meshes are written to
    };
    constexpr uint32_t MaxPlaces = 4;

    // Once, before the places.
    void SetRule(const Rule& rule);
    // Any thread, as the places move; `count` 0: none. Only the first `swapped` places are swapped: the others (the
    // markers left as they are) keep the draws nearer to them.
    void SetPlaces(const float (*places)[3], uint32_t count, uint32_t swapped);

    // The renderer's side.
    Rule CurrentRule();
    bool Near(const float at[3]);
    // The swapped place `at` stands at, -1 for none.
    int PlaceOf(const float at[3]);

    // The nearest of the `count` places within `radius` of `at` (the distance without axis `upAxis`), -1 for none.
    inline int Nearest(const float (*places)[3], uint32_t count, float radius, const float at[3], int upAxis = -1)
    {
        int nearest = -1;
        float best = radius * radius;
        for (uint32_t i = 0; i < count; i++)
        {
            float d = 0;
            for (int k = 0; k < 3; k++)
                if (k != upAxis)
                    d += (places[i][k] - at[k]) * (places[i][k] - at[k]);
            if (d <= best)
            {
                best = d;
                nearest = int(i);
            }
        }
        return nearest;
    }

    // Whether `at` is within `radius` of one of the `count` places.
    inline bool Within(const float (*places)[3], uint32_t count, float radius, const float at[3])
    {
        return Nearest(places, count, radius, at) >= 0;
    }
}
