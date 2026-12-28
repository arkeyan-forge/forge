#pragma once

// The 100% save [Alchemy] (docs/engines/alchemy/complete_save.md): the slot in play completed in the game's own
// objects, which its next save writes. Each object and field is found by its reflection name (class_meta.h), so no game
// address is needed here; the game's addresses are in complete_save_hooks.cpp. Plain C++ over a Memory, which the tests
// fake.
#include "class_meta.h"
#include <cstdint>
#include <string_view>

namespace alchemy::completesave
{
    // Guest memory that the completion writes.
    class Memory : public classmeta::Memory
    {
    public:
        virtual uint8_t Byte(uint32_t address) const = 0;
        virtual void SetByte(uint32_t address, uint8_t value) = 0;
        virtual void SetWord(uint32_t address, uint32_t value) = 0;
    };

    // Each story zone's stars: the story star total counts three for each (sub_829E46C8 [SwapForce]).
    constexpr uint32_t ChapterStars = 7;
    constexpr uint32_t ChapterPercent = 100;
    // The stars of a time attack, a score mode, a bonus mission or an arena record.
    constexpr uint32_t ModeStars = 3;
    // A record time (igTime) counts 1/8192 s: a zone's card shows it scaled by 2^-13 (sub_82C06C98 [SwapForce]); 0 or -1
    // is no time yet. The star times are float seconds.
    constexpr double TimeTicksPerSecond = 8192.0;
    // Zones by name (Swap Force's "<folder>/<name>/<name>"): the bonus missions, the adventure packs' chapters (story
    // levels with no progression index) and the survival arenas.
    constexpr std::string_view BonusMissionZones = "heroicchallenges/";
    constexpr std::string_view AdventurePackZones = "adventurepacks/";
    constexpr std::string_view SurvivalZones = "multiplayer/survival/";
    // The tracker system's _collectiblesByType: one inline vector (count, capacity, items) for each collectible type
    // [SwapForce]; the toys (Skylanders, magic items, traps) are only there, and the global save keeps them for every slot.
    constexpr uint32_t CollectibleTypes = 26, TypeVectorSize = 12, TypeVectorItems = 8;

    struct Result
    {
        int32_t farthestIndex = -1;      // the story's last progression index
        int32_t lastHubIndex = -1;       // the hub the story's end leads to
        uint32_t chapters = 0;           // story zones recorded done, the adventure packs' included
        uint32_t newStars = 0;           // stars the slot did not have, for the Portal Master's rank
        uint32_t bonusMissions = 0;      // at three stars
        uint32_t swapZones = 0;          // at three stars
        uint32_t arenas = 0;             // solo and team survival at three stars
        uint32_t challenges = 0;         // accolades newly completed
        uint32_t collectibles = 0;       // trackers newly collected
        uint32_t toys = 0;               // toys newly in the collection
        uint32_t combinations = 0;       // Swap Force combinations newly played
    };

    // The save handler's system of that class: the save storage keeps its handlers at +36, each with its system at +12.
    uint32_t System(const Memory& memory, uint32_t storage, std::string_view className);
    // The zone (a CZoneInfo) of the zone system named as the game enters it ("town\town_state1\town_state1"), 0 if none.
    uint32_t Zone(const Memory& memory, uint32_t zoneSystem, std::string_view entered);
    bool IsHub(const Memory& memory, uint32_t zone);
    // Story zones recorded done (a highest difficulty set), against the story zones there are.
    uint32_t ChaptersDone(const Memory& memory, uint32_t zoneSystem, uint32_t* chapters = nullptr);
    // Records at `difficulty` every story zone (the adventure packs' too) done with its three stars and 100%, and its
    // time attack and score mode at three stars; every bonus mission, Swap Zone and survival arena (solo, team and
    // rival) at three stars; completes player 1's challenges (the accolade system's, not the Skylanders' quests, which
    // their figures keep); marks collected every collectible: each zone's own, and the tracker system's, the toys
    // included, except the soul gems of Skylanders that have no ability in this game; and marks every Swap Force
    // combination played. A record is only ever raised.
    Result Complete(
        Memory& memory, uint32_t zoneSystem, uint32_t trackerSystem, uint32_t accoladeSystem, int32_t difficulty);
}
