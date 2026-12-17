// GuestHeap::Holds, the check NtAllocateVirtualMemory makes before committing pages of an earlier reservation (forge
// issue #499). usage: ArkeyanGuestHeapTest
#include "memory.h"
#include "platform/platform.h"
#include <cstdio>

uint8_t* PlatformReserveMemory(size_t) { return nullptr; }
bool PlatformProtectNoAccess(void*, size_t) { return true; }

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int main()
{
    GuestHeap heap(0x00010000, 0x40000000, 0x1000);
    const uint32_t base = 0x00100000;
    CHECK(heap.Alloc(0x1000, 0, base) == base);

    // A 4 KB reservation: a commit of 4 KB at its base fits, one of 8 KB runs past it.
    CHECK(heap.Holds(base, 0x1000));
    CHECK(heap.Holds(base + 0x800, 0x800));
    CHECK(!heap.Holds(base, 0x2000));
    CHECK(!heap.Holds(base + 0x800, 0x1000));
    CHECK(!heap.Holds(base, 0x100001000ull)); // 4 GB + 4 KB, which wraps to 4 KB in 32 bits

    // The next allocation, right after it, does not make the 8 KB range one allocation.
    CHECK(heap.Alloc(0x1000, 0, base + 0x1000) == base + 0x1000);
    CHECK(!heap.Holds(base, 0x2000));
    CHECK(!heap.Holds(0x00200000, 0x1000)); // nothing there

    // Page rounding near 4 GB (MmAllocatePhysicalMemoryEx, forge issue #501): sizes past it are refused, not wrapped.
    for (uint32_t page : { 0x1000u, 0x10000u, 0x1000000u })
    {
        CHECK(RoundToPages(0, page) == 0);
        CHECK(RoundToPages(1, page) == page);
        CHECK(RoundToPages(page + 1, page) == 2 * page);
        CHECK(RoundToPages(0x100000000ull - page, page) == 0x100000000ull - page);
        CHECK(RoundToPages(0x100000000ull - page + 1, page) == 0);
        CHECK(RoundToPages(UINT32_MAX, page) == 0);
    }
    CHECK(RoundToPages(0xFFFFF000ull + 0x1000, 0x1000) == 0); // the 0xE0000000 window's extra page

    // Alloc inside [minAddress, maxAddress], MmAllocatePhysicalMemoryEx's bounds (forge issue #500).
    GuestHeap bounded(0x10000, 0x40000, 0x1000);
    CHECK(bounded.Alloc(0x8000) == 0x10000);
    const uint64_t used = bounded.UsedBytes();
    CHECK(bounded.Alloc(0x1000, 0, 0, 0, 0x17FFF) == 0); // every free page lies above the maximum
    CHECK(bounded.Alloc(0x2000, 0, 0, 0, 0x18FFF) == 0); // the block would end past it
    CHECK(bounded.UsedBytes() == used); // a refusal reserves nothing
    CHECK(bounded.Alloc(0x1000, 0x4000, 0, 0x19001, 0x3FFFF) == 0x1C000); // the minimum, then the alignment
    CHECK(bounded.Alloc(0x1000, 0, 0, 0, 0x18FFF) == 0x18000); // the last byte on the maximum
    CHECK(bounded.Alloc(0x1000, 0, 0, 0x1C000, 0x1CFFF) == 0); // no room between the bounds
    CHECK(bounded.Alloc(0x1000) == 0x19000); // no bounds: first fit

    // Every allocation and free tells the online state check its plan is old; a refusal does not.
    {
        const uint64_t before = g_allocationChanges.load();
        CHECK(bounded.Alloc(0x1000) != 0);
        CHECK(g_allocationChanges.load() == before + 1);
        CHECK(bounded.Alloc(0x100000) == 0);
        CHECK(bounded.Free(0x12345000) == 0);
        CHECK(g_allocationChanges.load() == before + 1);
    }

    // Freeing physical memory zeroes the block through its window, not the virtual block with the same number (forge
    // issue #512): the two heaps cover the same numbers, as g_virtualHeap4K and g_physicalHeap do.
    {
        static uint8_t guest[0x8000];
        g_memory.base = guest;
        const uint32_t window = 0x4000;
        GuestHeap virtualHeap(0x1000, 0x3000, 0x1000);
        GuestHeap physicalHeap(0x1000, 0x3000, 0x1000);
        CHECK(virtualHeap.Alloc(0x1000) == 0x1000);
        CHECK(physicalHeap.Alloc(0x1000) == 0x1000);
        g_memory.Write<uint32_t>(0x1000, 0x7A67u);
        g_memory.Write<uint32_t>(window | 0x1000, 0x7A67u);
        CHECK(physicalHeap.Free(0x1000, window) == 0x1000);
        CHECK(g_memory.Read<uint32_t>(0x1000) == 0x7A67u);
        CHECK(g_memory.Read<uint32_t>(window | 0x1000) == 0);
        CHECK(virtualHeap.Free(0x1000) == 0x1000);
        CHECK(g_memory.Read<uint32_t>(0x1000) == 0); // the virtual heaps have no window
        g_memory.base = nullptr;
    }

    // Alignments and addresses the heap cannot honour are refused (forge issue #507).
    GuestHeap aligned(0x1000, 0x100000, 0x1000);
    CHECK(aligned.Alloc(0x1000, 0x1900, 0, 0x1100) == 0); // not a power of two
    CHECK(aligned.Alloc(0x1000, 0, 0x2800) == 0); // an explicit address inside a page
    CHECK(aligned.UsedBytes() == 0);
    CHECK(aligned.Alloc(0x1000, 0, 0, 0x1100) == 0x2000); // the minimum rounded up to a page
    CHECK(aligned.Alloc(0x1000, 0x4000, 0, 0x1100) == 0x4000);

    if (g_failures == 0)
        printf("GuestHeap: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
