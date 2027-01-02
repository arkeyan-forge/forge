#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

namespace d3d
{
    // The triangles of a `count`-vertex fan as a 32-bit triangle list, in place: neither D3D12 nor Metal draws a fan (the
    // backends have no topology for it). `indices` holds the fan's host-order indices, `indexSize` bytes each (2 or 4),
    // or is ignored with 0: vertices 0 to count - 1. Returns the list's index count.
    inline uint32_t FanTriangles(std::vector<uint8_t>& indices, uint32_t indexSize, uint32_t count)
    {
        std::vector<uint32_t> fan(count);
        for (uint32_t i = 0; i < count; i++)
            if (indexSize == 0)
                fan[i] = i;
            else
                memcpy(&fan[i], indices.data() + size_t(i) * indexSize, indexSize); // little-endian hosts only
        std::vector<uint32_t> list;
        for (uint32_t i = 2; i < count; i++)
            list.insert(list.end(), { fan[0], fan[i - 1], fan[i] });
        indices.resize(list.size() * 4);
        if (!list.empty())
            memcpy(indices.data(), list.data(), indices.size());
        return uint32_t(list.size());
    }
}
