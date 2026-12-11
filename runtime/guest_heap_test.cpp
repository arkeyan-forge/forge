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

    if (g_failures == 0)
        printf("GuestHeap: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
