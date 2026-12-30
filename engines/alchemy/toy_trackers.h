#pragma once

#include <cstdint>
#include <span>

// The toys a game has seen, as its collectible trackers hold them [SwapForce] [SuperChargers] [Imaginators]
// (docs/runtime/host/collection.md, "Shared collection"). Each toy the game knows has trackers, one per variant it tells
// apart (none for a toy whose tracker takes any variant); a toy put on the portal marks its tracker collected, and the
// save keeps one bit per tracker. The game picks the tracker as here: the trackers of the toy's type, the one of its
// exact variant first, else the plain one (SuperChargers' sub_829E9BD8, Imaginators' sub_82A15060; Swap Force's
// sub_8297E0B8 has no plain tracker).
namespace alchemy
{
    // A tracker's variant (CVariantIdentifier: the deco at +8, the year at +0xC, three flags at +0x10...+0x12).
    struct TrackerVariant
    {
        int32_t deco = -1, year = -1;
        uint8_t flags[3] = {};
    };

    struct Tracker
    {
        uint32_t toyType = 0; // its toy data's _toyId
        bool anyVariant = false; // no variant identifier: every variant of the toy
        TrackerVariant variant;
    };

    // The toy's 16-bit variant as the game reads it (sub_82D6E5E0): the deco in bits 0-7, the three flags in bits 9, 10
    // and 11, the year in bits 12-15. Bit 8 is not compared.
    inline TrackerVariant ToyVariant(uint16_t variant)
    {
        TrackerVariant out;
        out.deco = variant & 0xFF;
        out.year = variant >> 12;
        for (int i = 0; i < 3; ++i)
            out.flags[i] = uint8_t((variant >> (9 + i)) & 1);
        return out;
    }

    // A swapper half is one toy under two types: 1000-1015 and 2000-2015 (sub_829CBF18).
    inline bool SameToy(uint32_t trackerToy, uint32_t toy)
    {
        return trackerToy == toy || (toy >= 1000 && toy <= 1015 && trackerToy == toy + 1000) ||
               (toy >= 2000 && toy <= 2015 && trackerToy == toy - 1000);
    }

    // The year of the tracker every variant of a toy falls back to (deco -1): SuperChargers' 4, Imaginators' 5; Swap
    // Force has none.
    constexpr int32_t NoPlainTracker = -2;
    inline bool IsPlain(const TrackerVariant& tracker, int32_t plainYear)
    {
        return plainYear != NoPlainTracker && tracker.deco == -1 && tracker.year == plainYear;
    }

    // The tracker of exactly this variant (sub_829914E0): a year of -1 takes any year.
    inline bool Matches(const TrackerVariant& tracker, uint16_t variant)
    {
        const TrackerVariant toy = ToyVariant(variant);
        return tracker.deco == toy.deco && tracker.flags[0] == toy.flags[0] && tracker.flags[1] == toy.flags[1] &&
               tracker.flags[2] == toy.flags[2] && (tracker.year == toy.year || tracker.year == -1);
    }

    // The index of the tracker the game marks for this toy, -1 when it has none. A variant with no tracker of its own
    // takes the toy's plain one, of `plainYear`.
    inline int PickTracker(std::span<const Tracker> trackers, uint32_t toyType, uint16_t variant, int32_t plainYear)
    {
        // A swapper half under its other type only when the game has no tracker of its own type.
        bool own = false;
        for (const Tracker& tracker : trackers)
            own = own || tracker.toyType == toyType;
        int plain = -1;
        for (size_t i = 0; i < trackers.size(); ++i)
        {
            if (own ? trackers[i].toyType != toyType : !SameToy(trackers[i].toyType, toyType))
                continue;
            if (trackers[i].anyVariant)
                return int(i);
            if (IsPlain(trackers[i].variant, plainYear))
                plain = int(i);
            else if (Matches(trackers[i].variant, variant))
                return int(i);
        }
        return plain;
    }

    // Swap Force's bit of a combination in its played combinations mask (256 bits): the top's index (toy type - 2000)
    // times 16 plus the bottom's (toy type - 1000) [V: Blast Zone top with Boom Jet bottom is 64, Doom Stone top with
    // Blast Zone bottom 52]; -1 when the types are not a top and a bottom.
    constexpr int CombinationBit(uint32_t top, uint32_t bottom)
    {
        if (top < 2000 || top >= 2016 || bottom < 1000 || bottom >= 1016)
            return -1;
        return int((top - 2000) * 16 + (bottom - 1000));
    }
}
