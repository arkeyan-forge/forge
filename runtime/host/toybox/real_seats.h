#pragma once

// The seats of the real portal's toys (Model::SeatRealToys): each toy on the first free seat it fits, but a swapper's two
// tags on one seat, as the game plays them as one Skylander. Plain C++ for ArkeyanToyboxRealSeatsTest.
#include <cstddef>
#include <vector>

namespace toybox::realseats
{
    enum class Half
    {
        None, // not a swapper's half, or not read yet
        Top,
        Bottom
    };

    // A tag on the portal, in slot order.
    struct Tag
    {
        int slot = -1;
        Half half = Half::None;
    };

    // A seat's tags: `slot` the toy (a swapper's top once both halves are there), `slot2` the swapper's bottom; -1: none.
    struct Placed
    {
        int slot = -1, slot2 = -1;
    };

    // `fits(seat, tag)`: whether the seat takes the tag `tags[tag]` as its toy (its kind, no virtual figure on it).
    template <class Fits>
    std::vector<Placed> Seat(const std::vector<Tag>& tags, size_t seatCount, Fits fits)
    {
        std::vector<Placed> placed(seatCount);
        std::vector<Half> lone(seatCount, Half::None); // a seat holding one half waits for the other
        for (size_t t = 0; t < tags.size(); t++)
        {
            const Tag& tag = tags[t];
            bool joined = false;
            for (size_t i = 0; i < seatCount && tag.half != Half::None; i++)
            {
                if (lone[i] == Half::None || lone[i] == tag.half)
                    continue;
                if (tag.half == Half::Top)
                {
                    placed[i].slot2 = placed[i].slot;
                    placed[i].slot = tag.slot;
                }
                else
                    placed[i].slot2 = tag.slot;
                lone[i] = Half::None;
                joined = true;
                break;
            }
            for (size_t i = 0; i < seatCount && !joined; i++)
            {
                if (placed[i].slot >= 0 || !fits(i, t))
                    continue;
                placed[i].slot = tag.slot;
                lone[i] = tag.half;
                break;
            }
        }
        return placed;
    }
}
