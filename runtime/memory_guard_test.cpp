// Checks the guard pages around guest memory: a write running past guest address 0xFFFFFFFF faults on the tail guard
// instead of reaching the host memory after the block, and the bottom 64 KB (the null-pointer guard) faults too.
// usage: ArkeyanMemoryGuardTest
#include "memory.h"
#include "platform/platform.h"
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <vector>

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

#ifdef _WIN32
    // Two ranges larger than Windows can commit, as guest memory and a table over it on a PC short of memory: both are
    // committed as they are touched, and a file is read into pages nobody touched yet.
    void UncommittedRanges()
    {
        constexpr size_t Huge = size_t(8) << 40;
        uint8_t* first = PlatformReserveMemory(Huge);
        uint8_t* second = first != nullptr ? PlatformReserveMemory(Huge) : nullptr;
        if (second == nullptr)
        {
            printf("memory guard test: no address space for two large ranges (SKIP)\n");
            return;
        }
        second[Huge / 2] = 2;
        first[Huge / 2] = 1;
        CHECK(first[Huge / 2] == 1 && second[Huge / 2] == 2);

        const auto path = std::filesystem::temp_directory_path() / "arkeyan_memory_guard_test.bin";
        const std::vector<char> bytes(0x30000, 7);
        std::ofstream(path, std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
        char* into = reinterpret_cast<char*>(first) + 0x1234;
        std::ifstream file(path, std::ios::binary);
        PlatformCommitMemory(into, bytes.size());
        file.read(into, std::streamsize(bytes.size()));
        CHECK(size_t(file.gcount()) == bytes.size());
        CHECK(into[0] == 7 && into[bytes.size() - 1] == 7);
        file.close();
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
#endif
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
#ifdef _WIN32
    UncommittedRanges();
#endif

    if (g_failures != 0)
    {
        fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    printf("memory guard test: passed\n");
    return 0;
}
