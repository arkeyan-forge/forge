#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

// The 100% save [TrapTeam] (games/trap-team/trapteam/docs/complete_save.md). The slot is a list of 32-bit numbers the global
// script packs its save params into, one bit stream from bit 0 of the first number; each param's field is at its own
// 'bit index' + field * 'num bits' ('System - Save - Get Save Param').
namespace trapteam::completesave
{
    // The story's chapters: the first 18 of 'level progression data'.'adventure data', in story order (Soda Springs to
    // The Machine); the four after them are the adventure packs.
    constexpr uint32_t StoryChapters = 18;
    // A chapter's 'level flags' field: bit 0 is 'completed' ('System - Save - Get/Adjust Level Saved Flags').
    constexpr uint32_t CompletedFlag = 0;
    // The header's system flag 3 ('header - options flags'): the story beaten, which offers Nightmare
    // ('Global - Game Completed Set Save Flags').
    constexpr uint32_t StoryBeatenFlag = 3;
    // A Portal Master rank's reward not handed over yet ('System - Save - Portalmaster - Get/Set Reward State by Id':
    // 0 none, 1 earned, 2 received).
    constexpr uint32_t RewardEarned = 1;

    // Every bit of each field.
    constexpr uint32_t Full = 0xFFFFFFFF;

    // What each field of a param becomes; a header param is in the list the four slots share.
    struct Fill
    {
        std::string_view param;
        uint32_t value;
        bool header = false;
    };

    // What the game's 100 % counts and its screens show as done: every adventure's flags, objectives and areas; its
    // four Portal Master stars (level clear, completion, collection, dare) and the arenas' and Doom Challenges' (180,
    // 'System - Save - Portalmaster - Get Stars By Category'); the top rank (the param's 'limit to val'); the
    // collectibles; every villain caught, trapped and its quest done (the Wanted list); the ally quests; the four arenas
    // of each track (UI_ArenaSelect: four completed draws the gold frame); the ten Doom Challenges (UI_HordeModeSelect:
    // a challenge below the progress is done); every toy the Collection lists, each variant included (a toy's 16 subtype
    // bits, a magic item's 6, a swapper's 4, a trap's sculpts and their legendary twins: 'System - Save - Toy Collection
    // - Get All Collected Types' and '- Traps'), which also shows each Skylander's soul gem. An id no item uses changes
    // nothing: each screen reads its items' bits.
    inline constexpr Fill Fills[] = {
        { "level flags", Full },
        { "level flags - objectives", Full },
        { "level flags - areas", Full },
        { "portalmaster - stars", Full },
        { "portalmaster - rank", 40 },
        { "collection - legendary treasure", Full },
        { "collection - story tablets", Full },
        { "collection - upgrade tokens", Full },
        { "collection - cards", Full },
        { "collection - hats", Full },
        { "collection - level up tokens", Full },
        { "collection - baubles", Full },
        { "collection - fairy tokens", Full },
        { "collection - charms", Full },
        { "collection - criminals", Full },
        { "collection - criminals - trapped", Full },
        { "collection - criminals - quests completed", Full },
        { "quest - ally quest - quest status", Full },
        { "arena progress", 4 },
        { "horde mode - level progress", 10 },
        { "collection - toys", Full, true },
        { "collection - toys - items", Full, true },
        { "collection - toys - swapper tops", Full, true },
        { "collection - toys - traps", Full, true },
    };

    // Where a bit of the stream is: its number in the list and the mask in that number.
    struct Place
    {
        uint32_t word, mask;
    };
    constexpr Place PlaceOf(uint32_t bit) { return { bit / 32, 1u << (bit % 32) }; }

    // A param's place in the stream.
    struct Layout
    {
        uint32_t bit, bits, fields;
    };

    inline uint32_t Field(const std::vector<uint32_t>& words, Layout p, uint32_t field)
    {
        uint32_t value = 0;
        for (uint32_t b = 0; b < p.bits; b++)
        {
            const uint32_t at = p.bit + field * p.bits + b;
            if (at / 32 < words.size() && (words[at / 32] >> (at % 32) & 1) != 0)
                value |= 1u << b;
        }
        return value;
    }

    // Writes `value`, cut to the field's width, into field `field`; false past the list's end.
    inline bool SetField(std::vector<uint32_t>& words, Layout p, uint32_t field, uint32_t value)
    {
        for (uint32_t b = 0; b < p.bits; b++)
        {
            const uint32_t at = p.bit + field * p.bits + b;
            if (at / 32 >= words.size())
                return false;
            const uint32_t mask = 1u << (at % 32);
            words[at / 32] = (value >> b & 1) != 0 ? words[at / 32] | mask : words[at / 32] & ~mask;
        }
        return true;
    }

    // Every field of a param set to `value`; the number of fields written.
    inline uint32_t FillParam(std::vector<uint32_t>& words, Layout p, uint32_t value)
    {
        uint32_t written = 0;
        for (uint32_t field = 0; field < p.fields; field++)
            written += SetField(words, p, field, value) ? 1 : 0;
        return written;
    }

    // Each rank's reward with nothing recorded becomes earned, for the game to hand over; a received one stays.
    inline void EarnRewards(std::vector<uint32_t>& words, Layout rewards)
    {
        for (uint32_t rank = 1; rank < rewards.fields; rank++)
            if (Field(words, rewards, rank) == 0)
                SetField(words, rewards, rank, RewardEarned);
    }
}
