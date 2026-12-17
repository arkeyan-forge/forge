// Checks the guard pages around guest memory: a write running past guest address 0xFFFFFFFF faults on the tail guard
// instead of reaching the host memory after the block, and the bottom 64 KB (the null-pointer guard) faults too.
// usage: ArkeyanMemoryGuardTest
#include "memory.h"
#include "platform/platform.h"
#include <atomic>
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

    // The guard under test, and the first fault the filter saw in it.
    uint8_t* g_guard;
    std::atomic<uint8_t*> g_fault;

    // A split access may report its first byte (below the guard) or the guard's: both count, and the guard is
    // opened so the write completes and the test goes on.
    bool OpenGuard(void* address)
    {
        auto* at = static_cast<uint8_t*>(address);
        if (at + 8 < g_guard || at >= g_guard + 0x10000 || g_fault.load() != nullptr)
            return false;
        g_fault = at;
        return PlatformProtectReadOnly(g_guard, 0x10000, false);
    }

    void ExpectFault(uint8_t* guard, uint32_t guest)
    {
        g_guard = guard;
        g_fault = nullptr;
        g_memory.Write<uint64_t>(guest, 0x0123456789ABCDEFull);
        CHECK(g_fault.load() != nullptr);
        CHECK(g_memory.Read<uint64_t>(guest) == 0x0123456789ABCDEFull);
    }
}

int main()
{
    g_memory.Reserve();
    if (!PlatformInstallWriteFaultFilter(OpenGuard))
    {
        printf("memory guard test: no fault filter on this platform (SKIP)\n");
        return 0;
    }
    // The last guest bytes are ordinary memory.
    g_memory.Write<uint32_t>(0xFFFFFFFC, 0xA5A5A5A5);
    CHECK(g_memory.Read<uint32_t>(0xFFFFFFFC) == 0xA5A5A5A5);
    ExpectFault(g_memory.base + 0x100000000ull, 0xFFFFFFFC);
    ExpectFault(g_memory.base, 0x8);

    if (g_failures != 0)
    {
        fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    printf("memory guard test: passed\n");
    return 0;
}
