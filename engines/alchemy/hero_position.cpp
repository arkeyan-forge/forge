// ARKEYAN_HERO_POSITION=1: "[hero] x y z" in the log, at most 4 times a second and only when the hero moved
// (hero_position.h). A thread of its own reads guest memory: nothing runs in the game's frame, and nothing at all when
// the variable is unset.
#include "hero_position.h"
#include "game.h"
#include "host/env.h"
#include "memory.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace
{
    constexpr uint32_t ImageBegin = 0x82000000, ImageEnd = 0x83000000;

    class GuestMemory final : public classmeta::Memory
    {
    public:
        uint32_t Word(uint32_t address) const override
        {
            return Ok(address, 4) && (address & 3) == 0 ? g_memory.Read<uint32_t>(address) : 0;
        }
        std::string_view Text(uint32_t address) const override
        {
            if (!Ok(address, 64))
                return {};
            const char* chars = static_cast<const char*>(g_memory.Translate(address));
            const size_t length = strnlen(chars, 64);
            return length < 64 ? std::string_view(chars, length) : std::string_view();
        }

    private:
        static bool Ok(uint32_t address, uint32_t size)
        {
            return address >= 0x10000 && uint64_t(address) + size <= 0xE0000000ull;
        }
    };

    uint32_t FindHero(const GuestMemory& memory, const std::vector<uint32_t>& vtables, heroposition::Fields& fields)
    {
        uint32_t hero = 0;
        for (GuestHeap* heap : { &g_virtualHeap4K, &g_virtualHeap64K, &g_physicalHeap })
            heap->ForEachAllocation([&](uint32_t base, uint32_t size) {
                const uint32_t begin = heap == &g_physicalHeap ? 0xA0000000u | base : base;
                for (uint32_t address = begin; hero == 0 && address + 4 <= begin + size; address += 4)
                {
                    const uint32_t word = g_memory.Read<uint32_t>(address);
                    if (std::find(vtables.begin(), vtables.end(), word) == vtables.end())
                        continue;
                    if (!fields.found)
                        fields = heroposition::FieldsOf(memory, address);
                    if (heroposition::IsHero(memory, address, vtables, fields))
                        hero = address;
                }
            });
        return hero;
    }

    void Watch()
    {
        using namespace std::chrono;
        GuestMemory memory;
        std::vector<uint32_t> vtables;
        heroposition::Fields fields;
        uint32_t hero = 0;
        heroposition::Position shown{ NAN, NAN, NAN };
        auto lastScan = steady_clock::now() - seconds(10);
        for (;;)
        {
            std::this_thread::sleep_for(milliseconds(250));
            if (g_memory.base == nullptr || game::InMenuLevel())
            {
                hero = 0;
                continue;
            }
            if (hero == 0 || !heroposition::IsHero(memory, hero, vtables, fields))
            {
                hero = 0;
                if (steady_clock::now() - lastScan < seconds(2)) // a scan of every heap takes ~0.1 s
                    continue;
                lastScan = steady_clock::now();
                if (vtables.empty())
                    vtables = classmeta::Vtables(memory, ImageBegin, ImageEnd, heroposition::ActorClass);
                if (vtables.empty() || (hero = FindHero(memory, vtables, fields)) == 0)
                    continue;
                fprintf(stderr, "[hero] %s at %08X\n",
                    std::string(memory.Text(memory.Word(hero + fields.name) & ~1u)).c_str(), hero);
            }
            const heroposition::Position at = heroposition::Of(memory, hero, fields);
            if (at.x == shown.x && at.y == shown.y && at.z == shown.z)
                continue;
            shown = at;
            fprintf(stderr, "[hero] %.2f %.2f %.2f\n", at.x, at.y, at.z);
        }
    }

    const struct Start
    {
        Start()
        {
            if (const char* on = arkeyanenv::Get("ARKEYAN_HERO_POSITION"); on != nullptr && strcmp(on, "1") == 0)
                std::thread(Watch).detach();
        }
    } g_start;
}
