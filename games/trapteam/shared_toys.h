#pragma once

#include <cstdint>
#include <string_view>

// The shared collection [TrapTeam] (host/shared_collection.h): a toy's bit in the header's 'collection - toys' params is
// its load hint's 'save offset' plus the subtype the script's 'System - Save - Toy Collection - Get Tag Save Index'
// gives (each 'subtype mapping - <name>' of 'toy data' holds its number), from the tag's properties as 'Portal - Get
// Tag Properties from Header' reads them. A trap's subtype is its sculpt (its deco id's place in its 'valid deco ids').
namespace trapteam::sharedtoys
{
    enum class Kind
    {
        Character,
        Giant,
        Item,
        SwapperTop,
        Trap
    };

    // The tag's variant word: deco id in bits 0-7, the LightCore flag bit 9, full alt 10, repose 11, year 12-15 (2011 +).
    struct Tag
    {
        uint32_t deco = 0, year = 2011;
        bool lightcore = false, fullAlt = false, repose = false;
    };
    constexpr Tag TagOf(uint16_t variant)
    {
        return { variant & 0xFFu, 2011u + (variant >> 12), (variant & 0x200) != 0, (variant & 0x400) != 0,
            (variant & 0x800) != 0 };
    }

    constexpr uint32_t EonsEliteDeco = 16; // 'toy data.deco id - eons elite'

    // The name after 'subtype mapping - ' the script picks for a toy that is not a trap [V: the game's own bits for a
    // dozen figures, 2026-12-30]. `plainDeco`: the deco id is in 'toy data.valid wow pow deco ids' (Series 2's) for a
    // repose tag or in '- valid light core deco ids' for a LightCore one, which is no special edition.
    constexpr std::string_view SubtypeOf(Kind kind, uint16_t variant, bool plainDeco)
    {
        const Tag tag = TagOf(variant);
        if (tag.deco == EonsEliteDeco)
            return "eons elite";
        const bool legendary = tag.year != 2011 && tag.fullAlt;
        const bool lightforce = tag.lightcore && kind != Kind::Item;
        const bool special =
            tag.deco != 0 && !plainDeco && !((kind == Kind::Giant || kind == Kind::Item) && tag.deco == 6);
        if (legendary && lightforce)
            return "lightcore+legendary";
        if (legendary)
            return tag.year == 2012 ? "legendary 2012" : tag.year == 2013 ? "legendary 2013" : "legendary 2014";
        if (lightforce)
            return special ? "special edition light core" : "light core";
        if (tag.repose)
        {
            if (tag.year == 2012)
                return special ? "special edition wow pow 2012" : "wow pow 2012";
            if (tag.year == 2013)
                return special ? "special edition wow pow 2013" : "wow pow 2013";
            return special ? "special edition wow pow 2014" : "wow pow 2014";
        }
        return special ? "special edition" : "normal";
    }
}
