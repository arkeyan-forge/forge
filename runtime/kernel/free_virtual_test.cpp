// What NtFreeVirtualMemory answers for each call (kernel/free_virtual.h). usage: ArkeyanFreeVirtualTest
#include "kernel/free_virtual.h"
#include <cstdio>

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
    using namespace kernel;
    constexpr uint32_t Base = 0x40010000, Size = 0x30000, Page = 0x10000;

    // A valid release of the whole block, by size 0 or by its own size.
    FreeCheck check = CheckFree(MemRelease, Base, 0, Base, Size, Page);
    CHECK(check.status == 0 && check.release && !check.partial);
    check = CheckFree(MemRelease, Base, Size, Base, Size, Page);
    CHECK(check.status == 0 && check.release && !check.partial);
    // A size short of the block still releases it all, flagged so the caller logs it.
    check = CheckFree(MemRelease, Base, Page, Base, Size, Page);
    CHECK(check.status == 0 && check.release && check.partial);
    // An address inside the base page is the base.
    CHECK(CheckFree(MemRelease, Base + 0x10, 0, Base, Size, Page).release);

    // Unknown address, or the second free of a block: nothing freed.
    check = CheckFree(MemRelease, 0x50000000, 0, 0, 0, Page);
    CHECK(check.status == StatusMemoryNotAllocated && !check.release);
    // An interior address keeps the block.
    check = CheckFree(MemRelease, Base + Page, 0, Base, Size, Page);
    CHECK(check.status == StatusFreeVmNotAtBase && !check.release);

    // Free types: exactly one of decommit and release.
    const uint32_t badTypes[] = { 0u, MemDecommit | MemRelease, 0x1000u, MemRelease | 0x1u };
    for (uint32_t type : badTypes)
    {
        check = CheckFree(type, Base, 0, Base, Size, Page);
        CHECK(check.status == StatusInvalidParameter && !check.release);
    }

    // Decommit: inside the block, from any page; never a release.
    check = CheckFree(MemDecommit, Base + Page, Page, Base, Size, Page);
    CHECK(check.status == 0 && !check.release);
    CHECK(CheckFree(MemDecommit, Base + Page, 0, Base, Size, Page).status == 0);
    CHECK(CheckFree(MemDecommit, Base, Size, Base, Size, Page).status == 0);
    // Past the block's end, or outside any block.
    CHECK(CheckFree(MemDecommit, Base + Page, Size, Base, Size, Page).status == StatusMemoryNotAllocated);
    CHECK(CheckFree(MemDecommit, 0x50000000, Page, 0, 0, Page).status == StatusMemoryNotAllocated);
    // A size near 4 GiB does not wrap.
    CHECK(CheckFree(MemDecommit, Base, 0xFFFFF000, Base, Size, Page).status == StatusMemoryNotAllocated);

    if (g_failures == 0)
        printf("free virtual: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
