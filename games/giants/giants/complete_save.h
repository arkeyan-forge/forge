#pragma once

#include <cstdint>
#include <string_view>

// The 100% save [Giants] (docs/engines/alchemy/complete_save.md): where the slot keeps a chapter's end and the story's,
// and which of the game's save opens are a slot's. No game data: the layout is read from the game's own save params.
namespace giants
{
    // A save param ('Save - Save Param'): its fields' place in the save's bit string, read from the game.
    struct SaveParam
    {
        uint32_t bit = 0, bits = 0, fields = 0;
    };

    // The save is a list of 32-bit words; bit n is in word n / 32, counted from the word's low end (the header's three
    // sound volumes, 100 each, read that way and no other).
    constexpr uint32_t SaveWord(uint32_t bit) { return bit / 32; }
    constexpr uint32_t SaveMask(uint32_t bit) { return 1u << (bit % 32); }

    // An adventure's field of 'level flags' (its index in 'adventure data'): the first of its flags is "completed", the
    // one 'Game - Level End' sets ('Save - Get/Adjust Level Saved Flags').
    constexpr uint32_t LevelCompletedBit(SaveParam levelFlags, uint32_t adventure)
    {
        return levelFlags.bit + levelFlags.bits * adventure;
    }

    // A field's first bit, and a field's bits set (a field may cross a word).
    constexpr uint32_t FieldBit(SaveParam param, uint32_t field) { return param.bit + param.bits * field; }
    inline void SetFieldBits(uint32_t* words, uint32_t bit, uint32_t bits)
    {
        for (uint32_t k = 0; k < bits; k++)
            words[SaveWord(bit + k)] |= SaveMask(bit + k);
    }
    constexpr uint32_t AllBits(uint32_t bits) { return bits >= 32 ? 0xFFFFFFFFu : (1u << bits) - 1; }

    // A save param the action writes: 1 to 32 bits a field, every field inside the save's words.
    constexpr bool FieldFits(SaveParam param, uint32_t words)
    {
        return param.bits >= 1 && param.bits <= 32 && param.fields > 0 &&
               SaveWord(param.bit + param.bits * param.fields - 1) < words;
    }

    // The flags of a chapter's field of 'level flags' that its three stars read ('Save - Get Adventure Stars'):
    // completed (the level clear star), the four chests, the story scroll's hint, all areas found, the target time, no
    // life lost and the enemies (the four dares: the completion star), all collection objectives (the collection star).
    constexpr uint32_t ChapterStarFlags = 11;

    // The hats ('collection - hats', a hat's id its field, the ids of 'HatsUI_Names'): those with no name on the disc
    // are not hats.
    constexpr bool HatGiven(uint32_t id)
    {
        return id != 46 && id != 53 && id != 59 && id != 62 && id != 68 && id != 70 && id != 75;
    }

    // An Upgrade-o-Tron slot's status ('collection - upgrade slots', 2 bits): 3 collected and installed.
    constexpr uint32_t SlotInstalled = 3;

    // An arena's field of 'arena progress': one bit per challenge, all three done is 7 ('Accolade Check - Great
    // Gladiator - Complete All Arena Challenges').
    constexpr uint32_t ArenaChallenges = 3;

    // A figure's field of 'collection - toys': its character's 'save offset' plus its variant ('toy data', 'subtype
    // mapping - ...'). The Skylanders page shows each of a character's six variant fields that is set, so only the
    // variants the game's lists name are figures; item code 999, at the end of those lists, is a placeholder.
    constexpr uint32_t FigureField(uint32_t saveOffset, uint32_t variant) { return saveOffset + variant; }

    // What the toy data says of a figure's toy: in 'display as lightcore', in 'sky1 characters with repose', in 'giant
    // loads', and whether 'subtype lookup - legendary' lists its item code with the figure's deco id.
    struct FigureToy
    {
        bool lightcore = false, repose = false, giant = false, legendary = false;
    };

    // The shared collection (host/shared_collection.h): the name after 'subtype mapping - ' of a figure's variant word
    // (deco id bits 0-7, LightCore 9, repose 11), as 'Save - Toy Collection - Get Toy Save Index' picks it: a deco the
    // toy does not have as its own Series 2 (1), LightCore (6, or any on a Giant) or legendary (2 or 3 with the lookup's
    // entry: Polar Whirlwind) is a special edition, and each flag
    // counts only where the toy data lists the toy [V: the game's own bits for 24 figures of every game, 2026-12-30].
    constexpr std::string_view FigureSubtype(uint16_t variant, FigureToy toy)
    {
        const uint32_t deco = variant & 0xFFu;
        if (deco != 0 && !(deco == 1 && toy.repose) && !(deco == 6 && (toy.lightcore || toy.giant)) &&
            !((deco == 2 || deco == 3) && toy.legendary))
            return "special edition";
        if ((variant & 0x200) != 0 && toy.lightcore)
            return toy.legendary ? "lightcore+legendary" : "light core";
        if (toy.legendary)
            return "legendary";
        if ((variant & 0x800) != 0 && toy.repose)
            return "series 2";
        return "normal";
    }
    constexpr bool IsFigure(uint32_t itemCode) { return itemCode != 999; }

    // 'header - options flags' field 3: the story is beaten ('Save - Get/Set System Flag' 3, set by 'Game - Level End'
    // after the last chapter); it offers Nightmare.
    constexpr uint32_t StoryBeatenFlag = 3;
    constexpr uint32_t StoryChapters = 16; // 'story adventures'

    // The slot's level, its field and its flag in the save as the game holds it: what the action writes only once all
    // agree (a disc whose script differs is left alone).
    constexpr bool SaveLayoutKnown(
        SaveParam levelFlags, uint32_t adventures, uint32_t words, SaveParam options, uint32_t headerWords)
    {
        return levelFlags.bits > 0 && levelFlags.fields == adventures && adventures >= StoryChapters &&
               SaveWord(levelFlags.bit + levelFlags.bits * levelFlags.fields - 1) < words && options.bits == 1 &&
               options.fields > StoryBeatenFlag && SaveWord(options.bit + StoryBeatenFlag) < headerWords;
    }

    // The game opens its save files through one function, r4 a request: its mode at +0x20 (byte 2: 1 read, 2 write) and
    // its path at +0x24 ("\Save_Header" or "\Save_Slot_<n>").
    enum class SaveOpen
    {
        Other,
        SlotRead,
        SlotWrite,
    };
    inline SaveOpen ClassifySaveOpen(uint32_t mode, std::string_view path)
    {
        if (!path.starts_with("\\Save_Slot_"))
            return SaveOpen::Other;
        switch ((mode >> 8) & 0xFF)
        {
        case 1: return SaveOpen::SlotRead;
        case 2: return SaveOpen::SlotWrite;
        default: return SaveOpen::Other;
        }
    }

    // The hub, the Dread-Yacht: one level per stage of the story.
    inline bool IsHub(std::string_view level) { return level.starts_with("level_hub_2_stage_"); }
    // A level the player is in: not the title (the save there is not a slot's yet), nor between two levels.
    inline bool InLevel(std::string_view level) { return !level.empty() && level != "title"; }
}
