#pragma once

// Swap halves (Model::OpenSwap): a row's spin through the 16 halves of its side, and what keeps a half or a card from
// being swapped. Plain C++ over the catalogue, so a test can drive it (ArkeyanToyboxSwapHalvesTest).
#include "host/collection/catalogue.h"
#include "host/collection/collection.h"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace toybox::swaphalves
{
    // The tops (side 0) or the bottoms (side 1), in the catalogue's order.
    inline std::vector<uint16_t> Halves(int side)
    {
        std::vector<uint16_t> types;
        for (const collection::Toy& toy : collection::Catalogue::Get().Toys())
            if (toy.category == (side == 0 ? collection::Category::SwapTop : collection::Category::SwapBottom))
                types.push_back(toy.type);
        return types;
    }

    // The half `step` places from `type` on its side, round the ends; from the side's first when `type` is not on it.
    inline uint16_t Spin(int side, uint16_t type, int step)
    {
        const std::vector<uint16_t> types = Halves(side);
        if (types.empty())
            return 0;
        const int count = int(types.size());
        const int at = int(std::find(types.begin(), types.end(), type) - types.begin()) % count;
        return types[size_t(((at + step) % count + count) % count)];
    }

    // Original bottom (Model::OriginalBottom): offered with a top whose own bottom is not the one picked.
    inline bool OffersOriginalBottom(uint16_t top, uint16_t bottom)
    {
        const uint16_t matching = collection::MatchingHalf(top);
        return matching != 0 && top >= 2000 && bottom != matching;
    }

    enum class Refusal
    {
        None,
        InUse,   // another game uses it
        OnSeat,  // on a seat: taken off first, so that the portal never holds a pair that is no longer one
        Starter, // an untouched starter (a half offered in the list; never a card the player opened)
    };

    inline Refusal Check(bool busy, bool seated, bool untouchedStarter = false)
    {
        return busy ? Refusal::InUse : seated ? Refusal::OnSeat : untouchedStarter ? Refusal::Starter : Refusal::None;
    }
}
