// The 3DS host's kernel and services (3ds/) called as translated code calls them, on an address space of the test's:
// memory, configuration memory, handles, events, mutexes, semaphores, timers, the address arbiter between two
// threads, priority on the one core, and requests to the service manager and services through the IPC buffer.
#include "host.h"
#include "host/portal_backend.h"
#include "ipc.h"
#include "kernel.h"
#include "platform/platform.h"
#include "services.h"
#include "y2r.h"
#include <SDL3/SDL_hints.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <share.h>
#endif

ArmFunc** g_armFuncTable;
uint32_t g_armCodeBase, g_armCodeSize;
extern "C" void ArmBadCall(ArmContext&, uint8_t*) {}

namespace
{
    void HalfwordTarget(ArmContext&, uint8_t*) {}

    // A program's thread that ends in the middle of a function, by ExitThread.
    ctr::Kernel* g_leaving = nullptr;
    std::atomic<int> g_left = 0;
    struct HostThread
    {
        int id = 1;
        ~HostThread() { g_left += id; }
    };
    void LeavingTarget(ArmContext& ctx, uint8_t*)
    {
        thread_local HostThread host;
        host.id = 1;
        g_leaving->Call(ctx, 0x09);
        g_left += 1000; // not reached
    }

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

    // GPU engines that read a command list only once the test lets them, after the program wrote over it.
    struct HeldEngines : ctr::GpuEngines
    {
        uint8_t* base = nullptr;
        std::atomic<bool> release{ false }, done{ false };
        std::atomic<int> runs{ 0 };
        std::vector<uint8_t> seen;
        void RunCommandList(uint32_t address, uint32_t size, const uint8_t* data) override
        {
            while (!release)
                std::this_thread::yield();
            const uint8_t* from = data ? data : base + ctr::VirtualOf(address);
            if (runs == 0)
                seen.assign(from, from + size);
            done = true;
            runs++;
        }
        void MemoryFill(uint32_t, uint32_t, uint32_t, uint32_t) override {}
        void DisplayTransfer(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) override {}
        void TextureCopy(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) override {}
        void MemoryWritten(uint32_t, uint32_t) override {}
    };

    // A portal that answers a read of one block with 16 bytes of the block's number.
    class BlockPortal : public PortalBackend
    {
    public:
        const char* Name() const override { return "test"; }
        bool IsConnected() override { return true; }
        bool Write(const uint8_t* command, size_t size) override
        {
            if (size < 3 || command[0] != 'Q' || command[1] >> 4 != 1)
                return true;
            std::vector<uint8_t> answer(32, 0);
            answer[0] = 'Q', answer[1] = command[1], answer[2] = command[2];
            memset(answer.data() + 3, command[2], 16);
            m_answers.push_back(answer);
            return true;
        }
        void Status(uint8_t counter, uint8_t figures = 1)
        {
            std::vector<uint8_t> status(32, 0);
            status[0] = 'S', status[1] = figures, status[5] = counter, status[6] = 1;
            m_answers.push_back(status);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            if (m_answers.empty())
                return 0;
            const size_t size = std::min(capacity, m_answers.front().size());
            memcpy(report, m_answers.front().data(), size);
            m_answers.pop_front();
            return size;
        }

    private:
        std::deque<std::vector<uint8_t>> m_answers;
    };
}

int main()
{
    ArmFunc* functions[] = { ArmBadCall, HalfwordTarget };
    g_armCodeBase = 0x1000;
    g_armCodeSize = 4;
    g_armFuncTable = functions;
    ArmContext lookup{};
    Expect(arm::Target(lookup, 0x1002) == HalfwordTarget && arm::Target(lookup, 0x1003) == HalfwordTarget,
        "Thumb targets ignore bit zero and keep bit one");
    Expect(arm::Target(lookup, 0x1005) == ArmBadCall, "Thumb target range is checked after normalization");
    g_armFuncTable = nullptr;
    g_armCodeBase = g_armCodeSize = 0;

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

    // y2r: an 8x8 frame of 4:2:0 planes, its lines 8 bytes apart in a 16-byte stride, to RGB8 in one 8x8 tile.
    {
        Y2rSetup setup;
        Y2rStandard(setup, 2); // BT.601, video range: 235 is white, 16 black
        setup.input = 1;
        setup.output = 1;
        setup.alignment = 1;
        setup.width = setup.lines = 8;
        const uint32_t planes = HeapBase + 0x1000, out = HeapBase + 0x2000;
        setup.y = { planes, 64, 8, 8 };
        setup.u = { planes + 0x100, 16, 0, 0 };
        setup.v = { planes + 0x200, 16, 0, 0 };
        setup.out = { out, 192, 0, 0 };
        std::memset(base + planes, 235, 0x100);
        std::memset(base + planes + 0x100, 128, 0x200);
        base[planes + 16 * 2 + 1] = 16; // (1, 2): black, Z order 9
        Y2rConvert(setup, base);
        Expect(base[out] == 255 && base[out + 2] == 255 && base[out + 9 * 3] == 0 && base[out + 9 * 3 + 2] == 0 &&
                   base[out + 8 * 3] == 255,
            "y2r: 4:2:0 planes with a gap to an 8x8 tile of RGB8");
    }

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

    // One core by priority: a thread of higher priority woken by a signal runs before the signaller goes on.
    Call(kernel, ctx, 0x17, { 0, uint32_t(ResetType::OneShot) });
    const uint32_t wake = ctx.r[1];
    std::atomic<int> ran{ 0 };
    std::thread high([&] {
        Thread& thread = kernel.AdoptMain();
        thread.priority = 0x20;
        if (Call(kernel, thread.ctx, 0x24, { wake, 0, 0xFFFFFFFF, 0x7FFFFFFF }) == Success)
            ran = 1;
        kernel.Leave();
    });
    Call(kernel, ctx, 0x0A, { 20000000, 0 }); // it waits
    std::atomic<int> equal{ 0 };
    std::thread same([&] {
        kernel.AdoptMain(); // the main thread's priority: waits for the core
        equal = 1;
        kernel.Leave();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20)); // queued behind this thread, which keeps the core
    Call(kernel, ctx, 0x18, { wake });
    Expect(ran == 1, "the woken thread of higher priority ran first");
    Expect(equal == 0, "the preempted thread goes on before one of its priority queued earlier");
    high.join();
    Call(kernel, ctx, 0x0A, { 20000000, 0 });
    same.join();
    Expect(equal == 1, "then the other one runs");

    // A thread that makes no system call (a loop of translated code) yields once a higher one wakes from a sleep.
    std::atomic<int> slept{ 0 };
    std::atomic<bool> asleep{ false };
    std::thread sleeper([&] {
        Thread& thread = kernel.AdoptMain();
        thread.priority = 0x20;
        asleep = true;
        Call(kernel, thread.ctx, 0x0A, { 30000000, 0 });
        slept = 1;
        kernel.Leave();
    });
    while (!asleep)
        Call(kernel, ctx, 0x0A, { 1000000, 0 }); // it takes the core, then sleeps
    bool asked = false;
    for (auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        slept == 0 && std::chrono::steady_clock::now() < until;)
        if (__atomic_load_n(&ctx.preempt, __ATOMIC_RELAXED))
        {
            asked = true;
            Call(kernel, ctx, ArmYield, {});
        }
    Expect(asked && slept == 1, "a loop asked to yield to a thread of higher priority");
    sleeper.join();

    // A thread of lower priority runs only while the others wait, and not at all through a wait that is over at once.
    Call(kernel, ctx, 0x17, { 0, uint32_t(ResetType::OneShot) });
    const uint32_t handoff = ctx.r[1];
    std::atomic<int> low{ 0 };
    std::atomic<uint32_t> lowHandle{ 0 };
    std::thread lower([&] {
        Thread& thread = kernel.AdoptMain();
        thread.priority = 0x38;
        Call(kernel, thread.ctx, 0x27, { 0, CurrentThread });
        lowHandle = thread.ctx.r[1];
        Call(kernel, thread.ctx, 0x24, { handoff, 0, 0xFFFFFFFF, 0x7FFFFFFF });
        low = 1;
        kernel.Leave();
    });
    while (lowHandle == 0)
        Call(kernel, ctx, 0x0A, { 1000000, 0 });
    Call(kernel, ctx, 0x0A, { 20000000, 0 }); // it waits
    Call(kernel, ctx, 0x18, { handoff });
    Expect(Call(kernel, ctx, 0x24, { handoff, 0, 0, 0 }) == Timeout, "a one-shot event belongs to the thread it woke");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Expect(low == 0, "which waits for the core, of lower priority");
    Call(kernel, ctx, 0x0C, { lowHandle, 0x28 });
    Expect(low == 1, "and runs at once when its priority is raised above the running one's");
    lower.join();

    // No wake-up is lost: two threads hand a pair of semaphores to each other.
    Call(kernel, ctx, 0x15, { 0, 0, 1 });
    const uint32_t ping = ctx.r[1];
    Call(kernel, ctx, 0x15, { 0, 0, 1 });
    const uint32_t pong = ctx.r[1];
    std::thread partner([&] {
        ArmContext& own = kernel.AdoptMain(1).ctx; // the other core: both really run at once
        for (int i = 0; i < 20000; i++)
        {
            Call(kernel, own, 0x24, { ping, 0, 0xFFFFFFFF, 0x7FFFFFFF });
            Call(kernel, own, 0x16, { 0, pong, 1 });
        }
        kernel.Leave();
    });
    int lost = 0;
    for (int i = 0; i < 20000; i++)
    {
        Call(kernel, ctx, 0x16, { 0, ping, 1 });
        lost += Call(kernel, ctx, 0x24, { pong, 0, 2000000000, 0 }) != Success;
    }
    partner.join();
    Expect(lost == 0, "no wake-up lost between two threads");

    // A thread of the system core runs while this one keeps the application's.
    std::atomic<int> beside{ 0 };
    std::thread system([&] {
        ArmContext& own = kernel.AdoptMain(1).ctx;
        beside = Call(kernel, own, 0x11, {}) == 1 ? 1 : 2;
        kernel.Leave();
    });
    for (auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        beside == 0 && std::chrono::steady_clock::now() < until;)
        std::this_thread::yield();
    Expect(beside == 1, "the system core's thread runs beside the application's, and knows its core");
    Call(kernel, ctx, 0x0A, { 1000000, 0 });
    system.join();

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
    // A library applet (the error display): its response to the program's request, then its exit with the buffer.
    Request(kernel, ctx, base, apt, { 0x00180040, 0x406 });
    Expect(Request(kernel, ctx, base, apt, { 0x00090040, 0x406 }) == Success && Reply(base, ctx, 2) == 1,
        "the library applet is registered once prepared");
    Request(kernel, ctx, base, apt, { 0x000C0104, 0x300, 0x406, 2, 0, 0, 0, 2, 0 });
    Expect(Call(kernel, ctx, 0x24, { parameter, 0, 0, 0 }) == Success &&
               Request(kernel, ctx, base, apt, { 0x000D0080, 0x300, 0x1000 }) == Success &&
               Reply(base, ctx, 2) == 0x406 && Reply(base, ctx, 3) == 3,
        "the library applet's response");
    arm::Store<uint32_t>(base, HeapBase + 0x600, 0x201);
    Request(kernel, ctx, base, apt, { 0x001E0084, 0x406, 4, 0, 0, 4 << 14 | 2, HeapBase + 0x600 });
    arm::Store<uint32_t>(base, ctx.tls + 0x184, HeapBase + 0x700);
    Expect(Call(kernel, ctx, 0x24, { parameter, 0, 0, 0 }) == Success &&
               Request(kernel, ctx, base, apt, { 0x000D0080, 0x300, 0x1000 }) == Success &&
               Reply(base, ctx, 2) == 0x406 && Reply(base, ctx, 3) == 10 && Reply(base, ctx, 4) == 4 &&
               arm::Load<uint32_t>(base, HeapBase + 0x700) == 0x201,
        "the library applet closes at once, its buffer given back");
    Request(kernel, ctx, base, cfg, { 0x00010082, 1, 0x000A0002, 0, HeapBase + 0x300 });
    Expect(arm::Load<uint8_t>(base, HeapBase + 0x300) == 1, "the language: English");
    Expect(Request(kernel, ctx, base, cfg, { 0x00020000 }) == Success && Reply(base, ctx, 2) == 2, "the region");

    // ir:USER: the wireless portal's read of two blocks at once, made of two reads of one block.
    BlockPortal portal;
    host.portal = &portal;
    const uint32_t ir = open("ir:USER");
    Expect(Request(kernel, ctx, base, ir, { 0x000702C0 }) == Success &&
               Request(kernel, ctx, base, ir, { 0x00130000 }) == Success && Reply(base, ctx, 2) == 2,
        "ir:USER connected to the portal");
    const uint8_t read[] = { 0xFF, 0xFF, 0xFF, 'Q', 0x21, 4 };
    memcpy(base + HeapBase + 0x400, read, sizeof(read));
    Request(kernel, ctx, base, ir, { 0x000E0042, sizeof(read), sizeof(read) << 4 | 0xA, HeapBase + 0x400 });
    Expect(Request(kernel, ctx, base, ir, { 0x00100042, 0x100, 0x100 << 4 | 0xC, HeapBase + 0x500 }) == Success &&
               Reply(base, ctx, 2) == 35,
        "the two blocks in one answer");
    const uint8_t* answer = base + HeapBase + 0x500;
    Expect(answer[0] == 'Q' && answer[1] == 0x21 && answer[2] == 4 && answer[3] == 4 && answer[18] == 4 &&
               answer[19] == 5 && answer[34] == 5,
        "the answer: the request, then block 4 and block 5");
    // The status the portal sends by itself, many a frame: only the newest waits, not to delay the answers.
    portal.Status(1);
    portal.Status(2);
    portal.Status(3);
    const uint8_t query[] = { 0xFF, 0xFF, 0xFF, 'Q', 0x10, 7 };
    memcpy(base + HeapBase + 0x400, query, sizeof(query));
    Request(kernel, ctx, base, ir, { 0x000E0042, sizeof(query), sizeof(query) << 4 | 0xA, HeapBase + 0x400 });
    Request(kernel, ctx, base, ir, { 0x00100042, 0x100, 0x100 << 4 | 0xC, HeapBase + 0x500 });
    Expect(answer[0] == 'S' && answer[5] == 3 && Reply(base, ctx, 3) == 1, "the newest status, then the answer");
    Request(kernel, ctx, base, ir, { 0x00100042, 0x100, 0x100 << 4 | 0xC, HeapBase + 0x500 });
    Expect(answer[0] == 'Q' && answer[2] == 7 && Reply(base, ctx, 3) == 0, "the answer next");
    // The program talks to an empty portal: it asks for a figure, until one stands there or it stops talking.
    portal.Status(4, 0);
    host.VBlank();
    Expect(host.portalAsked, "an empty portal the program reads: a figure is asked for");
    portal.Status(5);
    host.VBlank();
    Expect(!host.portalAsked, "a figure on the portal");
    portal.Status(6, 0);
    host.VBlank();
    Expect(host.portalAsked, "the figure taken off");
    for (int i = 0; i < 60; i++)
        host.VBlank();
    Expect(!host.portalAsked, "the program done with the portal");
    // The same read with the received packets in shared memory (Giants): a header at 0x10 (first, next, count), a
    // table at 0x20 (offset, size), then the packets: 0xA5, the network id, the size, the report, a check byte.
    constexpr uint32_t IrShared = HeapBase + 0x2000;
    Call(kernel, ctx, 0x1E, { 0, IrShared, 0x1000, 3 });
    Expect(Request(kernel, ctx, base, ir, { 0x00180182, 0x1000, 0x800, 16, 0x400, 8, 4, 0, ctx.r[1] }) == Success &&
               arm::Load<uint8_t>(base, IrShared + 0xE) != 0 && arm::Load<uint8_t>(base, IrShared + 8) == 2,
        "ir:USER on shared memory, connected");
    memcpy(base + HeapBase + 0x400, read, sizeof(read));
    Request(kernel, ctx, base, ir, { 0x000E0042, sizeof(read), sizeof(read) << 4 | 0xA, HeapBase + 0x400 });
    const uint32_t head = arm::Load<uint32_t>(base, IrShared + 0x10),
                   packets = arm::Load<uint32_t>(base, IrShared + 0x18);
    bool found = false;
    for (uint32_t k = 0; k < packets; k++)
    {
        const uint32_t at = IrShared + 0x20 + (head + k) % 16 * 8;
        const uint32_t length = arm::Load<uint32_t>(base, at + 4);
        const uint8_t* packet = base + IrShared + 0x20 + 16 * 8 + arm::Load<uint32_t>(base, at);
        found |= packet[0] == 0xA5 && (packet[2] & 0x40) == 0 && (packet[2] & 63) == 35 && length == 3 + 35 + 1 &&
                 packet[3] == 'Q' && packet[4] == 0x21 && packet[5] == 4 && packet[6] == 4 && packet[22] == 5;
    }
    Expect(packets >= 1 && arm::Load<uint32_t>(base, IrShared + 0x14) == (head + packets) % 16 && found,
        "the answer in shared memory");
    Expect(Request(kernel, ctx, base, ir, { 0x00190040, packets }) == Success &&
               arm::Load<uint32_t>(base, IrShared + 0x18) == 0 &&
               arm::Load<uint32_t>(base, IrShared + 0x10) == (head + packets) % 16,
        "ReleaseReceivedData frees them");
    for (uint8_t counter = 10; counter < 14; counter++)
    {
        portal.Status(counter);
        host.VBlank();
    }
    Expect(arm::Load<uint32_t>(base, IrShared + 0x18) == 1, "one status at a time in shared memory");
    Request(kernel, ctx, base, ir, { 0x000E0042, sizeof(read), sizeof(read) << 4 | 0xA, HeapBase + 0x400 });
    const uint32_t second = IrShared + 0x20 + (arm::Load<uint32_t>(base, IrShared + 0x10) + 1) % 16 * 8;
    Expect(arm::Load<uint32_t>(base, IrShared + 0x18) == 2 &&
               base[IrShared + 0x20 + 16 * 8 + arm::Load<uint32_t>(base, second) + 3] == 'Q',
        "the answer right behind it");
    Request(kernel, ctx, base, ir, { 0x00190040, 2 });
    Expect(arm::Load<uint32_t>(base, IrShared + 0x18) == 1 &&
               base[IrShared + 0x20 + 16 * 8 +
                    arm::Load<uint32_t>(base, IrShared + 0x20 + arm::Load<uint32_t>(base, IrShared + 0x10) % 16 * 8) +
                    3 + 5] == 13,
        "then the newest status");
    host.portal = nullptr;

    // gsp::Gpu: a command list runs as it was when queued, though the program writes its next one there at once.
    HeldEngines engines;
    engines.base = base;
    host.gpu = &engines;
    const uint32_t gsp = open("gsp::Gpu");
    Call(kernel, ctx, 0x17, { 0, uint32_t(ResetType::OneShot) });
    Request(kernel, ctx, base, gsp, { 0x00130042, 1, 0, ctx.r[1] });
    constexpr uint32_t Shared = SharedBase + 0x200000;
    Expect(Call(kernel, ctx, 0x1F, { Reply(base, ctx, 4), Shared, 3, 3 }) == Success, "gsp::Gpu's shared memory");
    arm::Store<uint32_t>(base, LinearBase + 0x100, 0x11111111);
    arm::Store<uint32_t>(base, LinearBase + 0x104, 0x22222222);
    const uint32_t list[8] = { 0x01, LinearBase + 0x100, 8 };
    for (uint32_t i = 0; i < 8; i++)
        arm::Store<uint32_t>(base, Shared + 0x820 + i * 4, list[i]);
    arm::Store<uint32_t>(base, Shared + 0x800, 1 << 8);
    Expect(Request(kernel, ctx, base, gsp, { 0x000C0000 }) == Success, "TriggerCmdReqQueue");
    arm::Store<uint32_t>(base, LinearBase + 0x100, 0x33333333);
    // The next command, queued while the GPU is busy, without asking again: the GPU service takes it by itself.
    for (uint32_t i = 0; i < 8; i++)
        arm::Store<uint32_t>(base, Shared + 0x840 + i * 4, list[i]);
    arm::Store<uint32_t>(base, Shared + 0x800, 2 << 8);
    engines.release = true;
    for (int i = 0; i < 2000 && !engines.done; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Expect(engines.done && engines.seen.size() == 8 && engines.seen[0] == 0x11 && engines.seen[4] == 0x22,
        "the command list as it was queued");
    for (int i = 0; i < 2000 && arm::Load<uint32_t>(base, Shared + 0x800) >> 8 & 0xFF; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Expect((arm::Load<uint32_t>(base, Shared + 0x800) >> 8 & 0xFF) == 0 && engines.runs == 2,
        "the queue emptied, the command queued later run too");
    // The second register set is not the right eye's picture: the left one is shown whichever set is chosen.
    const uint32_t shown[8] = { 1 << 8, 1, LinearBase + 0x1000, LinearBase + 0x2000, 720, 1 };
    for (uint32_t i = 0; i < 8; i++)
        arm::Store<uint32_t>(base, Shared + 0x200 + i * 4, shown[i]);
    host.VBlank();
    Expect(host.top.address == LinearBase + 0x1000 && host.top.stride == 720 && host.top.format == 1,
        "the left eye's picture on the top screen");
    host.gpu = nullptr;

    // The sound processor: the state "start" written as a halfword from a 4-byte buffer whose top half is stale.
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    const uint32_t dsp = open("dsp::DSP");
    Call(kernel, ctx, 0x17, { 0, uint32_t(ResetType::OneShot) });
    const uint32_t audio = ctx.r[1];
    Expect(Request(kernel, ctx, base, dsp, { 0x00150082, 2, 2, 0, audio }) == Success, "RegisterInterruptEvents");
    arm::Store<uint32_t>(base, HeapBase + 0x600, 0x00890000);
    Expect(Request(kernel, ctx, base, dsp, { 0x000D0082, 2, 4, 4 << 14 | 2, HeapBase + 0x600 }) == Success &&
               Call(kernel, ctx, 0x24, { audio, 0, 0, 0 }) == Success,
        "the start state on the audio pipe interrupts");

    // Threads that end and are closed give their thread-local slot back: more threads over a run than slots.
    {
        ArmFunc* entries[] = { LeavingTarget, HalfwordTarget };
        g_leaving = &kernel;
        g_armCodeBase = 0x1000;
        g_armCodeSize = 4;
        g_armFuncTable = entries;
        bool created = true;
        std::vector<uint32_t> kept;
        for (int i = 0; i < 70 && created; ++i)
        {
            created = Call(kernel, ctx, 0x08, { 0x30, 0x1002, 0, HeapBase + 0x8000, 0 }) == Success;
            const uint32_t thread = ctx.r[1];
            if (created)
                Call(kernel, ctx, 0x24, { thread, 0, 0xFFFFFFFF, 0x7FFFFFFF });
            if (created && i >= 60)
                kept.push_back(thread); // ended, its handle open: its slot stays taken
            else if (created)
                Call(kernel, ctx, 0x23, { thread });
        }
        Expect(created, "70 threads, one after another");
        for (int i = 0; i < 100 && created; ++i) // each ended at once: only the open handles hold slots
        {
            created = Call(kernel, ctx, 0x08, { 0x30, 0x1002, 0, HeapBase + 0x8000, 0 }) == Success;
            if (created)
            {
                kept.push_back(ctx.r[1]);
                Call(kernel, ctx, 0x24, { ctx.r[1], 0, 0xFFFFFFFF, 0x7FFFFFFF });
            }
        }
        Expect(kept.size() == 63, "an ended thread keeps its slot until its handle is closed");
        for (const uint32_t thread : kept)
            Call(kernel, ctx, 0x23, { thread });
        for (int i = 0; i < 20; ++i)
            if (Call(kernel, ctx, 0x08, { 0x30, 0x1000, 0, HeapBase + 0x8000, 0 }) == Success)
            {
                const uint32_t thread = ctx.r[1];
                Call(kernel, ctx, 0x24, { thread, 0, 0xFFFFFFFF, 0x7FFFFFFF });
                Call(kernel, ctx, 0x23, { thread });
            }
        for (int i = 0; i < 500 && g_left < 20; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        Expect(g_left == 20, "ExitThread ends the host's thread too");
        g_armFuncTable = nullptr;
        g_armCodeBase = g_armCodeSize = 0;
    }

    // The save data: in memory until it is committed, then on the disk with a backup of what it replaces.
    {
        namespace fs = std::filesystem;
        const fs::path scratch = fs::temp_directory_path() / "arkeyan-ctr-save-test", saves = scratch / "saves",
                       folder = saves / "id";
        std::error_code error;
        fs::remove_all(scratch, error);
        const uint8_t one[4] = { 1, 2, 3, 4 }, two[2] = { 9, 9 };
        uint8_t back[8] = {};
        {
            SaveData save;
            save.Load(saves, folder);
            Expect(save.List("").empty() && !save.IsFile("a/b.bin"), "a new save is empty");
            Expect(!save.Create("a/b.bin", 4), "no file in a folder that is not there");
            Expect(save.CreateFolder("a") && !save.CreateFolder("a") && save.Create("a/b.bin", 4), "a folder, a file");
            Expect(!save.Create("a/b.bin", 4) && !save.Create("huge", 1ull << 40), "nor twice, nor a huge one");
            Expect(save.Write("a/b.bin", 0, one, 4) == 4 && save.Read("a/b.bin", 1, back, 8) == 3 && back[0] == 2,
                "written and read back");
            Expect(save.Write("a/b.bin", 1ull << 40, one, 4) == 0, "nothing past the largest file");
            Expect(!fs::exists(folder / "a" / "b.bin"), "nothing on the disk before the commit");
            Expect(save.Commit() && fs::file_size(folder / "a" / "b.bin", error) == 4, "the commit writes it");
            save.Write("a/b.bin", 4, two, 2); // never committed
        }
        SaveData save;
        save.Load(saves, folder);
        Expect(save.Size("a/b.bin") == 4 && save.IsFolder("a") && save.List("a").size() == 1 &&
                   save.List("").size() == 1 && save.List("")[0].folder,
            "the next start finds the committed one");
        save.Write("a/b.bin", 0, two, 2);
        Expect(save.Commit() && save.Read("a/b.bin", 0, back, 4) == 4 && back[0] == 9 && back[2] == 3, "changed");
        Expect(fs::exists(scratch / "saves-backup", error), "the version before is in the backups");
        save.Format();
        Expect(save.Commit() && !fs::exists(folder / "a" / "b.bin", error), "formatted, then committed");

        // A file that another program holds is no empty save: the program would write a new one over it.
        const fs::path held = folder / "held.bin";
        std::ofstream(held, std::ios::binary) << "saved";
        Expect(save.Load(saves, folder) && save.Size("held.bin") == 5, "read again");
#ifdef _WIN32
        FILE* const holder = _wfsopen(held.c_str(), L"rb", _SH_DENYRW);
        Expect(!save.Load(saves, folder), "a save that cannot be read is told");
        fclose(holder);
#else
        fs::permissions(held, fs::perms::none, error);
        Expect(
            !save.Load(saves, folder) || std::ifstream(held).good(), "a save that cannot be read is told"); // or root
#endif
        fs::remove_all(scratch, error);
    }

    // The rest.
    Call(kernel, ctx, 0x28, {});
    const uint64_t first = ctx.r[0] | uint64_t(ctx.r[1]) << 32;
    Call(kernel, ctx, 0x0A, { 2000000, 0 });
    Call(kernel, ctx, 0x28, {});
    Expect((ctx.r[0] | uint64_t(ctx.r[1]) << 32) > first + 268111856ull / 1000, "ticks go on through a sleep");
    Expect(Call(kernel, ctx, 0x7F, {}) == NotImplemented, "an unknown call");
    Expect(Call(kernel, ctx, 0x23, { event }) == Success && Call(kernel, ctx, 0x23, { event }) == InvalidHandle,
        "closed, then closed again");

    // From kernel 2.44 on, the linear heap is at 0x30000000.
    UseKernelRelease(0x230);
    Expect(LinearHeap() == NewLinearBase && PhysicalOf(NewLinearBase + 0x10) == 0x20000010 &&
               VirtualOf(0x20000010) == NewLinearBase + 0x10 && PhysicalOf(LinearBase + 0x10) == 0,
        "the linear heap of a later kernel");
    Expect(Call(kernel, ctx, 0x2B, { 0, 0xFFFF8001, 20 }) == Success && ctx.r[1] + NewLinearBase == 0x20000000,
        "GetProcessInfo 20: the linear heap's distance to its physical address");
    UseKernelRelease(0x21D);
    Expect(PhysicalOf(LinearBase + 0x10) == 0x20000010 && VirtualOf(0x20000010) == LinearBase + 0x10,
        "and of an earlier one");

    printf(g_failures == 0 ? "OK\n" : "%d failures\n", g_failures);
    // As the game ends: a guest thread still waits in the kernel, and on Linux its destructor would wait for that thread.
    fflush(nullptr);
    std::_Exit(g_failures == 0 ? 0 : 1);
}
