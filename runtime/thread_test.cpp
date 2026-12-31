// The guest threads without a game (thread.cpp, kernel/objects.cpp, indirect_call_guard.cpp): host calls into the guest,
// thread memory over many create/exit cycles, the dispatcher table. Built with the game's ppc_config.h (its code range);
// no game code runs, the test puts its own functions in the function table.
//   ./ArkeyanGuestThreadTest             Exit code 0 = pass.
#include "kernel/objects.h"
#include "loader.h"
#include "memory.h"
#include "thread.h"
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#ifdef ARKEYAN_LAYOUT_RECORD
#include "guest_layout.h"
#endif

LoadedModule g_module;

extern "C" void SsaBadIndirectCall(PPCContext& ctx, uint8_t* base, uint32_t target); // indirect_call_guard.cpp

namespace
{
    int g_checks = 0, g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            g_failures++;                                                                                              \
            fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition);                                     \
        }                                                                                                              \
    } while (0)

    constexpr uint32_t TlsMark = 0xC0FFEE01;
    constexpr uint32_t StackSize = 0x40000; // 2000 of them: twice the 256 MB system heap

    std::atomic<int> g_started{ 0 }, g_dirtyStarts{ 0 }, g_apcs{ 0 };

    // A thread start: its TLS must come initialised from the template, its dynamic slots and stack zeroed, even on
    // blocks a previous thread dirtied. Exits with context + 1.
    void Start(PPCContext& ctx, uint8_t*)
    {
        g_started++;
        uint32_t pcr = ctx.r13.u32, tls = g_memory.Read<uint32_t>(pcr);
        uint32_t stackTop = g_memory.Read<uint32_t>(pcr + 0x70);
        if (g_memory.Read<uint32_t>(tls) != TlsMark || g_memory.Read<uint32_t>(tls + g_module.tlsDataSize) != 0 ||
            g_memory.Read<uint32_t>(stackTop - 0x100) != 0 || ctx.r1.u32 != stackTop)
            g_dirtyStarts++;
        g_memory.Write<uint32_t>(tls, 0xBAD);
        g_memory.Write<uint32_t>(tls + g_module.tlsDataSize, 0xBAD);
        g_memory.Write<uint32_t>(stackTop - 0x100, 0xBAD);
        ctx.r3.u64 = ctx.r3.u64 + 1;
    }

    void Exit(PPCContext&, uint8_t*) { ExitGuestThread(7); }

    void Apc(PPCContext& ctx, uint8_t*) { g_apcs += int(ctx.r3.u32); }

    // A thread that waits for an event, as a guest wait does (kernel/sync.cpp): the stall report shows it waiting.
    std::shared_ptr<Event> g_event = std::make_shared<Event>(true, false);
    std::string g_chain;
    void WaitsForEvent(PPCContext& ctx, uint8_t*)
    {
        // The wait's caller in lr, then each caller's return address, saved 8 bytes below the frame the back chain
        // points to; the last frame's back chain is 0.
        const uint32_t top = ctx.r1.u32;
        ctx.r1.u64 = top - 0x100;
        g_memory.Write<uint32_t>(top - 0x100, top - 0x40);
        g_memory.Write<uint32_t>(top - 0x48, 0x82005678);
        g_memory.Write<uint32_t>(top - 0x40, top - 0x10);
        g_memory.Write<uint32_t>(top - 0x18, 0x8200ABC0);
        g_memory.Write<uint32_t>(top - 0x10, 0);
        ctx.lr = 0x82001234;
        g_chain = GuestCallChain(ctx);
        GuestWaitScope scope(GuestWait::Objects, 0x40001230, 1, ctx);
        WaitForObjects({ g_event }, false, 0, 0, nullptr);
    }

    // What `body` writes to stderr.
    template <typename Body>
    std::string Stderr(Body body)
    {
        fflush(stderr);
        FILE* capture = tmpfile();
        int saved = dup(2);
        dup2(fileno(capture), 2);
        body();
        fflush(stderr);
        dup2(saved, 2);
        close(saved);
        std::string text;
        fseek(capture, 0, SEEK_SET);
        for (int c; (c = fgetc(capture)) != EOF;)
            text += char(c);
        fclose(capture);
        return text;
    }

    size_t Count(const std::string& text, const std::string& what)
    {
        size_t count = 0;
        for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1))
            count++;
        return count;
    }

    void Wait(const std::shared_ptr<GuestThread>& thread) { WaitForObjects({ thread }, false, 0, 0, nullptr); }
}

namespace
{
    // An object whose destructor looks a handle up, as a file's last reference committing a save does with the table:
    // destroyed under the table's lock, that lookup would deadlock.
    struct LooksUpOnClose : KernelObject
    {
        uint32_t other = 0;
        bool* found = nullptr;
        ~LooksUpOnClose() override { *found = LookupHandle(other) != nullptr; }
    };
}

int main()
{
    g_memory.Reserve();
#ifdef ARKEYAN_LAYOUT_RECORD
    CHECK(ActivateGuestLayout(g_guestLayoutRecord.layout)); // what LoadXex does once the executable matches
#endif
    {
        bool found = false;
        auto keep = std::make_shared<LooksUpOnClose>();
        const uint32_t other = CreateHandle(std::make_shared<KernelObject>());
        auto closing = std::make_shared<LooksUpOnClose>();
        closing->other = other;
        closing->found = &found;
        keep->found = &found;
        keep->other = other;
        const uint32_t handle = CreateHandle(std::move(closing));
        CHECK(CloseHandle(handle) && found); // the destructor ran after the lock was released
        CHECK(!CloseHandle(handle) && CloseHandle(other));
    }
    // netplay's checkpoint: equal tables give equal digests, and each object's own state is in it.
    {
        auto event = std::make_shared<Event>(false, false);
        const uint32_t handle = CreateHandle(event);
        const uint64_t before = DigestKernelObjects(1);
        CHECK(DigestKernelObjects(1) == before);
        {
            std::lock_guard lock(g_kernelLock);
            event->signaled = true;
        }
        CHECK(DigestKernelObjects(1) != before);
        {
            std::lock_guard lock(g_kernelLock);
            event->signaled = false;
        }
        CHECK(DigestKernelObjects(1) == before);
        event->waiters = 1;
        event->Pulse();
        CHECK(event->Digest(1) != Event(false, false).Digest(1));
        CHECK(Semaphore(1, 4).Digest(1) != Semaphore(2, 4).Digest(1));
        Mutant owned;
        owned.Acquire(0x1000);
        CHECK(owned.Digest(1) != Mutant().Digest(1));
        CHECK(CloseHandle(handle) && DigestKernelObjects(1) != before);
    }
    const uint32_t start = PPC_CODE_BASE, exit = PPC_CODE_BASE + 4, apc = PPC_CODE_BASE + 8, waits = PPC_CODE_BASE + 12;
    PPC_LOOKUP_FUNC(g_memory.base, start) = Start;
    PPC_LOOKUP_FUNC(g_memory.base, exit) = Exit;
    PPC_LOOKUP_FUNC(g_memory.base, apc) = Apc;
    PPC_LOOKUP_FUNC(g_memory.base, waits) = WaitsForEvent;
    g_module.tlsDataSize = 0x10;
    g_module.tlsSlotCount = 4;
    g_module.tlsRawDataSize = 4;
    g_module.tlsRawData = g_memory.SystemAlloc(4);
    g_memory.Write<uint32_t>(g_module.tlsRawData, TlsMark);

    // Strict mode, in a child: the switches are read at the first refused call, before any here. An allowed target is
    // still skipped (r3 = 0); any other stops the game with abort().
    {
        char allow[] = "/tmp/arkeyan-guard-allow-XXXXXX";
        const int fd = mkstemp(allow);
        const char list[] = "# known\n0x12345678 # a comment\n\n";
        CHECK(fd >= 0 && write(fd, list, sizeof(list) - 1) == ssize_t(sizeof(list) - 1));
        close(fd);
        FILE* childLog = tmpfile();
        fflush(stderr);
        const pid_t child = fork();
        if (child == 0)
        {
            dup2(fileno(childLog), 2);
            signal(SIGABRT, [](int) { _exit(86); });
            setenv("ARKEYAN_GUARD_STRICT", "1", 1); // NOLINT(concurrency-mt-unsafe)
            setenv("ARKEYAN_GUARD_ALLOW", allow, 1); // NOLINT(concurrency-mt-unsafe)
            PPCContext strict{};
            strict.r3.u64 = 5;
            SsaBadIndirectCall(strict, g_memory.base, 0x12345678);
            const bool skipped = strict.r3.u64 == 0 && !CallGuest(strict, 0x12345678);
            CallGuest(strict, 0x00001000);
            _exit(skipped ? 0 : 1); // only reached without the stop
        }
        int status = 0;
        CHECK(child > 0 && waitpid(child, &status, 0) == child);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 86);
        std::string text;
        fseek(childLog, 0, SEEK_SET);
        for (int c; (c = fgetc(childLog)) != EOF;)
            text += char(c);
        fclose(childLog);
        unlink(allow);
        CHECK(Count(text, "0x12345678") == 2 && Count(text, "stopping") == 1);
        CHECK(text.find("host call to 0x00001000 refused") != std::string::npos);
    }

    // Host calls: a target in the code runs; one outside it (a corrupt callback, misaligned, past the end) is refused,
    // r3 = 0, logged once per target. Unchecked, the table read there gives a garbage host pc.
    PPCContext ctx{};
    ctx.r3.u64 = 41;
    CHECK(CallGuest(ctx, apc) && g_apcs == 41);
    std::string log = Stderr([&] {
        ctx.r3.u64 = 5;
        CHECK(!CallGuest(ctx, 0x12345678) && ctx.r3.u64 == 0);
        CHECK(!CallGuest(ctx, 0x12345678));
        CHECK(!CallGuest(ctx, apc + 2));
        CHECK(!CallGuest(ctx, uint32_t(PPC_CODE_BASE + PPC_CODE_SIZE)));
        CHECK(!CallGuest(ctx, 0));
    });
    CHECK(Count(log, "refused") == 4 && log.find("0x12345678") != std::string::npos);
    // A code address no function starts at (a boundary the translation missed) has no table entry: skipped too.
    const uint32_t missed = PPC_CODE_BASE + 0x20;
    log = Stderr([&] {
        ctx.r3.u64 = 5;
        CHECK(!CallGuest(ctx, missed) && ctx.r3.u64 == 0);
        ctx.r3.u64 = 5;
        SsaBadIndirectCall(ctx, g_memory.base, missed);
        CHECK(ctx.r3.u64 == 0);
    });
    CHECK(Count(log, "no recompiled function starts there") == 1);
    CHECK(Count(log, "Indirect call to unrecompiled guest code") == 1);
    CHECK(GuestCodeAddress(start) && GuestCodeAddress(uint32_t(PPC_CODE_BASE + PPC_CODE_SIZE - 4)) &&
          !GuestCodeAddress(uint32_t(PPC_CODE_BASE - 4)));

    // The reports read through pointers taken from the registers: once memory is corrupt they hold anything. A null
    // r13, a PCR whose KTHREAD word is 0, garbage r3 and r31: a report each, no second fault.
    {
        uint32_t pcr = g_memory.SystemAlloc(0x200);
        log = Stderr([&] {
            for (uint32_t r13 : { 0u, pcr, 0xFFFFFFF0u })
            {
                PPCContext bad{};
                bad.r13.u64 = r13;
                bad.r3.u64 = 5;
                bad.r31.u64 = 0xFFFFFFFF;
                bad.lr = 0x82000000 + r13;
                SsaBadIndirectCall(bad, g_memory.base, 0x12345678);
                CHECK(bad.r3.u64 == 0);
                PrintGuestLocation(&bad);
            }
        });
        CHECK(Count(log, "bad indirect call") == 3 && Count(log, "guest thread 0,") == 3);
    }

    // A thread started at an address outside the code, and an APC whose routine is: refused, no crash.
    log = Stderr([&] {
        auto bad = CreateGuestThread(0x00001000, 5, 0, StackSize, false, 0);
        Wait(bad);
        CHECK(bad->exited && bad->exitCode == 0);
        GuestThread target;
        QueueUserApc(target, { 0xDEAD0000, 1, 0, 0 });
        QueueUserApc(target, { apc, 1, 0, 0 });
        DeliverUserApcs(ctx, target);
    });
    CHECK(Count(log, "refused") == 2 && g_apcs == 42);

    // 2000 threads created and ended, one after the other (returning, or through ExitGuestThread): their blocks are
    // reused, the 256 MB system heap ("System heap exhausted" after about 1000) is never full.
    std::weak_ptr<GuestThread> first;
    int good = 0;
    log = Stderr([&] {
        for (uint32_t i = 0; i < 2000; i++)
        {
            auto thread = CreateGuestThread(i % 2 ? exit : start, i, 0, StackSize, false, 0);
            if (i == 0)
                first = thread;
            Wait(thread);
            good += thread->exitCode == (i % 2 ? 7 : i + 1);
        }
    });
    CHECK(good == 2000 && g_started == 1000 && g_dirtyStarts == 0);
    CHECK(Count(log, " exited, code 0x") == 2000);

    // The stall report: each live thread with its name, what it waits for, since when, and from where; a thread that
    // ends says so once, with its name, and leaves the report.
    {
        auto waiter = CreateGuestThread(waits, 0, 0, StackSize, false, 0);
        NameGuestThread(waiter->id, "Loading Thread");
        const std::string self = "thread " + std::to_string(waiter->id) + " \"Loading Thread\": waiting";
        std::string report;
        for (int i = 0; i < 200 && report.find(self) == std::string::npos; i++)
        {
            usleep(10000);
            report = Stderr([] { PrintGuestThreads("[stall]"); });
        }
        CHECK(report.find("[stall] " + self + " for 1 object (first 0x40001230)") != std::string::npos);
        CHECK(report.find("called from 0x82001234 < 0x82005678 < 0x8200ABC0\n") != std::string::npos);
        CHECK(g_chain == "0x82001234 < 0x82005678 < 0x8200ABC0");
        log = Stderr([&] {
            {
                std::lock_guard lock(g_kernelLock);
                g_event->signaled = true;
                g_event->WakeSleepers();
            }
            Wait(waiter);
        });
        CHECK(log.find("[thread] " + std::to_string(waiter->id) + " \"Loading Thread\" exited, code 0x") !=
              std::string::npos);
        report = Stderr([] { PrintGuestThreads("[stall]"); });
        CHECK(report.find("thread " + std::to_string(waiter->id) + " ") == std::string::npos);
    }
    // The first thread's KTHREAD went to a later thread, which replaced it in the dispatcher table.
    CHECK(first.expired());

    // A dispatcher header initialised again (the title's inlined KeInitializeEvent) gets a new host object, which
    // replaces the old one: the table kept one more object at each re-initialisation.
    uint32_t header = g_memory.SystemAlloc(0x10);
    g_memory.Write<uint8_t>(header, 1); // synchronization event
    std::weak_ptr<KernelObject> event = LookupDispatcher(header);
    CHECK(!event.expired() && LookupDispatcher(header) == event.lock());
    memset(g_memory.Translate(header), 0, 0x10);
    auto again = LookupDispatcher(header);
    CHECK(again != nullptr && event.expired());

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
