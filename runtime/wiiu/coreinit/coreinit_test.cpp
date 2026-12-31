// The operating system's calls, made as the game makes them: guest threads (host functions behind guest addresses) in a
// real 4 GB guest address space. ./ArkeyanWiiuCoreinitTest
#include "wiiu/coreinit/coreinit.h"
#include "wiiu/coreinit/heap.h"
#include "wiiu/coreinit/thread.h"
#include "platform/platform.h"
#include <cstdio>
#include <cstdlib>
#include <future>
#include <map>
#include <random>
#include <thread>

#define CALLS(name) WIIU_EXPORT(name);
CALLS(OSCreateThread)
CALLS(OSResumeThread)
CALLS(OSJoinThread)
CALLS(OSDetachThread)
CALLS(OSIsThreadTerminated)
CALLS(OSGetCurrentThread)
CALLS(OSGetCoreId)
CALLS(OSGetThreadPriority)
CALLS(OSSetThreadPriority)
CALLS(OSSetThreadAffinity)
CALLS(OSGetThreadSpecific)
CALLS(OSSetThreadSpecific)
CALLS(OSInitMutex)
CALLS(OSInitMutexEx)
CALLS(OSLockMutex)
CALLS(OSTryLockMutex)
CALLS(OSUnlockMutex)
CALLS(OSInitSpinLock)
CALLS(OSAcquireSpinLock)
CALLS(OSReleaseSpinLock)
CALLS(OSInitCond)
CALLS(OSWaitCond)
CALLS(OSSignalCond)
CALLS(OSInitSemaphore)
CALLS(OSWaitSemaphore)
CALLS(OSTryWaitSemaphore)
CALLS(OSSignalSemaphore)
CALLS(OSGetSemaphoreCount)
CALLS(OSInitEvent)
CALLS(OSSignalEvent)
CALLS(OSSignalEventAll)
CALLS(OSResetEvent)
CALLS(OSWaitEvent)
CALLS(OSWaitEventWithTimeout)
CALLS(OSAddAtomic64)
CALLS(OSAndAtomic64)
CALLS(OSOrAtomic64)
CALLS(OSCompareAndSwapAtomic64)
CALLS(OSTicksToCalendarTime)
CALLS(OSSleepTicks)
CALLS(OSGetSystemInfo)
CALLS(DCZeroRange)
CALLS(MEMGetBaseHeapHandle)
CALLS(MEMCreateExpHeapEx)
CALLS(MEMDestroyExpHeap)
CALLS(MEMAllocFromExpHeapEx)
CALLS(MEMFreeToExpHeap)
CALLS(MEMGetSizeForMBlockExpHeap)
CALLS(MEMGetAllocatableSizeForExpHeapEx)
CALLS(MEMGetAllocatableSizeForFrmHeapEx)
CALLS(MEMAllocFromFrmHeapEx)
CALLS(MEMFreeToFrmHeap)
CALLS(MEMAllocFromDefaultHeapEx)
CALLS(MEMFreeToDefaultHeap)
CALLS(__gh_errno_ptr)
CALLS(__gh_set_errno)
CALLS(__ghs_flock_ptr)

namespace
{
    int g_failures = 0;

    void Check(bool good, const char* what, int line)
    {
        if (good)
            return;
        g_failures++;
        fprintf(stderr, "FAILED line %d: %s\n", line, what);
    }
#define CHECK(condition) Check(condition, #condition, __LINE__)

    uint32_t g_nextFunction = wiiu::CodeBase + 0x100;
    std::map<PPCFunc*, uint32_t> g_functions;
    std::map<std::string, uint32_t> g_dataImports;
}

// What the loader gives.
namespace wiiu
{
    uint32_t GuestAddressOf(PPCFunc* function)
    {
        const auto [it, added] = g_functions.try_emplace(function, g_nextFunction);
        if (added)
        {
            memcpy(g_memory.base + FunctionTable + uint64_t(g_nextFunction - CodeBase) * 2,
                reinterpret_cast<const void*>(&function), sizeof(function));
            g_nextFunction += 4;
        }
        return it->second;
    }
    PPCFunc* FindExport(const char* name)
    {
        const std::string text = name;
        return text == "MEMAllocFromDefaultHeapEx" ? wiiu_export_MEMAllocFromDefaultHeapEx
               : text == "MEMFreeToDefaultHeap"    ? wiiu_export_MEMFreeToDefaultHeap
                                                   : nullptr;
    }
    uint32_t DataImportAddress(const char* name)
    {
        uint32_t& address = g_dataImports[name];
        if (address == 0)
            address = g_memory.SystemAlloc(0x1000);
        return address;
    }
    const ImageInfo& Image()
    {
        static constexpr ImageInfo image{ 0x105FB1E4, 0x40000, 0x10603200, 0x10008000 };
        return image;
    }
    void StopGame(int code) { std::exit(code); } // NOLINT(concurrency-mt-unsafe)
}

namespace
{
    using namespace wiiu;

    // A call from the test's own guest thread, 32-bit arguments; returns r3.
    template <typename... Arguments>
    uint32_t Call(PPCFunc* function, Arguments... arguments)
    {
        static thread_local auto context = std::make_unique<PPCContext>();
        PPCContext& ctx = *context;
        PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10 };
        const uint32_t values[] = { uint32_t(arguments)..., 0 };
        for (size_t i = 0; i < sizeof...(arguments); i++)
            registers[i]->u64 = values[i];
        function(ctx, g_memory.base);
        return ctx.r3.u32;
    }
    uint32_t Global(uint32_t size) { return g_memory.SystemAlloc(size, 0x20); }
    uint32_t Read(uint32_t address) { return g_memory.Read<uint32_t>(address); }
    void Sleep(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }

    // Starts `entry(argc, argv)` on a guest thread of its own; its OSThread.
    uint32_t Spawn(PPCFunc* entry, uint32_t argc, uint32_t argv = 0, uint32_t priority = 16, uint32_t attributes = 0)
    {
        const uint32_t thread = Global(coreinit::os_thread::Size), stack = Global(0x4000);
        CHECK(Call(wiiu_export_OSCreateThread, thread, GuestAddressOf(entry), argc, argv, stack + 0x4000, 0x4000,
                  priority, attributes) == 1);
        CHECK(Call(wiiu_export_OSIsThreadTerminated, thread) == 0);
        CHECK(Call(wiiu_export_OSResumeThread, thread) == 1);
        return thread;
    }
    uint32_t Join(uint32_t thread)
    {
        const uint32_t result = Global(4);
        CHECK(Call(wiiu_export_OSJoinThread, thread, result) == 1);
        CHECK(Call(wiiu_export_OSIsThreadTerminated, thread) == 1);
        return Read(result);
    }

    // --- threads ----------------------------------------------------------------------------------------------------
    void SpecificBody(PPCContext& __restrict ctx, uint8_t*)
    {
        const uint32_t argc = ctx.r3.u32, argv = ctx.r4.u32;
        const uint32_t self = Call(wiiu_export_OSGetCurrentThread);
        Call(wiiu_export_OSSetThreadSpecific, 3, argc * 10);
        Call(wiiu_export___gh_set_errno, argc);
        Sleep(20);
        const bool good = Call(wiiu_export_OSGetThreadSpecific, 3) == argc * 10 &&
                          Read(Call(wiiu_export___gh_errno_ptr)) == argc && Read(self + 0x300) == argc &&
                          ctx.r13.u32 == 0x10603200 && ctx.r2.u32 == 0x10008000 && Read(ctx.r1.u32) == 0 &&
                          Call(wiiu_export_OSGetThreadPriority, self) == argc && (ctx.r1.u32 & 0xF) == 0;
        ctx.r3.u64 = good ? argv + argc : 0;
    }
    std::atomic<bool> g_release;
    void WaitBody(PPCContext& __restrict ctx, uint8_t*)
    {
        while (!g_release)
            Sleep(1);
        ctx.r3.u64 = Call(wiiu_export_OSGetCoreId);
    }

    void TestThreads()
    {
        uint32_t threads[4];
        for (uint32_t i = 0; i < 4; i++)
            threads[i] = Spawn(SpecificBody, i + 1, 100, i + 1);
        for (uint32_t i = 0; i < 4; i++)
            CHECK(Join(threads[i]) == 101 + i);
        CHECK(Call(wiiu_export_OSJoinThread, threads[0], 0) == 0); // already joined

        g_release = false;
        const uint32_t core2 = Spawn(WaitBody, 0, 0, 16, 4);
        CHECK(Call(wiiu_export_OSIsThreadTerminated, core2) == 0);
        CHECK(Call(wiiu_export_OSSetThreadPriority, core2, 32) == 0);
        CHECK(Call(wiiu_export_OSSetThreadPriority, core2, 3) == 1);
        CHECK(Call(wiiu_export_OSGetThreadPriority, core2) == 3);
        const uint32_t core0 = Spawn(WaitBody, 0, 0, 16, 7);
        CHECK(Call(wiiu_export_OSSetThreadAffinity, core0, 1) == 1);
        const uint32_t detached = Spawn(WaitBody, 0);
        Call(wiiu_export_OSDetachThread, detached);
        CHECK(Call(wiiu_export_OSJoinThread, detached, 0) == 0);
        g_release = true;
        CHECK(Join(core2) == 2);
        CHECK(Join(core0) == 0);
        for (int i = 0; i < 1000 && Call(wiiu_export_OSIsThreadTerminated, detached) == 0; i++)
            Sleep(1);
        CHECK(Call(wiiu_export_OSIsThreadTerminated, detached) == 1);
    }

    // --- mutexes ----------------------------------------------------------------------------------------------------
    uint32_t g_mutex, g_counter;
    void MutexBody(PPCContext& __restrict ctx, uint8_t*)
    {
        for (uint32_t i = 0; i < 20000; i++)
        {
            Call(wiiu_export_OSLockMutex, g_mutex);
            Call(wiiu_export_OSLockMutex, g_mutex);
            g_memory.Write<uint32_t>(g_counter, Read(g_counter) + 1);
            Call(wiiu_export_OSUnlockMutex, g_mutex);
            Call(wiiu_export_OSUnlockMutex, g_mutex);
        }
    }
    void TryLockBody(PPCContext& __restrict ctx, uint8_t*) { ctx.r3.u64 = Call(wiiu_export_OSTryLockMutex, g_mutex); }

    void TestMutex()
    {
        g_mutex = Global(0x2C);
        g_counter = Global(4);
        Call(wiiu_export_OSInitMutex, g_mutex);
        uint32_t threads[4];
        for (uint32_t& thread : threads)
            thread = Spawn(MutexBody, 0);
        for (const uint32_t thread : threads)
            Join(thread);
        CHECK(Read(g_counter) == 80000);

        CHECK(Call(wiiu_export_OSTryLockMutex, g_mutex) == 1);
        CHECK(Call(wiiu_export_OSTryLockMutex, g_mutex) == 1);
        CHECK(Join(Spawn(TryLockBody, 0)) == 0);
        Call(wiiu_export_OSUnlockMutex, g_mutex);
        CHECK(Join(Spawn(TryLockBody, 0)) == 0);
        Call(wiiu_export_OSUnlockMutex, g_mutex);
        CHECK(Join(Spawn(TryLockBody, 0)) == 1);
    }

    void SpinLockBody(PPCContext& __restrict ctx, uint8_t*)
    {
        for (uint32_t i = 0; i < 20000; i++)
        {
            Call(wiiu_export_OSAcquireSpinLock, g_mutex);
            Call(wiiu_export_OSAcquireSpinLock, g_mutex); // its owner's again
            Call(wiiu_export_OSReleaseSpinLock, g_mutex);
            g_memory.Write<uint32_t>(g_counter, Read(g_counter) + 1);
            Call(wiiu_export_OSReleaseSpinLock, g_mutex);
        }
    }

    void TestSpinLock()
    {
        g_mutex = Global(0x10);
        g_counter = Global(4);
        Call(wiiu_export_OSInitSpinLock, g_mutex);
        uint32_t threads[4];
        for (uint32_t& thread : threads)
            thread = Spawn(SpinLockBody, 0);
        for (const uint32_t thread : threads)
            Join(thread);
        CHECK(Read(g_counter) == 80000);
    }

    // --- condition variables ----------------------------------------------------------------------------------------
    uint32_t g_condition;
    std::atomic<uint32_t> g_waiting, g_returned;
    void ConditionBody(PPCContext& __restrict ctx, uint8_t*)
    {
        Call(wiiu_export_OSLockMutex, g_mutex);
        Call(wiiu_export_OSLockMutex, g_mutex); // held twice: the wait lets both go, and takes both back
        g_waiting++;
        Call(wiiu_export_OSWaitCond, g_condition, g_mutex);
        g_returned++;
        Call(wiiu_export_OSUnlockMutex, g_mutex);
        Call(wiiu_export_OSUnlockMutex, g_mutex);
    }

    void TestCondition()
    {
        g_mutex = Global(0x2C);
        g_condition = Global(0x1C);
        Call(wiiu_export_OSInitMutexEx, g_mutex);
        Call(wiiu_export_OSInitCond, g_condition);
        Call(wiiu_export_OSSignalCond, g_condition); // nobody waits: lost
        uint32_t threads[3];
        for (uint32_t& thread : threads)
            thread = Spawn(ConditionBody, 0);
        for (bool ready = false; !ready; Sleep(1))
        {
            Call(wiiu_export_OSLockMutex, g_mutex);
            ready = g_waiting == 3;
            Call(wiiu_export_OSUnlockMutex, g_mutex);
        }
        Sleep(20);
        CHECK(g_returned == 0); // the game counts on it: it waits without a loop
        Call(wiiu_export_OSLockMutex, g_mutex);
        Call(wiiu_export_OSSignalCond, g_condition);
        CHECK(g_returned == 0);
        Call(wiiu_export_OSUnlockMutex, g_mutex);
        for (const uint32_t thread : threads)
            Join(thread);
        CHECK(g_returned == 3);
        CHECK(Join(Spawn(TryLockBody, 0)) == 1); // let go as many times as it was taken
    }

    // --- semaphores -------------------------------------------------------------------------------------------------
    uint32_t g_semaphore;
    void SemaphoreBody(PPCContext& __restrict ctx, uint8_t*)
    {
        uint32_t taken = 0;
        for (; taken < 10000; taken++)
            if (int32_t(Call(wiiu_export_OSWaitSemaphore, g_semaphore)) <= 0)
                break;
        ctx.r3.u64 = taken;
    }

    void TestSemaphore()
    {
        g_semaphore = Global(0x20);
        Call(wiiu_export_OSInitSemaphore, g_semaphore, 2);
        CHECK(Call(wiiu_export_OSTryWaitSemaphore, g_semaphore) == 2);
        CHECK(Call(wiiu_export_OSWaitSemaphore, g_semaphore) == 1);
        CHECK(Call(wiiu_export_OSTryWaitSemaphore, g_semaphore) == 0);
        uint32_t threads[3];
        for (uint32_t& thread : threads)
            thread = Spawn(SemaphoreBody, 0);
        for (int i = 0; i < 30000; i++)
            Call(wiiu_export_OSSignalSemaphore, g_semaphore);
        for (const uint32_t thread : threads)
            CHECK(Join(thread) == 10000);
        CHECK(Call(wiiu_export_OSGetSemaphoreCount, g_semaphore) == 0);
        CHECK(Call(wiiu_export_OSSignalSemaphore, g_semaphore) == 0);
        CHECK(Call(wiiu_export_OSSignalSemaphore, g_semaphore) == 1);
    }

    // --- events -----------------------------------------------------------------------------------------------------
    uint32_t g_event;
    void EventBody(PPCContext& __restrict ctx, uint8_t*)
    {
        g_waiting++;
        Call(wiiu_export_OSWaitEvent, g_event);
        g_returned++;
    }
    uint32_t WaitFor(uint32_t event, int64_t nanoseconds)
    {
        return Call(
            wiiu_export_OSWaitEventWithTimeout, event, 0, uint32_t(uint64_t(nanoseconds) >> 32), uint32_t(nanoseconds));
    }
    void WaitUntilParked(uint32_t count)
    {
        while (g_waiting != count)
            Sleep(1);
        Sleep(30);
    }

    void TestEvent()
    {
        g_event = Global(0x24);
        Call(wiiu_export_OSInitEvent, g_event, 0, 0); // manual
        CHECK(WaitFor(g_event, 0) == 0);
        CHECK(WaitFor(g_event, -1000000) == 0);
        const auto start = std::chrono::steady_clock::now();
        CHECK(WaitFor(g_event, 30'000'000) == 0);
        const auto waited = std::chrono::steady_clock::now() - start;
        CHECK(waited >= std::chrono::milliseconds(29) && waited < std::chrono::milliseconds(500));
        Call(wiiu_export_OSSignalEvent, g_event);
        CHECK(WaitFor(g_event, 0) == 1);
        CHECK(WaitFor(g_event, 0) == 1);
        Call(wiiu_export_OSResetEvent, g_event);
        CHECK(WaitFor(g_event, 0) == 0);

        Call(wiiu_export_OSInitEvent, g_event, 1, 1); // automatic
        CHECK(WaitFor(g_event, 0) == 1);
        CHECK(WaitFor(g_event, 0) == 0);
        g_waiting = g_returned = 0;
        uint32_t threads[3];
        for (uint32_t& thread : threads)
            thread = Spawn(EventBody, 0);
        WaitUntilParked(3);
        Call(wiiu_export_OSSignalEvent, g_event);
        Sleep(30);
        CHECK(g_returned == 1);
        CHECK(WaitFor(g_event, 0) == 0); // the waiter took it
        Call(wiiu_export_OSSignalEventAll, g_event);
        for (const uint32_t thread : threads)
            Join(thread);
        CHECK(g_returned == 3);
        CHECK(WaitFor(g_event, 0) == 0);

        Call(wiiu_export_OSInitEvent, g_event, 0, 0);
        g_waiting = g_returned = 0;
        for (uint32_t& thread : threads)
            thread = Spawn(EventBody, 0);
        WaitUntilParked(3);
        Call(wiiu_export_OSSignalEvent, g_event); // manual: every waiter
        for (const uint32_t thread : threads)
            Join(thread);
        CHECK(WaitFor(g_event, 5'000'000) == 1);
    }

    // --- atomics ----------------------------------------------------------------------------------------------------
    void AtomicBody(PPCContext& __restrict ctx, uint8_t*)
    {
        for (int i = 0; i < 20000; i++)
            Call(wiiu_export_OSAddAtomic64, g_counter, 0, 1, 0xFFFFFFFF); // + 0x1FFFFFFFF
    }

    void TestAtomics()
    {
        g_counter = Global(8);
        uint32_t threads[3];
        for (uint32_t& thread : threads)
            thread = Spawn(AtomicBody, 0);
        for (const uint32_t thread : threads)
            Join(thread);
        CHECK(g_memory.Read<uint64_t>(g_counter) == 60000 * 0x1FFFFFFFFull);

        PPCContext ctx{};
        const auto run = [&](PPCFunc* function, uint64_t first, uint64_t second) {
            ctx.r3.u64 = g_counter;
            ctx.r5.u64 = first >> 32;
            ctx.r6.u64 = uint32_t(first);
            ctx.r7.u64 = second >> 32;
            ctx.r8.u64 = uint32_t(second);
            function(ctx, g_memory.base);
            return uint64_t(ctx.r3.u32) << 32 | ctx.r4.u32;
        };
        g_memory.Write<uint64_t>(g_counter, 0xFF00000000000011);
        CHECK(run(wiiu_export_OSAndAtomic64, 0x0F000000000000F0, 0) == 0xFF00000000000011); // the value before
        CHECK(g_memory.Read<uint64_t>(g_counter) == 0x0F00000000000010);
        CHECK(run(wiiu_export_OSOrAtomic64, 0x1000000000000001, 0) == 0x0F00000000000010);
        CHECK(g_memory.Read<uint64_t>(g_counter) == 0x1F00000000000011);
        CHECK(run(wiiu_export_OSCompareAndSwapAtomic64, 1, 2) >> 32 == 0);
        CHECK(run(wiiu_export_OSCompareAndSwapAtomic64, 0x1F00000000000011, 0x123456789ABCDEF0) >> 32 == 1);
        CHECK(g_memory.Read<uint64_t>(g_counter) == 0x123456789ABCDEF0);
    }

    // --- time -------------------------------------------------------------------------------------------------------
    void TestTime()
    {
        const uint32_t calendar = Global(40);
        const auto fields = [&](int64_t ticks, std::array<uint32_t, 10> expected) {
            Call(wiiu_export_OSTicksToCalendarTime, uint32_t(uint64_t(ticks) >> 32), uint32_t(ticks), calendar);
            bool same = true;
            for (uint32_t i = 0; i < 10; i++)
                same = same && Read(calendar + i * 4) == expected[i];
            return same;
        };
        constexpr int64_t Second = TimeBaseClock;
        // Seconds, minutes, hours, day, month from 0, year, weekday from Sunday, day of the year, ms, us.
        CHECK(fields(0, { 0, 0, 0, 1, 0, 2000, 6, 0, 0, 0 }));
        CHECK(fields((59 * 86400 + 3661) * Second + Second / 2, { 1, 1, 1, 29, 1, 2000, 2, 59, 500, 0 }));
        CHECK(fields(-Second, { 59, 59, 23, 31, 11, 1999, 5, 364, 0, 0 }));
        CHECK(fields(int64_t(9490) * 86400 * Second, { 0, 0, 0, 25, 11, 2025, 4, 358, 0, 0 }));

        const uint64_t before = Now();
        Call(wiiu_export_OSSleepTicks, 0, uint32_t(Second / 50));
        const uint64_t slept = Now() - before;
        CHECK(slept >= uint64_t(Second / 50) - 1000 && slept < uint64_t(Second / 2));
        const uint64_t shortStart = Now();
        Call(wiiu_export_OSSleepTicks, 0, 62);
        CHECK(Now() - shortStart >= 62);
        // The clock is the wall's: the calendar gives today's year.
        const std::time_t now = std::time(nullptr);
        const uint64_t ticks = Now();
        Call(wiiu_export_OSTicksToCalendarTime, uint32_t(ticks >> 32), uint32_t(ticks), calendar);
        CHECK(Read(calendar + 0x14) == uint32_t(std::localtime(&now)->tm_year + 1900)); // NOLINT(concurrency-mt-unsafe)
        CHECK(Read(calendar + 0x08) == uint32_t(std::localtime(&now)->tm_hour)); // NOLINT(concurrency-mt-unsafe)
        CHECK(Read(Call(wiiu_export_OSGetSystemInfo)) == 248625000);
    }

    // --- heaps ------------------------------------------------------------------------------------------------------
    void TestHeapModel()
    {
        constexpr uint32_t Begin = 0x20000000, End = 0x24000000;
        coreinit::ExpandedHeap heap(Begin, End);
        const uint32_t whole = heap.TotalFree();
        std::map<uint32_t, uint32_t> blocks; // address -> size
        std::mt19937 random(165);
        const auto check = [&](uint32_t address, uint32_t size, int32_t align) {
            const uint32_t alignment = uint32_t(std::abs(align));
            if (address % alignment != 0 || address < Begin + 0x10 || address + size > End ||
                heap.SizeOf(address) < size)
                return false;
            const auto next = blocks.lower_bound(address);
            if (next != blocks.end() && address + size + 0x10 > next->first)
                return false;
            return next == blocks.begin() || std::prev(next)->first + std::prev(next)->second + 0x10 <= address;
        };
        bool good = true;
        for (int i = 0; i < 200000; i++)
        {
            if (blocks.size() > 4000 || (!blocks.empty() && random() % 5 < 2))
            {
                const auto it = std::next(blocks.lower_bound(Begin + random() % (End - Begin)), 0);
                const auto victim = it != blocks.end() ? it : blocks.begin();
                good = good && heap.Free(victim->first) && !heap.Free(victim->first);
                blocks.erase(victim);
                continue;
            }
            const uint32_t size = random() % 20 == 0 ? random() % 0x80000 : random() % 0x800;
            const int32_t align = int32_t(4u << random() % 11) * (random() % 3 == 0 ? -1 : 1);
            const uint32_t address = heap.Alloc(size, align);
            if (address == 0)
            {
                good = good && heap.LargestAlloc(align) < size + 0x10;
                continue;
            }
            good = good && check(address, size, align);
            blocks.emplace(address, size);
        }
        CHECK(good);
        while (!blocks.empty())
        {
            heap.Free(blocks.begin()->first);
            blocks.erase(blocks.begin());
        }
        CHECK(heap.TotalFree() == whole); // merged back into one
        CHECK(heap.LargestAlloc(4) == whole - 0x10);
        CHECK(heap.Alloc(whole - 0x10, 4) == Begin + 0x10);
        CHECK(heap.Alloc(1, 4) == 0);

        // How long one takes among many small holes, first fit.
        coreinit::ExpandedHeap holes(0x20000000, 0x50000000);
        std::vector<uint32_t> small;
        small.reserve(200000);
        for (int i = 0; i < 200000; i++)
            small.push_back(holes.Alloc(0x200, 4));
        for (size_t i = 0; i < small.size(); i += 2)
            holes.Free(small[i]);
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < 10000; i++)
            holes.Alloc(0x400, 0x20);
        const double each =
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / 10000;
        printf("an allocation past 100000 holes too small: %.2f us\n", each);
        CHECK(each < 50);
    }

    void TestHeaps()
    {
        // As the engine does at start (igCafeSystemMemory): all of MEM1 becomes an expanded heap.
        const uint32_t mem1 = Call(wiiu_export_MEMGetBaseHeapHandle, 0),
                       mem2 = Call(wiiu_export_MEMGetBaseHeapHandle, 1);
        CHECK(Read(mem1) == 0x46524D48 && Read(mem2) == 0x45585048 && Call(wiiu_export_MEMGetBaseHeapHandle, 2) == 0);
        CHECK(Read(mem2 + 0x1C) - Read(mem2 + 0x18) < 0x40000000);
        CHECK(Read(mem2 + 0x18) >= 0x105FB1E4 && Read(mem2 + 0x1C) == 0x50000000);
        const uint32_t size = Call(wiiu_export_MEMGetAllocatableSizeForFrmHeapEx, mem1, 4);
        CHECK(size > 0x01FFF000);
        const uint32_t block = Call(wiiu_export_MEMAllocFromFrmHeapEx, mem1, size, 4);
        CHECK(block != 0 && Call(wiiu_export_MEMAllocFromFrmHeapEx, mem1, 4, 4) == 0);
        const uint32_t heap = Call(wiiu_export_MEMCreateExpHeapEx, block, size, 0);
        CHECK(heap == block && Read(heap) == 0x45585048);
        const uint32_t low = Call(wiiu_export_MEMAllocFromExpHeapEx, heap, 0x1234, 0x100);
        const uint32_t high = Call(wiiu_export_MEMAllocFromExpHeapEx, heap, 0x1234, uint32_t(-0x2000));
        CHECK(low != 0 && low % 0x100 == 0 && low < heap + 0x1000);
        CHECK(high % 0x2000 == 0 && high > Mem1Base + Mem1Size - 0x6000);
        CHECK(Call(wiiu_export_MEMGetSizeForMBlockExpHeap, low) >= 0x1234);
        Call(wiiu_export_MEMFreeToExpHeap, heap, low);
        CHECK(Call(wiiu_export_MEMGetSizeForMBlockExpHeap, low) == 0);
        CHECK(Call(wiiu_export_MEMGetAllocatableSizeForExpHeapEx, heap, 4) >= size - 0x8000);
        // Heaps made in blocks freed without destroying them: the blocks there now are the outer heap's.
        uint32_t blocks[8], old[8];
        for (int i = 0; i < 8; i++)
        {
            blocks[i] = Call(wiiu_export_MEMAllocFromExpHeapEx, heap, 0x1000, 0x10);
            old[i] = Call(wiiu_export_MEMAllocFromExpHeapEx, Call(wiiu_export_MEMCreateExpHeapEx, blocks[i], 0x1000, 0),
                0x40, 0x10);
        }
        for (int i = 0; i < 8; i++)
            Call(wiiu_export_MEMFreeToExpHeap, heap, blocks[i]);
        for (int i = 0; i < 8; i++)
        {
            CHECK(Call(wiiu_export_MEMAllocFromExpHeapEx, heap, old[i] - blocks[i] - 0x10, 0x10) == blocks[i]);
            CHECK(Call(wiiu_export_MEMAllocFromExpHeapEx, heap, 0xF90, 0x10) == old[i]);
            CHECK(Call(wiiu_export_MEMGetSizeForMBlockExpHeap, old[i]) == 0xF90);
            Call(wiiu_export_MEMDestroyExpHeap, blocks[i]);
        }
        CHECK(Call(wiiu_export_MEMDestroyExpHeap, heap) == heap && Read(heap) == 0);
        Call(wiiu_export_MEMFreeToFrmHeap, mem1, 3);
        CHECK(Call(wiiu_export_MEMGetAllocatableSizeForFrmHeapEx, mem1, 4) == size);

        coreinit::FrameHeap frame(0x1000, 0x2000);
        CHECK(frame.Alloc(0x10, 0x100) == 0x1000 && frame.Alloc(0x10, 0x100) == 0x1100);
        CHECK(frame.Alloc(0x10, -0x100) == 0x1F00 && frame.Alloc(0xE00, 4) == 0);
        frame.Free(1);
        CHECK(frame.LargestAlloc(4) == 0xF00);
        frame.Free(2);
        CHECK(frame.LargestAlloc(4) == 0x1000);

        // The default heap, through the pointers the library exports.
        const uint32_t allocate = Read(DataImportAddress("MEMAllocFromDefaultHeapEx"));
        PPCContext ctx{};
        const uint32_t address = CallGuest(ctx, g_memory.base, allocate, { 0x100, 0x40 });
        CHECK(address % 0x40 == 0 && address > mem2 && Call(wiiu_export_MEMGetSizeForMBlockExpHeap, address) == 0x100);
        CallGuest(ctx, g_memory.base, Read(DataImportAddress("MEMFreeToDefaultHeap")), { address });
        CHECK(Call(wiiu_export_MEMGetSizeForMBlockExpHeap, address) == 0);
        CHECK(CallGuest(ctx, g_memory.base, 0x02001000, {}) == 0); // no function there: a log line
    }

    // --- the C library ----------------------------------------------------------------------------------------------
    void TestLibrary()
    {
        const uint32_t files = DataImportAddress("_iob");
        CHECK(Read(files + 0x1C) == (1u << 18 | 2) && Read(files + 0x0C) == 4);
        CHECK(g_memory.Read<uint16_t>(DataImportAddress("__gh_FOPEN_MAX")) == 100);
        const uint32_t lock = Call(wiiu_export___ghs_flock_ptr, files + 0x10);
        CHECK(lock != 0 && Read(lock) != 0 && Call(wiiu_export___ghs_flock_ptr, files + 100 * 0x10) == 0);

        const auto text = [](const char* value) {
            const uint32_t address = Global(uint32_t(strlen(value)) + 1);
            memcpy(g_memory.Translate(address), value, strlen(value) + 1);
            return address;
        };
        // Six words, a pair that starts at r9 (r8 skipped), then the stack; the doubles apart.
        PPCContext ctx{};
        ctx.r1.u64 = Global(0x40);
        ctx.r3.u64 = text("%d %s %u %x %*d|%lld %.2f %d %llu");
        ctx.r4.u64 = uint32_t(-5);
        ctx.r5.u64 = text("five");
        ctx.r6.u64 = 6;
        ctx.r7.u64 = 0xABC;
        ctx.r8.u64 = 4;
        ctx.r9.u64 = 9;
        g_memory.Write<uint64_t>(ctx.r1.u32 + 8, uint64_t(-5000000000));
        ctx.f1.f64 = 1.5;
        g_memory.Write<uint32_t>(ctx.r1.u32 + 16, 77);
        g_memory.Write<uint64_t>(ctx.r1.u32 + 24, 9000000000);
        const std::string message = coreinit::FormatMessage(ctx, g_memory.base, 0);
        CHECK(message == "-5 five 6 abc    9|-5000000000 1.50 77 9000000000");
        if (g_failures != 0)
            fprintf(stderr, "message: %s\n", message.c_str());

        const uint32_t lines = Global(0x80);
        memset(g_memory.Translate(lines), 1, 0x80);
        Call(wiiu_export_DCZeroRange, lines + 0x24, 0x20);
        CHECK(Read(lines + 0x1C) == 0x01010101 && Read(lines + 0x20) == 0 && Read(lines + 0x5C) == 0 &&
              Read(lines + 0x60) == 0x01010101);
    }

    std::promise<void> g_done;
    void Tests(PPCContext&, uint8_t*)
    {
        TestThreads();
        TestMutex();
        TestSpinLock();
        TestCondition();
        TestSemaphore();
        TestEvent();
        TestAtomics();
        TestTime();
        TestHeapModel();
        TestHeaps();
        TestLibrary();
        g_waiting = 0;
        Call(wiiu_export_OSInitEvent, g_event, 0, 0);
        const uint32_t waiter = Spawn(EventBody, 0);
        WaitUntilParked(1);
        coreinit::PrintThreads("[test]");
        Call(wiiu_export_OSSignalEvent, g_event);
        Join(waiter);
        g_done.set_value();
    }
} // namespace

int main()
{
    PlatformInit();
    g_memory.Reserve();
    coreinit::Init();
    StartGuestThread("tests", 1, 16, Tests);
    if (g_done.get_future().wait_for(std::chrono::seconds(60)) != std::future_status::ready)
    {
        fprintf(stderr, "FAILED: stuck\n");
        coreinit::PrintThreads("[test]");
        std::_Exit(1);
    }
    printf(g_failures == 0 ? "coreinit: all good\n" : "coreinit: %d failures\n", g_failures);
    fflush(stdout);
    std::_Exit(g_failures != 0);
}
