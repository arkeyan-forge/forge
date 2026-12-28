// The 100% save [Alchemy] (engines/alchemy/complete_save.h), on a fake guest memory laid out as Swap Force's: the save
// storage's handlers, the zone system and its zones, their saves and collectibles, the collectible tracker system, the
// accolade system. No game data: ./ArkeyanAlchemyCompleteSaveTest
#include "complete_save.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace alchemy::completesave;

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    class FakeMemory final : public Memory
    {
    public:
        uint32_t Word(uint32_t address) const override
        {
            const auto it = m_words.find(address);
            return it == m_words.end() ? 0 : it->second;
        }
        std::string_view Text(uint32_t address) const override
        {
            const auto it = m_texts.find(address);
            return it == m_texts.end() ? std::string_view() : std::string_view(it->second);
        }
        uint8_t Byte(uint32_t address) const override
        {
            return uint8_t(Word(address & ~3u) >> (24 - 8 * (address & 3)));
        }
        void SetByte(uint32_t address, uint8_t value) override
        {
            const uint32_t word = address & ~3u, shift = 24 - 8 * (address & 3);
            m_words[word] = (Word(word) & ~(0xFFu << shift)) | (uint32_t(value) << shift);
        }
        void SetWord(uint32_t address, uint32_t value) override { m_words[address] = value; }

        uint32_t Alloc(uint32_t bytes)
        {
            const uint32_t address = m_next;
            m_next += (bytes + 15) & ~15u;
            return address;
        }
        uint32_t String(const std::string& text)
        {
            const uint32_t address = Alloc(uint32_t(text.size()) + 1);
            m_texts[address] = text;
            return address;
        }

        // A class as class_meta.h reads it: metadata, its global, getMeta in the code and a vtable.
        struct FieldSpec
        {
            const char* name;
            uint32_t offset, shift;
        };
        uint32_t Class(const char* name, std::vector<FieldSpec> fields)
        {
            const uint32_t meta = Alloc(0x60);
            SetWord(meta + 8, String(name));
            const uint32_t data = Alloc(4 + 4 * uint32_t(fields.size())) + 4;
            SetWord(data - 4, 4 * uint32_t(fields.size()));
            SetWord(meta + 0x14, data);
            for (size_t i = 0; i < fields.size(); ++i)
            {
                const uint32_t field = Alloc(0x30);
                SetWord(field + 0x10, fields[i].offset << 16);
                SetWord(field + 0x1C, String(fields[i].name));
                SetWord(field + 0x28, fields[i].shift);
                SetWord(data + 4 * uint32_t(i), field);
            }
            const uint32_t global = 0x83120000 + 4 * m_classes;
            SetWord(global, meta);
            const uint32_t code = 0x82800000 + 16 * m_classes;
            SetWord(code, 0x3D600000 | ((global + 0x8000) >> 16));             // lis r11,high
            SetWord(code + 4, 0x806B0000 | uint16_t(int16_t(global & 0xFFFF))); // lwz r3,low(r11)
            SetWord(code + 8, 0x4E800020);                                      // blr
            const uint32_t vtable = 0x82070000 + 0x40 * m_classes;
            SetWord(vtable, code);
            m_classes++;
            return vtable;
        }
        uint32_t Object(uint32_t vtable, uint32_t bytes)
        {
            const uint32_t object = Alloc(bytes);
            SetWord(object, vtable);
            return object;
        }

    private:
        std::map<uint32_t, uint32_t> m_words;
        std::map<uint32_t, std::string> m_texts;
        uint32_t m_next = 0xA6000000;
        uint32_t m_classes = 0;
    };

    // Swap Force's offsets (read from its metadata); the code finds them by name, so any other set works too.
    struct World
    {
        FakeMemory m;
        uint32_t listClass, zoneSystemClass, zoneClass, saveClass, groupClass, chestClass, gemClass, magicClass,
            trackerSystemClass, trackerDataClass, accoladeSystemClass, accoladeClass, accoladeDataClass, goalClass,
            progressClass, toyClass, bitMaskClass;
        uint32_t storage, zoneSystem, trackerSystem, accoladeSystem;
        std::vector<uint32_t> globalTrackers;

        World()
        {
            listClass = m.Class("igObjectList", { { "_count", 8, 0 }, { "_capacity", 0xC, 0 }, { "_data", 0x10, 0 } });
            zoneSystemClass = m.Class("CZoneInfoSystem", { { "_zoneInfoMap", 8, 0 }, { "_zoneInfoVector", 0xC, 0 } });
            zoneClass = m.Class("CZoneInfo",
                { { "_zoneName", 8, 0 }, { "_flags", 0x38, 0 }, { "_progressionIndex", 0x60, 0 },
                    { "_collectibles", 0x70, 0 }, { "_saveData", 0x80, 0 }, { "_raceModeThreeStarTime", 0x88, 0 },
                    { "_scoreModeThreeStarScore", 0x94, 0 }, { "_soloSurvivalModeThreeStarScore", 0xA0, 0 },
                    { "_coopSurvivalModeThreeStarScore", 0xAC, 0 }, { "_isHub", 0x38, 0 }, { "_isBoss", 0x38, 1 },
                    { "_isTurboZone", 0x38, 5 } });
            saveClass = m.Class("CZoneInfoSave",
                { { "_storyModeRecordStarsMask", 0xC, 0 }, { "_storyModeRecordPercentComplete", 0x10, 0 },
                    { "_storyModeHighestDifficulty", 0x14, 0 }, { "_raceModeRecordStars", 0x18, 0 },
                    { "_raceModeRecordTime", 0x1C, 0 }, { "_raceModeHighestDifficulty", 0x20, 0 },
                    { "_scoreModeRecordStars", 0x24, 0 }, { "_scoreModeRecordScore", 0x28, 0 },
                    { "_scoreModeHighestDifficulty", 0x2C, 0 }, { "_soloSurvivalModeRecordStars", 0x30, 0 },
                    { "_soloSurvivalModeRecordScore", 0x34, 0 }, { "_soloSurvivalModeHighestDifficulty", 0x38, 0 },
                    { "_coopSurvivalModeRecordStars", 0x3C, 0 }, { "_coopSurvivalModeRecordScore", 0x40, 0 },
                    { "_coopSurvivalModeHighestDifficulty", 0x44, 0 }, { "_rivalSurvivalCompleted", 0x48, 0 } });
            groupClass = m.Class("CCollectibleTrackerGroup", { { "_levelCollectibles", 8, 0 } });
            chestClass =
                m.Class("CTreasureChestCollectibleTracker", { { "_type", 0xC, 0 }, { "_collected", 0x2A, 0 } });
            gemClass = m.Class("CSoulGemCollectibleTracker",
                { { "_type", 0xC, 0 }, { "_collected", 0x2A, 0 }, { "_abilityName", 0x48, 0 } });
            magicClass = m.Class("CMagicItemCollectibleTracker", { { "_type", 0xC, 0 }, { "_collected", 0x2A, 0 } });
            toyClass = m.Class("CToyCollectibleTracker", { { "_type", 0xC, 0 }, { "_collected", 0x2A, 0 } });
            bitMaskClass = m.Class("igBitMask", { { "_count", 8, 0 }, { "_data", 0x10, 0 }, { "_bitCount", 0x18, 0 } });
            trackerSystemClass = m.Class("CCollectibleTrackerSystem",
                { { "_meta", 8, 0 }, { "_data", 0xC, 0 }, { "_collectiblesByType", 0x10, 0 },
                    { "_playedCombinationsBitMask", 0x18, 0 } });
            trackerDataClass = m.Class("CCollectibleTrackerSystemData", { { "_collectibles", 8, 0 } });
            accoladeSystemClass = m.Class("CAccoladeSystem", { { "_accoladeLists", 0x10, 0 } });
            accoladeClass = m.Class(
                "CAccolade", { { "_accoladeData", 8, 0 }, { "_goalProgress", 0xC, 0 }, { "_percentComplete", 0x14, 0 },
                                 { "_bitfieldStorage", 0x30, 0 }, { "_requirementsMet", 0x30, 0 },
                                 { "_active", 0x30, 1 }, { "_isComplete", 0x30, 2 } });
            accoladeDataClass = m.Class("CAccoladeData",
                { { "_questType", 0x18, 0 }, { "_accoladeGroup", 0x1C, 0 }, { "_bitfieldStorage", 0x34, 0 },
                    { "_starsToAward", 0x34, 0 }, { "_resetOnRequirementsLost", 0x34, 3 } });
            goalClass = m.Class("CAccoladeKillGoalData", { { "_numberOfCompletions", 8, 0 } });
            progressClass =
                m.Class("CAccoladeGoalProgress", { { "_accolade", 8, 0 }, { "_data", 0xC, 0 }, { "_progress", 0x10, 0 },
                                                     { "_percentComplete", 0x18, 0 } });

            zoneSystem = m.Object(zoneSystemClass, 0x20);
            trackerSystem = m.Object(trackerSystemClass, 0x30);
            accoladeSystem = m.Object(accoladeSystemClass, 0x30);
            const uint32_t other = m.Object(m.Class("CGameState", {}), 0x20);
            storage = m.Alloc(0x40);
            m.SetWord(storage + 36, RawList({ Handler(other), Handler(trackerSystem), Handler(zoneSystem) }));
        }

        uint32_t Handler(uint32_t object)
        {
            const uint32_t handler = m.Alloc(0x20);
            m.SetWord(handler + 12, object);
            return handler;
        }
        // The storage's own vector (count +8, items +20).
        uint32_t RawList(const std::vector<uint32_t>& items)
        {
            const uint32_t list = m.Alloc(0x20), data = m.Alloc(4 * uint32_t(items.size()) + 4);
            m.SetWord(list + 8, uint32_t(items.size()));
            m.SetWord(list + 20, data);
            for (size_t i = 0; i < items.size(); ++i)
                m.SetWord(data + 4 * uint32_t(i), items[i]);
            return list;
        }
        // A reflected list: _count, and _data a memory reference (its size, then its pointer).
        uint32_t List(const std::vector<uint32_t>& items)
        {
            const uint32_t list = m.Object(listClass, 0x20), data = m.Alloc(4 * uint32_t(items.size()) + 4);
            m.SetWord(list + 8, uint32_t(items.size()));
            m.SetWord(list + 0x10, 4 * uint32_t(items.size()));
            m.SetWord(list + 0x14, data);
            for (size_t i = 0; i < items.size(); ++i)
                m.SetWord(data + 4 * uint32_t(i), items[i]);
            return list;
        }
        uint32_t Tracker(uint32_t cls, bool collected, const char* ability = nullptr)
        {
            const uint32_t t = m.Object(cls, 0x70);
            m.SetByte(t + 0x2A, collected ? 1 : 0);
            if (ability != nullptr)
                m.SetWord(t + 0x48, m.String(ability));
            return t;
        }
        uint32_t Zone(
            const char* name, int32_t index, bool hub, std::vector<uint32_t> level = {}, uint32_t threeStarScore = 0)
        {
            const uint32_t zone = m.Object(zoneClass, 0xC0), save = m.Object(saveClass, 0x50);
            m.SetWord(zone + 8, m.String(name));
            m.SetWord(zone + 0x38, 0x10 | (hub ? 1 : 0));
            m.SetWord(zone + 0x60, uint32_t(index));
            m.SetWord(zone + 0x80, save);
            m.SetWord(zone + 0x94, threeStarScore);
            const uint32_t group = m.Object(groupClass, 0x20);
            m.SetWord(group + 8, List(level));
            m.SetWord(zone + 0x70, group);
            for (uint32_t field : { 0x14u, 0x20u, 0x28u, 0x2Cu, 0x34u, 0x38u, 0x40u, 0x44u })
                m.SetWord(save + field, 0xFFFFFFFF);
            SetFloat(zone + 0x88, 240.0f);
            m.SetWord(zone + 0xA0, 20000);
            m.SetWord(zone + 0xAC, 20000);
            return zone;
        }
        void SetFloat(uint32_t address, float value)
        {
            uint32_t bits;
            memcpy(&bits, &value, 4);
            m.SetWord(address, bits);
        }
        float GetFloat(uint32_t address) const
        {
            const uint32_t bits = m.Word(address);
            float value;
            memcpy(&value, &bits, 4);
            return value;
        }
        // An accolade of player 1: questType -1 for a challenge, else a Skylander's quest.
        uint32_t Accolade(int32_t questType, uint32_t stars, bool complete)
        {
            const uint32_t data = m.Object(accoladeDataClass, 0x40), accolade = m.Object(accoladeClass, 0x40);
            m.SetWord(data + 0x18, uint32_t(questType));
            m.SetWord(data + 0x1C, 1);
            m.SetByte(data + 0x34, uint8_t(0x70 | stars));
            m.SetWord(accolade + 8, data);
            m.SetByte(accolade + 0x30, complete ? 0x05 : 0x13);
            std::vector<uint32_t> goals;
            for (uint32_t target : { 12u, 1u })
            {
                const uint32_t goal = m.Object(goalClass, 0x20), progress = m.Object(progressClass, 0x20);
                m.SetWord(goal + 8, target);
                m.SetWord(progress + 8, accolade);
                m.SetWord(progress + 0xC, goal);
                m.SetWord(progress + 0x10, target == 12 ? 5 : 0);
                goals.push_back(progress);
            }
            m.SetWord(accolade + 0xC, List(goals));
            return accolade;
        }
        // The goal's progress (and its target) of the accolade's goal `i`.
        uint32_t GoalProgress(uint32_t accolade, uint32_t i) const
        {
            return m.Word(m.Word(m.Word(accolade + 0xC) + 0x14) + 4 * i) + 0x10;
        }
        void Accolades(const std::vector<uint32_t>& accolades)
        {
            m.SetWord(accoladeSystem + 0x10, List(accolades));
            m.SetWord(accoladeSystem + 0x14, List({}));
        }
        void Finish(const std::vector<uint32_t>& zones, const std::vector<std::vector<uint32_t>>& trackerLists)
        {
            m.SetWord(zoneSystem + 0xC, List(zones));
            std::vector<uint32_t> lists;
            for (const auto& list : trackerLists)
                lists.push_back(List(list));
            const uint32_t data = m.Object(trackerDataClass, 0x20);
            m.SetWord(data + 8, List(lists));
            m.SetWord(trackerSystem + 0xC, data);
        }
        uint32_t Save(uint32_t zone) const { return m.Word(zone + 0x80); }
        // The tracker system's raw table of inline vectors, one for each type.
        void ByType(const std::map<uint32_t, std::vector<uint32_t>>& types)
        {
            const uint32_t table = m.Alloc(CollectibleTypes * TypeVectorSize);
            for (const auto& [type, items] : types)
            {
                const uint32_t data = m.Alloc(4 * uint32_t(items.size()) + 4);
                for (size_t i = 0; i < items.size(); ++i)
                    m.SetWord(data + 4 * uint32_t(i), items[i]);
                m.SetWord(table + type * TypeVectorSize, uint32_t(items.size()));
                m.SetWord(table + type * TypeVectorSize + TypeVectorItems, data);
            }
            m.SetWord(trackerSystem + 0x10, table);
        }
        uint32_t Combinations(const std::vector<uint32_t>& words)
        {
            const uint32_t mask = m.Object(bitMaskClass, 0x20), data = m.Alloc(4 * uint32_t(words.size()) + 4);
            for (size_t i = 0; i < words.size(); ++i)
                m.SetWord(data + 4 * uint32_t(i), words[i]);
            m.SetWord(mask + 0x10, 4 * uint32_t(words.size()));
            m.SetWord(mask + 0x14, data);
            m.SetWord(mask + 0x18, 32 * uint32_t(words.size()));
            m.SetWord(trackerSystem + 0x18, mask);
            return data;
        }
    };

    void Systems()
    {
        World w;
        w.Finish({}, {});
        EXPECT(System(w.m, w.storage, "CZoneInfoSystem") == w.zoneSystem);
        EXPECT(System(w.m, w.storage, "CCollectibleTrackerSystem") == w.trackerSystem);
        EXPECT(System(w.m, w.storage, "CAccoladeSystem") == 0);
        EXPECT(System(w.m, 0, "CZoneInfoSystem") == 0);
    }

    void Zones()
    {
        World w;
        const uint32_t town = w.Zone("town/town_state1/town_state1", 2, true);
        const uint32_t turbo = w.Zone("turbozones/tb_flyer/tb_flyer", -1, false);
        w.Finish({ turbo, town }, {});
        EXPECT(Zone(w.m, w.zoneSystem, "town\\town_state1\\town_state1") == town);
        EXPECT(Zone(w.m, w.zoneSystem, "TurboZones\\TB_Flyer\\TB_Flyer") == turbo); // the game's own spelling
        EXPECT(Zone(w.m, w.zoneSystem, "town\\town_state1") == 0);
        EXPECT(Zone(w.m, w.zoneSystem, "") == 0);
        EXPECT(IsHub(w.m, town));
        EXPECT(!IsHub(w.m, turbo));
        EXPECT(!IsHub(w.m, 0));
    }

    void Completes()
    {
        World w;
        const uint32_t chestOpen = w.Tracker(w.chestClass, false), chestDone = w.Tracker(w.chestClass, true);
        const uint32_t tutorial = w.Zone("tutorial/tutorial_a/tutorial_a", 0, false);
        const uint32_t town = w.Zone("town/town_state1/town_state1", 2, true);
        const uint32_t glade = w.Zone("wildwoods/ww1/ww1", 3, false, { chestOpen, chestDone });
        const uint32_t finale = w.Zone("finale/finale01/finale01", 29, false);
        const uint32_t lastTown = w.Zone("town/town_state13/town_state13", 30, true);
        const uint32_t bonus = w.Zone("heroicchallenges/hc_wildwoods_01/hc_wildwoods_01", -1, false, {}, 5000);
        const uint32_t turbo = w.Zone("turbozones/tb_flyer/tb_flyer", -1, false);
        const uint32_t staging = w.Zone("turbozones/tb_flyer_staging/tb_flyer_staging", -1, false);
        const uint32_t pack = w.Zone("adventurepacks/ap_sheepwreck_01/ap_sheepwreck_01", -2, false);
        const uint32_t arena = w.Zone("multiplayer/survival/survival_barrens/survival_barrens", -1, false);
        const uint32_t ringOut = w.Zone("multiplayer/ringout/ringout_barrens/ringout_barrens", -1, false);
        w.m.SetWord(turbo + 0x38, 0x30);
        w.m.SetWord(arena + 0xA0, 80000);
        w.m.SetWord(arena + 0xAC, 90000);
        w.m.SetWord(w.Save(arena) + 0x3C, 1);     // one team star already
        w.m.SetWord(w.Save(arena) + 0x40, 95000); // a team score past three stars
        w.m.SetWord(w.Save(glade) + 0x18, 2);     // two time attack stars
        w.m.SetWord(w.Save(glade) + 0x1C, 200 * 8192); // a time better than three stars (240 s)
        w.m.SetWord(w.Save(finale) + 0x1C, 400 * 8192);
        w.m.SetWord(w.Save(pack) + 0x1C, 0xFFFFFFFF); // no time
        w.m.SetWord(w.Save(glade) + 0xC, 1);    // one star already
        w.m.SetWord(w.Save(glade) + 0x14, 2);   // done on Hard
        w.m.SetWord(w.Save(bonus) + 0x28, 9000); // a score past three stars
        const uint32_t gem = w.Tracker(w.gemClass, false, "Supply Drop");
        const uint32_t oldGem = w.Tracker(w.gemClass, false, "");
        const uint32_t hat = w.Tracker(w.chestClass, false), magic = w.Tracker(w.magicClass, false);
        w.Finish({ tutorial, town, glade, finale, lastTown, bonus, turbo, staging, pack, arena, ringOut },
            { { gem, oldGem }, { hat }, { magic } });
        const uint32_t toy = w.Tracker(w.toyClass, false), owned = w.Tracker(w.toyClass, true);
        w.ByType({ { 5, { hat } }, { 11, { gem, oldGem } }, { 17, { toy, owned } }, { 18, { magic } } });
        const uint32_t combinations = w.Combinations({ 0x00000001, 0 });
        const uint32_t challenge = w.Accolade(-1, 2, false), won = w.Accolade(-1, 3, true),
                       quest = w.Accolade(0, 1, false);
        w.Accolades({ challenge, won, quest });

        uint32_t chapters = 0;
        EXPECT(ChaptersDone(w.m, w.zoneSystem, &chapters) == 1); // the glade
        EXPECT(chapters == 3);

        const Result r = Complete(w.m, w.zoneSystem, w.trackerSystem, w.accoladeSystem, 3);
        EXPECT(r.farthestIndex == 30);
        EXPECT(r.lastHubIndex == 30);
        EXPECT(r.chapters == 4); // the three, and the adventure pack's
        // Story 3+2+3+3, time attack 3+1+3+3, score 3+3+3+3, bonus 3, Swap Zone 3, arena 3+2, the challenge 2.
        EXPECT(r.newStars == 11 + 10 + 12 + 3 + 3 + 5 + 2);
        EXPECT(r.bonusMissions == 1);
        EXPECT(r.swapZones == 1);
        EXPECT(r.arenas == 1);
        EXPECT(r.challenges == 1);
        EXPECT(r.collectibles == 4); // the open chest, the soul gem, the hat, the magic item
        EXPECT(r.toys == 1);         // only in the table of types
        EXPECT(r.combinations == 63);
        EXPECT(w.m.Word(combinations) == 0xFFFFFFFF && w.m.Word(combinations + 4) == 0xFFFFFFFF);
        EXPECT(ChaptersDone(w.m, w.zoneSystem) == 3);

        for (uint32_t zone : { tutorial, glade, finale, pack })
        {
            EXPECT(w.m.Word(w.Save(zone) + 0xC) == ChapterStars);
            EXPECT(w.m.Word(w.Save(zone) + 0x10) == ChapterPercent);
            EXPECT(w.m.Word(w.Save(zone) + 0x14) == 3);
            EXPECT(w.m.Word(w.Save(zone) + 0x18) == ModeStars);
            EXPECT(w.m.Word(w.Save(zone) + 0x20) == 3);
            EXPECT(w.m.Word(w.Save(zone) + 0x24) == ModeStars);
            EXPECT(w.m.Word(w.Save(zone) + 0x2C) == 3);
        }
        EXPECT(w.m.Word(w.Save(tutorial) + 0x1C) == 240 * 8192); // no time yet: the three-star time, in 1/8192 s
        EXPECT(w.m.Word(w.Save(pack) + 0x1C) == 240 * 8192);
        EXPECT(w.m.Word(w.Save(glade) + 0x1C) == 200 * 8192);    // a better time kept
        EXPECT(w.m.Word(w.Save(finale) + 0x1C) == 240 * 8192);   // a slower one brought to three stars
        EXPECT(w.m.Word(w.Save(tutorial) + 0x28) == 0);         // three stars at a score of 0 (the zone's own)
        EXPECT(w.m.Word(w.Save(town) + 0x14) == 0xFFFFFFFF);
        EXPECT(w.m.Word(w.Save(town) + 0xC) == 0);
        EXPECT(w.m.Word(w.Save(bonus) + 0x24) == ModeStars);
        EXPECT(w.m.Word(w.Save(bonus) + 0x28) == 9000);
        EXPECT(w.m.Word(w.Save(bonus) + 0x2C) == 3);
        EXPECT(w.m.Word(w.Save(bonus) + 0x14) == 0xFFFFFFFF);
        EXPECT(w.m.Word(w.Save(turbo) + 0xC) == ChapterStars); // a Swap Zone's stars
        EXPECT(w.m.Word(w.Save(turbo) + 0x10) == ChapterPercent);
        EXPECT(w.m.Word(w.Save(turbo) + 0x14) == 3);
        EXPECT(w.m.Word(w.Save(turbo) + 0x24) == 0);
        EXPECT(w.m.Word(w.Save(staging) + 0xC) == 0);
        EXPECT(w.m.Word(w.Save(staging) + 0x14) == 0xFFFFFFFF);
        EXPECT(w.m.Word(w.Save(arena) + 0x30) == ModeStars);
        EXPECT(w.m.Word(w.Save(arena) + 0x34) == 80000);
        EXPECT(w.m.Word(w.Save(arena) + 0x38) == 3);
        EXPECT(w.m.Word(w.Save(arena) + 0x3C) == ModeStars);
        EXPECT(w.m.Word(w.Save(arena) + 0x40) == 95000);
        EXPECT(w.m.Word(w.Save(arena) + 0x44) == 3);
        EXPECT(w.m.Byte(w.Save(arena) + 0x48) == 1);
        EXPECT(w.m.Word(w.Save(arena) + 0xC) == 0);
        EXPECT(w.m.Word(w.Save(ringOut) + 0x30) == 0);
        EXPECT(w.m.Byte(w.Save(ringOut) + 0x48) == 0);

        EXPECT(w.m.Byte(challenge + 0x30) == 0x15); // complete, no longer active
        EXPECT(w.m.Byte(won + 0x30) == 0x05);
        EXPECT(w.m.Byte(quest + 0x30) == 0x13); // a quest stays with its figure
        // The slot saves a challenge as its goals' progress: at their targets, a load finds it complete.
        EXPECT(w.m.Word(w.GoalProgress(challenge, 0)) == 12);
        EXPECT(w.m.Word(w.GoalProgress(challenge, 1)) == 1);
        EXPECT(w.GetFloat(w.GoalProgress(challenge, 0) + 8) == 1.0f);
        EXPECT(w.GetFloat(challenge + 0x14) == 1.0f);
        EXPECT(w.m.Word(w.GoalProgress(quest, 0)) == 5);
        EXPECT(w.m.Word(w.GoalProgress(won, 0)) == 5); // a challenge done already is left as the game has it

        for (uint32_t t : { chestOpen, chestDone, gem, hat, magic, toy, owned })
            EXPECT(w.m.Byte(t + 0x2A) == 1);
        EXPECT(w.m.Byte(oldGem + 0x2A) == 0);

        // A second time finds nothing left.
        const Result again = Complete(w.m, w.zoneSystem, w.trackerSystem, w.accoladeSystem, 3);
        EXPECT(again.chapters == 4);
        EXPECT(again.challenges == 0);
        EXPECT(again.newStars == 0);
        EXPECT(again.collectibles == 0);
        EXPECT(again.toys == 0 && again.combinations == 0);
    }

    void BonusScoreRaised()
    {
        World w;
        const uint32_t bonus = w.Zone("heroicchallenges/hc_barrens_01/hc_barrens_01", -1, false, {}, 200000);
        w.m.SetWord(w.Save(bonus) + 0x28, 1234);
        w.Finish({ bonus }, {});
        Complete(w.m, w.zoneSystem, w.trackerSystem, 0, 0);
        EXPECT(w.m.Word(w.Save(bonus) + 0x28) == 200000);
    }

    void NothingFound()
    {
        World w;
        w.Finish({}, {});
        const Result r = Complete(w.m, 0, 0, 0, 0);
        EXPECT(r.chapters == 0 && r.collectibles == 0 && r.farthestIndex == -1 && r.lastHubIndex == -1);
    }
}

int main()
{
    Systems();
    Zones();
    Completes();
    BonusScoreRaised();
    NothingFound();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
