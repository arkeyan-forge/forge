// What NtQueryVirtualMemory answers for reserved, committed and decommitted pages (kernel/page_states.h).
// usage: ArkeyanPageStatesTest
#include "kernel/page_states.h"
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

    constexpr uint32_t Page = 0x1000;

    bool Is(const kernel::ReservedPages& pages, uint32_t page, uint64_t end, bool committed, uint32_t size)
    {
        kernel::ReservedPages::Run run = pages.Query(page, end);
        return run.committed == committed && run.size == size;
    }
}

int main()
{
    // Reserve 4 pages, commit page 1, decommit it, release the allocation.
    constexpr uint32_t base = 0x00100000;
    constexpr uint64_t end = base + 4 * Page;
    kernel::ReservedPages pages;
    pages.Reserve(base, 4 * Page);
    CHECK(Is(pages, base, end, false, 4 * Page));
    pages.Commit(base + Page, Page);
    CHECK(Is(pages, base, end, false, Page));
    CHECK(Is(pages, base + Page, end, true, Page));
    CHECK(Is(pages, base + 2 * Page, end, false, 2 * Page));
    pages.Reserve(base + Page, Page); // decommit
    CHECK(Is(pages, base, end, false, 4 * Page));
    CHECK(Is(pages, base + Page, end, false, 3 * Page));
    pages.Commit(base, 4 * Page); // release
    CHECK(Is(pages, base, end, true, 4 * Page));

    // Allocations never reserved (committed at once, or made by the runtime itself) answer committed to their end.
    CHECK(Is(pages, 0x00200000, 0x00200000 + 16 * Page, true, 16 * Page));

    // A decommit in the middle of a committed allocation; the committed run stops at the reserved pages.
    pages.Reserve(base + 2 * Page, Page);
    CHECK(Is(pages, base, end, true, 2 * Page));
    CHECK(Is(pages, base + 2 * Page, end, false, Page));
    CHECK(Is(pages, base + 3 * Page, end, true, Page));

    // A reserved run never reaches past its allocation's end into the next one.
    pages.Commit(base, 4 * Page);
    pages.Reserve(base, 8 * Page);
    CHECK(Is(pages, base + Page, end, false, 3 * Page));

    // Commits that overlap several reserved runs, and ones that touch only an edge.
    pages.Commit(base, 8 * Page);
    pages.Reserve(base, Page);
    pages.Reserve(base + 2 * Page, Page);
    pages.Reserve(base + 4 * Page, Page);
    pages.Commit(base, 3 * Page);
    CHECK(Is(pages, base, base + 8 * Page, true, 4 * Page));
    CHECK(Is(pages, base + 4 * Page, base + 8 * Page, false, Page));
    pages.Reserve(base + 3 * Page, Page); // touches the run after it: one run of 2 pages
    CHECK(Is(pages, base + 3 * Page, base + 8 * Page, false, 2 * Page));
    pages.Reserve(base + 5 * Page, Page); // touches the run before it
    CHECK(Is(pages, base + 3 * Page, base + 8 * Page, false, 3 * Page));
    pages.Commit(base + 4 * Page, Page);
    CHECK(Is(pages, base + 3 * Page, base + 8 * Page, false, Page));
    CHECK(Is(pages, base + 4 * Page, base + 8 * Page, true, Page));
    CHECK(Is(pages, base + 5 * Page, base + 8 * Page, false, Page));

    printf("%s\n", g_failures == 0 ? "page states test: PASS" : "page states test: FAILED");
    return g_failures == 0 ? 0 : 1;
}
