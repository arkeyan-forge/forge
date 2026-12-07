// The hero as ARKEYAN_HERO_POSITION finds it (engines/alchemy/hero_position.h), on a fake guest memory: the actor
// class's metadata (its fields by name), getMeta and vtable; a hero, its weapon, its unused copy, a level actor named as a figure, other actors, an object of
// another class with a hero's name; the name's borrowed mark. No game data: ./ArkeyanHeroPositionTest
#include "hero_position.h"
#include <bit>
#include <cstdio>
#include <map>
#include <string>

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

    class FakeMemory final : public classmeta::Memory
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
        void Set(uint32_t address, uint32_t value) { m_words[address] = value; }
        void SetFloat(uint32_t address, float value) { Set(address, std::bit_cast<uint32_t>(value)); }
        uint32_t String(const std::string& text)
        {
            const uint32_t address = m_next;
            m_next += 0x40;
            m_texts[address] = text;
            return address;
        }
        // A class: its metadata (name at +8), the global holding it, getMeta ("lis r11; lwz r3,lo(r11); blr") and a
        // vtable whose first entry is it.
        uint32_t Class(const char* name)
        {
            const uint32_t meta = 0x40000000 + 0x100 * m_classes;
            Set(meta + 8, String(name));
            const char* fields[] = { "_name", "_activityState", "_currentMatrix" };
            const uint32_t offsets[] = { Name, Activity, Matrix };
            const uint32_t data = meta + 0x40;
            Set(data - 4, 4 * 3);
            Set(meta + 0x14, data);
            for (uint32_t i = 0; i < 3; ++i)
            {
                const uint32_t field = 0x48000000 + 0x40 * m_fields++;
                Set(field + 0x10, offsets[i] << 16);
                Set(field + 0x1C, String(fields[i]));
                Set(data + 4 * i, field);
            }
            const uint32_t global = 0x83120000 + 4 * m_classes;
            Set(global, meta);
            const uint32_t code = 0x82800000 + 16 * m_classes;
            Set(code, 0x3D600000 | ((global + 0x8000) >> 16)); // lis r11,high
            Set(code + 4, 0x806B0000 | uint16_t(global & 0xFFFF)); // lwz r3,low(r11)
            Set(code + 8, 0x4E800020); // blr
            const uint32_t vtable = 0x82070000 + 0x40 * m_classes;
            Set(vtable, code);
            m_classes++;
            return vtable;
        }
        static constexpr uint32_t Name = 0x08, Activity = 0x54, Matrix = 0x3C;
        uint32_t Entity(
            uint32_t vtable, const std::string& name, bool borrowed, uint32_t activity, float x, float y, float z)
        {
            const uint32_t object = 0x30000000 + 0x200 * m_objects++;
            Set(object, vtable);
            Set(object + Name, String(name) | (borrowed ? 1u : 0u));
            Set(object + Activity, activity);
            SetFloat(object + Matrix, x);
            SetFloat(object + Matrix + 4, y);
            SetFloat(object + Matrix + 8, z);
            return object;
        }

    private:
        std::map<uint32_t, uint32_t> m_words;
        std::map<uint32_t, std::string> m_texts;
        uint32_t m_next = 0x50000000, m_classes = 0, m_objects = 0, m_fields = 0;
    };
}

int main()
{
    FakeMemory memory;
    const uint32_t actor = memory.Class("tfbActorInfo");
    const uint32_t other = memory.Class("ActorWaypoint");
    const std::vector<uint32_t> vtables = classmeta::Vtables(memory, 0x82000000, 0x83000000, heroposition::ActorClass);
    EXPECT(vtables.size() == 1 && vtables[0] == actor);

    const uint32_t hero = memory.Entity(actor, "014_Example", true, 0, 31.5f, 44.75f, -88.25f);
    const heroposition::Fields fields = heroposition::FieldsOf(memory, hero);
    EXPECT(fields.found && fields.name == FakeMemory::Name && fields.activity == FakeMemory::Activity &&
           fields.position == FakeMemory::Matrix);
    const uint32_t plainName = memory.Entity(actor, "123_Other", false, 0, 0, 0, 0);
    const uint32_t prop = memory.Entity(actor, "014_ExampleWeapon", true, 1, 0, 0, 0);
    const uint32_t copy = memory.Entity(actor, "014_Example", true, 5, 0, 0, 0);
    const uint32_t levelActor = memory.Entity(actor, "213_Intro_Example", true, 5, 0, 0, 0);
    const uint32_t enemy = memory.Entity(actor, "Chompy_Example(4)", true, 0, 0, 0, 0);
    const uint32_t shortName = memory.Entity(actor, "014_", true, 0, 0, 0, 0);
    const uint32_t notActor = memory.Entity(other, "014_Example", true, 0, 0, 0, 0);
    EXPECT(heroposition::IsHero(memory, hero, vtables, fields));
    EXPECT(heroposition::IsHero(memory, plainName, vtables, fields));
    EXPECT(!heroposition::IsHero(memory, prop, vtables, fields));
    EXPECT(!heroposition::IsHero(memory, copy, vtables, fields));
    EXPECT(!heroposition::IsHero(memory, levelActor, vtables, fields));
    EXPECT(!heroposition::IsHero(memory, enemy, vtables, fields));
    EXPECT(!heroposition::IsHero(memory, shortName, vtables, fields));
    EXPECT(!heroposition::IsHero(memory, notActor, vtables, fields));
    EXPECT(!heroposition::IsHero(memory, 0x30F00000, vtables, fields)); // freed: nothing there
    EXPECT(!heroposition::IsHero(memory, hero, {}, fields)); // before the classes are registered
    EXPECT(!heroposition::IsHero(memory, hero, vtables, {})); // a class without those fields
    EXPECT(!heroposition::FieldsOf(memory, 0x30F00000).found); // not an Alchemy object

    const heroposition::Position at = heroposition::Of(memory, hero, fields);
    EXPECT(at.x == 31.5f && at.y == 44.75f && at.z == -88.25f);

    printf("%d of %d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
