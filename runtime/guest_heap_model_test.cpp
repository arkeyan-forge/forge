// GuestHeap against a reference model (forge issue #509): seeded runs of allocs and frees must give the same bases,
// sizes and byte count as a page-by-page first fit, blocks never overlap, freed neighbours merge, a double free does
// nothing, a full heap refuses, and several threads at once keep the heap consistent.
// usage: ArkeyanGuestHeapModelTest
#include "memory.h"
#include "platform/platform.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <thread>
#include <vector>

uint8_t* PlatformReserveMemory(size_t) { return nullptr; }
bool PlatformProtectNoAccess(void*, size_t) { return true; }

namespace
{
    int g_failures = 0;
    uint32_t g_seed = 0;
    int g_step = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d (seed %u, step %d): %s\n", __LINE__, g_seed, g_step, #condition);            \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    constexpr uint32_t Page = 0x1000;
    constexpr uint32_t Begin = 0x10000;
    constexpr uint32_t End = 0x210000; // 512 pages

    // Free (zeroed by Free) pages read zero; a live block holds its tag in every byte.
    bool Filled(uint32_t base, uint32_t size, uint8_t value)
    {
        const uint8_t* bytes = static_cast<uint8_t*>(g_memory.Translate(base));
        for (uint32_t i = 0; i < size; i++)
            if (bytes[i] != value)
                return false;
        return true;
    }

    struct Model
    {
        std::vector<bool> used = std::vector<bool>((End - Begin) / Page);
        std::map<uint32_t, uint32_t> blocks; // base -> size
        std::map<uint32_t, uint8_t> tags;
        uint64_t usedBytes = 0;

        bool PagesFree(uint64_t base, uint64_t size) const
        {
            if (base < Begin || base + size > End)
                return false;
            for (uint64_t page = base; page < base + size; page += Page)
                if (used[(page - Begin) / Page])
                    return false;
            return true;
        }

        uint32_t Alloc(uint32_t size, uint32_t align, uint32_t address, uint32_t minAddress, uint32_t maxAddress) const
        {
            size = RoundToPages(size, Page);
            if (size == 0)
                return 0;
            if (address != 0)
                return PagesFree(address, size) && uint64_t(address) + size - 1 <= maxAddress ? address : 0;
            const uint64_t step = align > Page ? align : Page;
            for (uint64_t base = (std::max(Begin, minAddress) + step - 1) / step * step; base + size <= End;
                base += step)
                if (PagesFree(base, size))
                    return base + size - 1 <= maxAddress ? uint32_t(base) : 0;
            return 0;
        }

        void Take(uint32_t base, uint32_t size, bool value)
        {
            for (uint32_t page = base; page < base + size; page += Page)
                used[(page - Begin) / Page] = value;
        }

        // The block containing `address`, else the next one (`containing` false), else none.
        std::map<uint32_t, uint32_t>::const_iterator AtOrAfter(uint32_t address) const
        {
            auto it = blocks.upper_bound(address);
            if (it != blocks.begin() && address < std::prev(it)->first + std::prev(it)->second)
                return std::prev(it);
            return it;
        }
    };

    uint32_t PageIn(std::mt19937& rng, uint32_t low, uint32_t high) // a page-aligned address in [low, high)
    {
        return low + std::uniform_int_distribution<uint32_t>(0, (high - low) / Page - 1)(rng) * Page;
    }

    void CheckAgainst(const GuestHeap& heap, const Model& model, std::mt19937& rng)
    {
        CHECK(heap.UsedBytes() == model.usedBytes);
        std::map<uint32_t, uint32_t> actual;
        heap.ForEachAllocation([&](uint32_t base, uint32_t size) { actual.emplace(base, size); });
        CHECK(actual == model.blocks);

        const uint32_t address = std::uniform_int_distribution<uint32_t>(Begin - Page, End + Page)(rng);
        const auto at = model.AtOrAfter(address);
        const bool inside = at != model.blocks.end() && address >= at->first;
        uint32_t size = 0;
        CHECK(heap.FindAllocation(address, &size) == (inside ? at->first : 0));
        CHECK(!inside || size == at->second);
        size = 0;
        CHECK(heap.NextAllocation(address, &size) == (at != model.blocks.end() ? at->first : 0));
        CHECK(at == model.blocks.end() || size == at->second);
        const uint32_t length = std::uniform_int_distribution<uint32_t>(1, 3 * Page)(rng);
        CHECK(
            heap.Holds(address, length) == (inside && uint64_t(address) + length <= uint64_t(at->first) + at->second));
    }

    void SeededRun(uint32_t seed, int steps)
    {
        g_seed = seed;
        std::mt19937 rng(seed);
        memset(g_memory.Translate(Begin), 0, End - Begin); // the run before left its blocks tagged
        GuestHeap heap(Begin, End, Page);
        Model model;
        uint8_t nextTag = 1;
        const int failuresBefore = g_failures;
        auto pick = [&](int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); };

        for (g_step = 0; g_step < steps && g_failures == failuresBefore; g_step++)
        {
            const int op = pick(100);
            if (op < 55 || model.blocks.empty())
            {
                uint32_t size = std::uniform_int_distribution<uint32_t>(1, 8 * Page)(rng);
                if (pick(50) == 0)
                    size = End - Begin - pick(3) * Page; // near the whole heap
                uint32_t align = 0, address = 0, minAddress = 0, maxAddress = UINT32_MAX;
                if (op < 10) // an exact address: free, partly used, or outside the heap
                    address = PageIn(rng, Page, End + 16 * Page);
                else
                {
                    if (pick(2) == 0)
                        align = Page << pick(5); // up to 16 pages
                    if (pick(5) == 0)
                        minAddress = PageIn(rng, 0, End);
                    if (pick(5) == 0)
                        maxAddress = PageIn(rng, Begin, End + Page) - 1;
                }

                const uint32_t expected = model.Alloc(size, align, address, minAddress, maxAddress);
                const uint32_t base = heap.Alloc(size, align, address, minAddress, maxAddress);
                CHECK(base == expected);
                if (base != 0 && base == expected)
                {
                    const uint32_t rounded = RoundToPages(size, Page);
                    CHECK(Filled(base, rounded, 0)); // fresh, or zeroed by the Free before
                    CHECK(base % (align > Page ? align : Page) == 0);
                    memset(g_memory.Translate(base), nextTag, rounded);
                    model.Take(base, rounded, true);
                    model.blocks.emplace(base, rounded);
                    model.tags.emplace(base, nextTag);
                    model.usedBytes += rounded;
                    nextTag = nextTag == 255 ? 1 : nextTag + 1;
                }
            }
            else
            {
                auto it = std::next(model.blocks.begin(), pick(int(model.blocks.size())));
                const auto [base, size] = *it;
                if (op < 90)
                {
                    CHECK(Filled(base, size, model.tags[base])); // no other block wrote over it
                    CHECK(heap.Free(base) == size);
                    model.Take(base, size, false);
                    model.blocks.erase(it);
                    model.tags.erase(base);
                    model.usedBytes -= size;
                    CHECK(heap.Free(base) == 0); // a double free changes nothing
                }
                else if (size > Page)
                    CHECK(heap.Free(base + Page * (1 + pick(int(size / Page) - 1))) == 0); // inside, not the base
                else
                    CHECK(heap.Free(End + Page) == 0); // outside the heap
            }
            CheckAgainst(heap, model, rng);
        }
    }

    void FullHeap()
    {
        g_seed = 0;
        g_step = 0;
        GuestHeap heap(Begin, End, Page);
        CHECK(heap.Alloc(End - Begin) == Begin);
        const uint64_t used = heap.UsedBytes();
        CHECK(used == End - Begin);
        CHECK(heap.Alloc(1) == 0);
        CHECK(heap.Alloc(Page, 0, End - Page) == 0);
        CHECK(heap.UsedBytes() == used);
        CHECK(heap.Free(Begin) == End - Begin);

        // Freed in an order that leaves holes until the end: they must merge back into one heap-sized block.
        std::vector<uint32_t> bases;
        for (uint32_t base; (base = heap.Alloc(3 * Page)) != 0;)
            bases.push_back(base);
        CHECK(heap.Alloc(End - Begin) == 0);
        for (size_t i = 0; i < bases.size(); i += 2)
            CHECK(heap.Free(bases[i]) == 3 * Page);
        for (size_t i = 1; i < bases.size(); i += 2)
            CHECK(heap.Free(bases[i]) == 3 * Page);
        CHECK(heap.UsedBytes() == 0);
        CHECK(heap.Alloc(End - Begin) == Begin);
    }

    void Threads()
    {
        g_seed = 0;
        g_step = 0;
        memset(g_memory.Translate(Begin), 0, End - Begin);
        GuestHeap heap(Begin, End, Page);
        constexpr int ThreadCount = 4;
        std::vector<std::map<uint32_t, uint32_t>> live(ThreadCount);
        std::vector<int> bad(ThreadCount);
        std::vector<std::thread> threads;
        for (int t = 0; t < ThreadCount; t++)
            threads.emplace_back([&, t] {
                std::mt19937 rng(1000 + t);
                const uint8_t tag = uint8_t(t + 1);
                for (int i = 0; i < 3000; i++)
                {
                    if (live[t].empty() || rng() % 2 == 0)
                    {
                        const uint32_t size = (1 + rng() % 4) * Page;
                        const uint32_t base = heap.Alloc(size, rng() % 2 ? 0 : 2 * Page);
                        if (base == 0)
                            continue;
                        bad[t] += !Filled(base, size, 0);
                        memset(g_memory.Translate(base), tag, size);
                        live[t].emplace(base, size);
                    }
                    else
                    {
                        auto it = std::next(live[t].begin(), rng() % live[t].size());
                        bad[t] += !Filled(it->first, it->second, tag);
                        bad[t] += heap.Free(it->first) != it->second;
                        live[t].erase(it);
                    }
                }
            });
        for (auto& thread : threads)
            thread.join();

        std::map<uint32_t, uint32_t> expected;
        for (int t = 0; t < ThreadCount; t++)
        {
            CHECK(bad[t] == 0);
            for (const auto& [base, size] : live[t])
            {
                CHECK(Filled(base, size, uint8_t(t + 1)));
                expected.emplace(base, size);
            }
        }
        std::map<uint32_t, uint32_t> actual;
        heap.ForEachAllocation([&](uint32_t base, uint32_t size) { actual.emplace(base, size); });
        CHECK(actual == expected);
        uint64_t total = 0, end = 0;
        for (const auto& [base, size] : actual)
        {
            CHECK(base >= end); // no overlap
            end = uint64_t(base) + size;
            total += size;
        }
        CHECK(heap.UsedBytes() == total);
    }
}

int main()
{
    std::vector<uint8_t> memory(End);
    g_memory.base = memory.data(); // Free zeroes the block through it

    for (uint32_t seed : { 1u, 2u, 3u, 509u, 0xC0FFEEu })
        SeededRun(seed, 5000);
    FullHeap();
    Threads();

    if (g_failures == 0)
        printf("GuestHeap model: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
