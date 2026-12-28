#include "complete_save.h"
#include <algorithm>
#include <bit>
#include <cctype>
#include <string>

namespace alchemy::completesave
{
    namespace
    {
        constexpr uint32_t MaxListItems = 1024;
        constexpr uint32_t StorageHandlers = 36, VectorCount = 8, VectorItems = 20, HandlerSystem = 12;

        uint32_t Field(const Memory& m, uint32_t object, std::string_view name)
        {
            const classmeta::Field field = classmeta::FieldOf(m, classmeta::MetaOf(m, object), name);
            return field.found ? object + field.offset : 0;
        }
        uint32_t Ref(const Memory& m, uint32_t object, std::string_view name)
        {
            const uint32_t at = Field(m, object, name);
            return at != 0 ? m.Word(at) : 0;
        }

        // A reflected list's items: _count, and _data a memory reference (its size, then its pointer).
        template <typename Visit>
        void ForEach(const Memory& m, uint32_t list, Visit visit)
        {
            const uint32_t count = Field(m, list, "_count"), data = Field(m, list, "_data");
            if (count == 0 || data == 0)
                return;
            const uint32_t n = std::min(m.Word(count), MaxListItems), items = m.Word(data + 4);
            for (uint32_t i = 0; items != 0 && i < n; ++i)
                if (const uint32_t item = m.Word(items + 4 * i); item != 0)
                    visit(item);
        }

        bool SameZone(std::string_view a, std::string_view b)
        {
            const auto fold = [](char c) { return c == '\\' ? '/' : char(tolower(static_cast<unsigned char>(c))); };
            return a.size() == b.size() &&
                   std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return fold(x) == fold(y); });
        }

        bool IsChapter(const Memory& m, uint32_t zone)
        {
            const uint32_t index = Field(m, zone, "_progressionIndex");
            return index != 0 && int32_t(m.Word(index)) >= 0 && !IsHub(m, zone);
        }

        bool StartsWith(std::string_view name, std::string_view folder)
        {
            return name.size() > folder.size() && SameZone(name.substr(0, folder.size()), folder);
        }

        void Raise(Memory& m, uint32_t at, int32_t value)
        {
            if (at != 0 && int32_t(m.Word(at)) < value)
                m.SetWord(at, uint32_t(value));
        }
        // Raises a star count to ModeStars; the stars it adds.
        uint32_t RaiseStars(Memory& m, uint32_t at)
        {
            if (at == 0 || int32_t(m.Word(at)) >= int32_t(ModeStars))
                return 0;
            const uint32_t added = ModeStars - uint32_t(std::max(int32_t(m.Word(at)), 0));
            m.SetWord(at, ModeStars);
            return added;
        }
        // Adds ChapterStars to a star mask; the stars it adds.
        uint32_t AddStarMask(Memory& m, uint32_t at)
        {
            if (at == 0)
                return 0;
            const uint32_t old = m.Word(at);
            m.SetWord(at, old | ChapterStars);
            return uint32_t(std::popcount(ChapterStars & ~old));
        }
        // A record score raised to the zone's three-star score; the stars it adds.
        uint32_t Score(Memory& m, uint32_t zone, uint32_t save, std::string_view mode, int32_t difficulty)
        {
            const std::string prefix = "_" + std::string(mode) + "Mode";
            const uint32_t threeStars = Field(m, zone, prefix + "ThreeStarScore");
            if (threeStars != 0)
                Raise(m, Field(m, save, prefix + "RecordScore"), int32_t(m.Word(threeStars)));
            Raise(m, Field(m, save, prefix + "HighestDifficulty"), difficulty);
            return RaiseStars(m, Field(m, save, prefix + "RecordStars"));
        }
        // The time attack record at the three-star time, unless it is better; the stars it adds.
        uint32_t TimeAttack(Memory& m, uint32_t zone, uint32_t save, int32_t difficulty)
        {
            const uint32_t threeStars = Field(m, zone, "_raceModeThreeStarTime");
            const uint32_t record = Field(m, save, "_raceModeRecordTime");
            const float seconds = threeStars != 0 ? classmeta::Float(m, threeStars) : 0.0f;
            if (record != 0 && seconds > 0.0f)
            {
                const uint32_t ticks = uint32_t(double(seconds) * TimeTicksPerSecond);
                const uint32_t old = m.Word(record);
                if (old == 0 || old == 0xFFFFFFFFu || old > ticks)
                    m.SetWord(record, ticks);
            }
            Raise(m, Field(m, save, "_raceModeHighestDifficulty"), difficulty);
            return RaiseStars(m, Field(m, save, "_raceModeRecordStars"));
        }

        void SetFloat(Memory& m, uint32_t at, float value)
        {
            if (at != 0)
                m.SetWord(at, std::bit_cast<uint32_t>(value));
        }

        bool FlagBit(const Memory& m, uint32_t object, std::string_view name)
        {
            const classmeta::Field field = classmeta::FieldOf(m, classmeta::MetaOf(m, object), name);
            return field.found && classmeta::Bit(m, object, field);
        }

        // A challenge's stars: _starsToAward fills the low three bits of its byte (_resetOnRequirementsLost is bit 3).
        constexpr uint8_t ChallengeStarsMask = 7;
        // Completes player 1's accolade (a challenge, not a Skylander's quest) as a loaded save holds it: complete and no
        // longer active, so the game neither completes it again (its popup, its achievement) nor follows its goals. Its
        // bit fields are kept in a byte (_bitfieldStorage), their shifts counted from that byte's low bit. Adds its
        // stars to `stars`; false when it is a quest or was already complete.
        bool CompleteChallenge(Memory& m, uint32_t accolade, uint32_t& stars)
        {
            const uint32_t data = Ref(m, accolade, "_accoladeData");
            const uint32_t questType = Field(m, data, "_questType");
            if (data == 0 || questType == 0 || m.Word(questType) != 0xFFFFFFFFu)
                return false;
            const uint32_t meta = classmeta::MetaOf(m, accolade);
            const classmeta::Field complete = classmeta::FieldOf(m, meta, "_isComplete");
            const classmeta::Field active = classmeta::FieldOf(m, meta, "_active");
            if (!complete.found || !active.found || complete.offset != active.offset || complete.shift > 7 ||
                active.shift > 7)
                return false;
            const uint32_t at = accolade + complete.offset;
            const uint8_t bits = m.Byte(at);
            if ((bits >> complete.shift) & 1)
                return false;
            m.SetByte(at, uint8_t((bits | (1u << complete.shift)) & ~(1u << active.shift)));
            // The slot saves an accolade as its goals' progress only, and a load completes the ones at their targets
            // (_numberOfCompletions); short of them it would complete them there, a popup each.
            ForEach(m, Ref(m, accolade, "_goalProgress"), [&](uint32_t goal) {
                const uint32_t target = Field(m, Ref(m, goal, "_data"), "_numberOfCompletions");
                const uint32_t progress = Field(m, goal, "_progress");
                if (target != 0 && progress != 0 && m.Word(progress) < m.Word(target))
                    m.SetWord(progress, m.Word(target));
                SetFloat(m, Field(m, goal, "_percentComplete"), 1.0f);
            });
            SetFloat(m, Field(m, accolade, "_percentComplete"), 1.0f);
            const classmeta::Field award = classmeta::FieldOf(m, classmeta::MetaOf(m, data), "_starsToAward");
            if (award.found && award.shift <= 5)
                stars += (m.Byte(data + award.offset) >> award.shift) & ChallengeStarsMask;
            return true;
        }

        // Sets every bit of an igBitMask (_bitCount bits in _data, a memory reference); the bits newly set.
        // shortcut: whole words only (Swap Force's 256 combinations fill 8); the bit order inside a word is unverified.
        uint32_t FillBits(Memory& m, uint32_t mask)
        {
            const uint32_t count = Field(m, mask, "_bitCount"), data = Field(m, mask, "_data");
            if (count == 0 || data == 0 || m.Word(data + 4) == 0)
                return 0;
            const uint32_t words = std::min(m.Word(count) / 32, m.Word(data) / 4), bits = m.Word(data + 4);
            uint32_t added = 0;
            for (uint32_t i = 0; i < words; ++i)
            {
                added += 32 - uint32_t(std::popcount(m.Word(bits + 4 * i)));
                m.SetWord(bits + 4 * i, 0xFFFFFFFFu);
            }
            return added;
        }

        // Marks the tracker collected; false when it already was or the slot does not keep it.
        bool Collect(Memory& m, uint32_t tracker)
        {
            const std::string_view cls = classmeta::NameOf(m, classmeta::MetaOf(m, tracker));
            if (cls == "CSoulGemCollectibleTracker" && m.Text(Ref(m, tracker, "_abilityName")).empty())
                return false; // a Skylander with no soul gem in this game: the slot does not save it
            const uint32_t collected = Field(m, tracker, "_collected");
            if (collected == 0 || m.Byte(collected) != 0)
                return false;
            m.SetByte(collected, 1);
            return true;
        }
    }

    uint32_t System(const Memory& memory, uint32_t storage, std::string_view className)
    {
        const uint32_t handlers = storage != 0 ? memory.Word(storage + StorageHandlers) : 0;
        if (handlers == 0)
            return 0;
        const uint32_t n = std::min(memory.Word(handlers + VectorCount), MaxListItems);
        const uint32_t items = memory.Word(handlers + VectorItems);
        for (uint32_t i = 0; items != 0 && i < n; ++i)
        {
            const uint32_t handler = memory.Word(items + 4 * i);
            const uint32_t system = handler != 0 ? memory.Word(handler + HandlerSystem) : 0;
            if (system != 0 && classmeta::NameOf(memory, classmeta::MetaOf(memory, system)) == className)
                return system;
        }
        return 0;
    }

    uint32_t Zone(const Memory& memory, uint32_t zoneSystem, std::string_view entered)
    {
        uint32_t found = 0;
        if (zoneSystem != 0 && !entered.empty())
            ForEach(memory, Ref(memory, zoneSystem, "_zoneInfoVector"), [&](uint32_t zone) {
                if (found == 0 && SameZone(memory.Text(Ref(memory, zone, "_zoneName")), entered))
                    found = zone;
            });
        return found;
    }

    bool IsHub(const Memory& memory, uint32_t zone)
    {
        if (zone == 0)
            return false;
        const classmeta::Field hub = classmeta::FieldOf(memory, classmeta::MetaOf(memory, zone), "_isHub");
        return hub.found && classmeta::Bit(memory, zone, hub);
    }

    uint32_t ChaptersDone(const Memory& memory, uint32_t zoneSystem, uint32_t* chapters)
    {
        uint32_t done = 0, all = 0;
        ForEach(memory, Ref(memory, zoneSystem, "_zoneInfoVector"), [&](uint32_t zone) {
            if (!IsChapter(memory, zone))
                return;
            ++all;
            const uint32_t difficulty = Field(memory, Ref(memory, zone, "_saveData"), "_storyModeHighestDifficulty");
            if (difficulty != 0 && int32_t(memory.Word(difficulty)) >= 0)
                ++done;
        });
        if (chapters != nullptr)
            *chapters = all;
        return done;
    }

    Result Complete(
        Memory& memory, uint32_t zoneSystem, uint32_t trackerSystem, uint32_t accoladeSystem, int32_t difficulty)
    {
        Result result;
        ForEach(memory, Ref(memory, zoneSystem, "_zoneInfoVector"), [&](uint32_t zone) {
            const uint32_t save = Ref(memory, zone, "_saveData");
            const uint32_t indexAt = Field(memory, zone, "_progressionIndex");
            const int32_t index = indexAt != 0 ? int32_t(memory.Word(indexAt)) : -1;
            const std::string_view name = memory.Text(Ref(memory, zone, "_zoneName"));
            if (index >= 0)
            {
                result.farthestIndex = std::max(result.farthestIndex, index);
                if (IsHub(memory, zone))
                    result.lastHubIndex = std::max(result.lastHubIndex, index);
            }
            const auto story = [&]() {
                result.newStars += AddStarMask(memory, Field(memory, save, "_storyModeRecordStarsMask"));
                Raise(memory, Field(memory, save, "_storyModeRecordPercentComplete"), int32_t(ChapterPercent));
                Raise(memory, Field(memory, save, "_storyModeHighestDifficulty"), difficulty);
            };
            if (save != 0 && (IsChapter(memory, zone) || StartsWith(name, AdventurePackZones)))
            {
                story();
                result.newStars += TimeAttack(memory, zone, save, difficulty);
                result.newStars += Score(memory, zone, save, "score", difficulty);
                ++result.chapters;
            }
            else if (save != 0 && StartsWith(name, BonusMissionZones))
            {
                result.newStars += Score(memory, zone, save, "score", difficulty);
                ++result.bonusMissions;
            }
            else if (save != 0 && FlagBit(memory, zone, "_isTurboZone"))
            {
                story(); // a Swap Zone's stars are its story mask
                ++result.swapZones;
            }
            else if (save != 0 && StartsWith(name, SurvivalZones))
            {
                result.newStars += Score(memory, zone, save, "soloSurvival", difficulty);
                result.newStars += Score(memory, zone, save, "coopSurvival", difficulty);
                if (const uint32_t rival = Field(memory, save, "_rivalSurvivalCompleted"); rival != 0)
                    memory.SetByte(rival, 1);
                ++result.arenas;
            }
            ForEach(memory, Ref(memory, Ref(memory, zone, "_collectibles"), "_levelCollectibles"),
                [&](uint32_t t) { result.collectibles += Collect(memory, t) ? 1 : 0; });
        });
        // _accoladeLists holds one list for each player; the slot is player 1's.
        ForEach(memory, Ref(memory, accoladeSystem, "_accoladeLists"), [&](uint32_t accolade) {
            result.challenges += CompleteChallenge(memory, accolade, result.newStars) ? 1 : 0;
        });
        const uint32_t data = Ref(memory, trackerSystem, "_data");
        ForEach(memory, Ref(memory, data, "_collectibles"), [&](uint32_t list) {
            ForEach(memory, list, [&](uint32_t t) { result.collectibles += Collect(memory, t) ? 1 : 0; });
        });
        // Every type again, done above but for the toys.
        if (const uint32_t byType = Ref(memory, trackerSystem, "_collectiblesByType"); byType != 0)
            for (uint32_t type = 0; type < CollectibleTypes; ++type)
            {
                const uint32_t vector = byType + type * TypeVectorSize;
                const uint32_t n = std::min(memory.Word(vector), MaxListItems);
                const uint32_t items = memory.Word(vector + TypeVectorItems);
                for (uint32_t i = 0; items != 0 && i < n; ++i)
                    if (const uint32_t t = memory.Word(items + 4 * i); t != 0)
                        result.toys += Collect(memory, t) ? 1 : 0;
            }
        result.combinations = FillBits(memory, Ref(memory, trackerSystem, "_playedCombinationsBitMask"));
        return result;
    }
}
