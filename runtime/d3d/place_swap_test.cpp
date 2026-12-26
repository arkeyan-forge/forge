// Checks which draws stand at a place (d3d/place_swap.h).
// usage: ArkeyanPlaceSwapTest
#include "d3d/place_swap.h"
#include <cstdio>

int main()
{
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok)
        {
            fprintf(stderr, "FAIL: %s\n", what);
            failures++;
        }
    };
    const float places[2][3] = { { 124.5f, 12.6f, 94.3f }, { 110.7f, 12.6f, 84.2f } };
    const float number[3] = { 125.5f, 12.66f, 93.53f }, ring[3] = { 124.5f, 12.6f, 94.3f },
                other[3] = { 115.9f, 12.66f, 88.4f };
    check(d3d::placeswap::Within(places, 2, 3.0f, number), "the number, 1.2 from the place");
    check(d3d::placeswap::Within(places, 2, 3.0f, ring), "the ring, at the place");
    check(!d3d::placeswap::Within(places, 2, 3.0f, other), "another player's marker, 7 away");
    check(!d3d::placeswap::Within(places, 0, 3.0f, ring), "no places");
    check(!d3d::placeswap::Within(places, 1, 3.0f, places[1]), "only the places counted");
    check(d3d::placeswap::Nearest(places, 2, 3.0f, places[1]) == 1, "the second place");
    check(d3d::placeswap::Nearest(places, 2, 3.0f, other) == -1, "no place near");
    // A marker between two places goes to the nearer, not the first; with the up axis left out, one under a jump too.
    const float pair[2][3] = { { 0, 0, 0 }, { 30, 0, 0 } }, between[3] = { 20, 0, 0 }, under[3] = { 30, 0, -140 };
    check(d3d::placeswap::Nearest(pair, 2, 40.0f, between) == 1, "the nearer of two places");
    check(d3d::placeswap::Nearest(pair, 2, 40.0f, under) == -1, "a marker far under its place");
    check(d3d::placeswap::Nearest(pair, 2, 40.0f, under, 2) == 1, "a marker under its place, up left out");
    printf(failures == 0 ? "place swap: all checks passed\n" : "place swap: %d failed\n", failures);
    return failures == 0 ? 0 : 1;
}
