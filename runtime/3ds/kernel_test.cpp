// The 3DS host's kernel and services (3ds/) called as translated code calls them, on an address space of the test's:
// memory, configuration memory, handles, events, mutexes, semaphores, timers, the address arbiter between two
// threads, and requests to the service manager and services through the IPC buffer.
#include "host.h"
#include "ipc.h"
#include "kernel.h"
#include "platform/platform.h"
#include "services.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>

ArmFunc** g_armFuncTable;
uint32_t g_armCodeBase, g_armCodeSize;
extern "C" void ArmBadCall(ArmContext&, uint8_t*) {}

namespace
{
    int g_failures = 0;

    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            printf("FAIL %s\n", what);
            g_failures++;
        }
    }

    uint32_t Call(ctr::Kernel& kernel, ArmContext& ctx, uint32_t number, std::initializer_list<uint32_t> in)
    {
        uint32_t i = 0;
        for (const uint32_t word : in)
            ctx.r[i++] = word;
        kernel.Call(ctx, number);
        return ctx.r[0];
    }

    // A request through the thread's IPC buffer: the words, then a session's answer.
    uint32_t Request(
        ctr::Kernel& kernel, ArmContext& ctx, uint8_t* base, uint32_t session, std::initializer_list<uint32_t> words)
    {
        uint32_t i = 0;
        for (const uint32_t word : words)
            arm::Store<uint32_t>(base, ctx.tls + 0x80 + 4 * i++, word);
        if (Call(kernel, ctx, 0x32, { session }) != ctr::Success)
            return 0xFFFFFFFF;
        return arm::Load<uint32_t>(base, ctx.tls + 0x84);
    }

    uint32_t Reply(uint8_t* base, const ArmContext& ctx, uint32_t i)
    {
        return arm::Load<uint32_t>(base, ctx.tls + 0x80 + 4 * i);
    }
}

int main()
{
    uint8_t* base = PlatformReserveMemory(0x100000000ull);
    if (base == nullptr)
        return 1;
    ctr::Kernel kernel(base);
    ctr::Host host;
    ctr::Services services(kernel, host);
    kernel.makeService = [&](const std::string& name) { return services.Get(name); };
    ArmContext& ctx = kernel.AdoptMain().ctx;
    using namespace ctr;

    Expect(arm::Load<uint32_t>(base, ConfigMemory + 0x40) == ApplicationMemory &&
               arm::Load<uint8_t>(base, ConfigMemory + 0x14) == 1 && arm::Load<uint8_t>(base, ConfigMemory + 0x03) == 2,
        "configuration memory");

    // Memory: the heap at the address asked for, the linear heap where the kernel puts it, refusals outside.
    Expect(Call(kernel, ctx, 0x01, { 3, HeapBase, 0, 0x10000 }) == Success && ctx.r[1] == HeapBase, "heap commit");
    Expect(Call(kernel, ctx, 0x01, { 0x10003, 0, 0, 0x1800 }) == Success && ctx.r[1] == LinearBase, "linear commit");
    Call(kernel, ctx, 0x01, { 0x10003, 0, 0, 0x1000 });
    Expect(ctx.r[1] == LinearBase + 0x2000, "the next linear block, page-aligned");
    Expect(Call(kernel, ctx, 0x01, { 3, CodeBase, 0, 0x1000 }) == InvalidAddress, "a commit over the code");
    Expect(Call(kernel, ctx, 0x01, { 0x10003, 0, 0, 0x10000000 }) == InvalidAddress, "more than the linear heap");
    // A stack's mirror: mapped, written there, unmapped; the original holds what was written.
    arm::Store<uint32_t>(base, HeapBase + 0x100, 0x11111111);
    Call(kernel, ctx, 0x01, { 4, 0x0E000000, HeapBase, 0x1000 });
    Expect(arm::Load<uint32_t>(base, 0x0E000100) == 0x11111111, "the mirror shows the original");
    arm::Store<uint32_t>(base, 0x0E000100, 0x22222222);
    Call(kernel, ctx, 0x01, { 5, 0x0E000000, HeapBase, 0x1000 });
    Expect(arm::Load<uint32_t>(base, HeapBase + 0x100) == 0x22222222, "and gives back what was written to it");
    Expect(PhysicalOf(LinearBase + 0x10) == 0x20000010 && VirtualOf(0x18000020) == VramBase + 0x20 &&
               PhysicalOf(HeapBase) == 0,
        "the GPU's addresses");

    // Events: a wait that times out, then one that ends on the signal; a one-shot event resets.
    Call(kernel, ctx, 0x17, { 0, uint32_t(ResetType::OneShot) });
    const uint32_t event = ctx.r[1];
    Expect(Call(kernel, ctx, 0x24, { event, 0, 1000000, 0 }) == Timeout, "a wait that times out");
    Call(kernel, ctx, 0x18, { event });
    Expect(Call(kernel, ctx, 0x24, { event, 0, 0xFFFFFFFF, 0x7FFFFFFF }) == Success, "a signaled event");
    Expect(Call(kernel, ctx, 0x24, { event, 0, 0, 0 }) == Timeout, "reset by the wait");

    // A mutex taken twice by its owner, released twice; a semaphore's count.
    Call(kernel, ctx, 0x13, { 0, 1 });
    const uint32_t mutex = ctx.r[1];
    Expect(Call(kernel, ctx, 0x24, { mutex, 0, 0, 0 }) == Success, "the owner takes it again");
    Expect(Call(kernel, ctx, 0x14, { mutex }) == Success && Call(kernel, ctx, 0x14, { mutex }) == Success,
        "released twice");
    Call(kernel, ctx, 0x15, { 0, 1, 2 });
    const uint32_t semaphore = ctx.r[1];
    Expect(Call(kernel, ctx, 0x24, { semaphore, 0, 0, 0 }) == Success, "a count to take");
    Expect(Call(kernel, ctx, 0x24, { semaphore, 0, 0, 0 }) == Timeout, "none left");
    Expect(Call(kernel, ctx, 0x16, { 0, semaphore, 5 }) == Success && ctx.r[1] == 0, "released, up to its maximum");

    // WaitSynchronizationN: the index of the one ready.
    arm::Store<uint32_t>(base, HeapBase, event);
    arm::Store<uint32_t>(base, HeapBase + 4, semaphore);
    Call(kernel, ctx, 0x25, { 0, HeapBase, 2, 0, 0 });
    Expect(ctx.r[0] == Success && ctx.r[1] == 1, "the second of two");

    // A timer every 2 ms.
    Call(kernel, ctx, 0x1A, { 0, uint32_t(ResetType::OneShot) });
    const uint32_t timer = ctx.r[1];
    Call(kernel, ctx, 0x1B, { timer, 2000000, 2000000, 0, 0 });
    Expect(Call(kernel, ctx, 0x24, { timer, 0, 100000000, 0 }) == Success &&
               Call(kernel, ctx, 0x24, { timer, 0, 100000000, 0 }) == Success,
        "a timer fires again");

    // The arbiter: a second thread waits on a word until this one signals it.
    Call(kernel, ctx, 0x21, {});
    const uint32_t arbiter = ctx.r[1];
    arm::Store<uint32_t>(base, HeapBase + 0x100, 0);
    std::atomic<int> woken{ 0 };
    std::thread waiter([&] {
        ArmContext& other = kernel.AdoptMain().ctx;
        if (Call(kernel, other, 0x22, { arbiter, HeapBase + 0x100, 1, 1 }) == Success)
            woken = 1;
        kernel.Leave();
    });
    Call(kernel, ctx, 0x0A, { 20000000, 0 }); // one core: the other thread runs while this one sleeps
    Expect(woken == 0, "a wait while the word is below the value");
    Call(kernel, ctx, 0x22, { arbiter, HeapBase + 0x100, 0, 1 });
    Call(kernel, ctx, 0x0A, { 20000000, 0 }); // the woken thread takes the core and leaves
    waiter.join();
    Expect(woken == 1, "woken by the signal");
    Expect(Call(kernel, ctx, 0x22, { arbiter, HeapBase + 0x100, 3, 1, 1000000, 0 }) == Timeout,
        "a wait with a timeout runs out");
    Expect(Call(kernel, ctx, 0x22, { 0x1234, HeapBase, 0, 1 }) == InvalidHandle, "no arbiter");

    // The service manager, then services through it.
    memcpy(base + HeapBase + 0x200, "srv:", 5);
    Expect(Call(kernel, ctx, 0x2D, { 0, HeapBase + 0x200 }) == Success, "the service manager's port");
    const uint32_t srv = ctx.r[1];
    Expect(Request(kernel, ctx, base, srv, { 0x00010002, 0x20 }) == Success, "RegisterClient");
    const auto open = [&](const char* name) {
        uint32_t words[2] = {};
        memcpy(words, name, strlen(name));
        Request(kernel, ctx, base, srv, { 0x00050100, words[0], words[1], uint32_t(strlen(name)), 0 });
        return Reply(base, ctx, 3);
    };
    const uint32_t apt = open("APT:U"), cfg = open("cfg:u");
    Expect(apt != 0 && cfg != 0 && apt != cfg, "two services");
    Request(kernel, ctx, base, apt, { 0x00020080, 0x300, 0 });
    const uint32_t parameter = Reply(base, ctx, 4);
    Expect(Request(kernel, ctx, base, apt, { 0x00030040, 0 }) == Success &&
               Call(kernel, ctx, 0x24, { parameter, 0, 0, 0 }) == Success,
        "APT wakes the program once enabled");
    Expect(Request(kernel, ctx, base, apt, { 0x000D0080, 0x300, 0x1000 }) == Success && Reply(base, ctx, 3) == 1,
        "the wake-up parameter");
    Expect(Request(kernel, ctx, base, apt, { 0x000D0080, 0x300, 0x1000 }) != Success, "only once");
    Request(kernel, ctx, base, cfg, { 0x00010082, 1, 0x000A0002, 0, HeapBase + 0x300 });
    Expect(arm::Load<uint8_t>(base, HeapBase + 0x300) == 1, "the language: English");
    Expect(Request(kernel, ctx, base, cfg, { 0x00020000 }) == Success && Reply(base, ctx, 2) == 2, "the region");

    // The rest.
    Call(kernel, ctx, 0x28, {});
    const uint64_t first = ctx.r[0] | uint64_t(ctx.r[1]) << 32;
    Call(kernel, ctx, 0x0A, { 2000000, 0 });
    Call(kernel, ctx, 0x28, {});
    Expect((ctx.r[0] | uint64_t(ctx.r[1]) << 32) > first + 268111856ull / 1000, "ticks go on through a sleep");
    Expect(Call(kernel, ctx, 0x7F, {}) == NotImplemented, "an unknown call");
    Expect(Call(kernel, ctx, 0x23, { event }) == Success && Call(kernel, ctx, 0x23, { event }) == InvalidHandle,
        "closed, then closed again");

    printf(g_failures == 0 ? "OK\n" : "%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
