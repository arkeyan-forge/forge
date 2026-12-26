#include "d3d/place_swap.h"
#include <cstring>
#include <mutex>

namespace
{
    std::mutex g_mutex;
    d3d::placeswap::Rule g_rule;
    float g_places[d3d::placeswap::MaxPlaces][3] = {};
    uint32_t g_count = 0, g_swapped = 0;
}

void d3d::placeswap::SetRule(const Rule& rule)
{
    std::lock_guard lock(g_mutex);
    g_rule = rule;
}

void d3d::placeswap::SetPlaces(const float (*places)[3], uint32_t count, uint32_t swapped)
{
    std::lock_guard lock(g_mutex);
    g_count = count < MaxPlaces ? count : MaxPlaces;
    g_swapped = swapped < g_count ? swapped : g_count;
    if (g_count != 0)
        std::memcpy(g_places, places, sizeof(float) * 3 * g_count);
}

d3d::placeswap::Rule d3d::placeswap::CurrentRule()
{
    std::lock_guard lock(g_mutex);
    return g_swapped != 0 ? g_rule : Rule{};
}

bool d3d::placeswap::Near(const float at[3]) { return PlaceOf(at) >= 0; }

int d3d::placeswap::PlaceOf(const float at[3])
{
    std::lock_guard lock(g_mutex);
    const int place = Nearest(g_places, g_count, g_rule.radius, at, g_rule.upAxis);
    return place < int(g_swapped) ? place : -1;
}
