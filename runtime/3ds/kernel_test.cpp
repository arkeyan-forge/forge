// The 3DS host's kernel (3ds/kernel.cpp) called as translated code calls it, on an invented address space: memory,
// configuration memory, handles, the address arbiter, the port connection, and the stop at the first request to the
// service manager.
#include "kernel.h"
#include "platform/platform.h"
#include <cstdio>
#include <cstring>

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
}

int main()
{
    uint8_t* base = PlatformReserveMemory(0x100000000ull);
    if (base == nullptr)
        return 1;
    ctr::Kernel kernel(base);
    ArmContext ctx{};
    ctx.tls = ctr::ThreadLocalBase;
    using Outcome = ctr::Kernel::Outcome;

    // Configuration memory: what the program sizes its heap from, and the console it runs on.
    Expect(arm::Load<uint32_t>(base, ctr::ConfigMemory + 0x40) == ctr::ApplicationMemory &&
               arm::Load<uint8_t>(base, ctr::ConfigMemory + 0x14) == 1 &&
               arm::Load<uint8_t>(base, ctr::ConfigMemory + 0x03) == 2,
        "configuration memory");

    // Memory: the heap at the address asked for, the linear heap where the kernel puts it, refusals outside.
    ctx.r[0] = 3, ctx.r[1] = ctr::HeapBase, ctx.r[3] = 0x10000;
    Expect(kernel.Call(ctx, 0x01) == Outcome::Continue && ctx.r[0] == ctr::Success && ctx.r[1] == ctr::HeapBase,
        "heap commit");
    ctx.r[0] = 0x10003, ctx.r[1] = 0, ctx.r[3] = 0x1800;
    Expect(kernel.Call(ctx, 0x01) == Outcome::Continue && ctx.r[1] == ctr::LinearBase, "linear commit");
    ctx.r[0] = 0x10003, ctx.r[1] = 0, ctx.r[3] = 0x1000;
    kernel.Call(ctx, 0x01);
    Expect(ctx.r[0] == ctr::Success && ctx.r[1] == ctr::LinearBase + 0x2000, "the next linear block, page-aligned");
    ctx.r[0] = 3, ctx.r[1] = 0x00100000, ctx.r[3] = 0x1000;
    kernel.Call(ctx, 0x01);
    Expect(ctx.r[0] == ctr::InvalidAddress, "a commit over the code");
    ctx.r[0] = 0x10003, ctx.r[1] = 0, ctx.r[3] = 0x10000000;
    kernel.Call(ctx, 0x01);
    Expect(ctx.r[0] == ctr::InvalidAddress, "more linear memory than there is");

    // Handles.
    kernel.Call(ctx, 0x13);
    const uint32_t mutex = ctx.r[1];
    Expect(ctx.r[0] == ctr::Success && mutex != 0, "a mutex");
    ctx.r[0] = mutex;
    kernel.Call(ctx, 0x14);
    Expect(ctx.r[0] == ctr::Success, "released");
    ctx.r[0] = mutex;
    kernel.Call(ctx, 0x23);
    Expect(ctx.r[0] == ctr::Success, "closed");
    ctx.r[0] = mutex;
    kernel.Call(ctx, 0x23);
    Expect(ctx.r[0] == ctr::InvalidHandle, "closed twice");
    ctx.r[1] = ctr::CurrentThread;
    kernel.Call(ctx, 0x27);
    const uint32_t thread = ctx.r[1];
    Expect(ctx.r[0] == ctr::Success && thread != 0 && thread != ctr::CurrentThread, "this thread's own handle");
    ctx.r[1] = thread;
    kernel.Call(ctx, 0x27);
    Expect(ctx.r[0] == ctr::Success && ctx.r[1] != thread, "a handle duplicated");
    ctx.r[1] = 0x1234;
    kernel.Call(ctx, 0x27);
    Expect(ctx.r[0] == ctr::InvalidHandle, "no handle to duplicate");

    // An address arbiter, one thread: a signal wakes nobody, a wait is over at once, the decrement only on a wait.
    kernel.Call(ctx, 0x21);
    const uint32_t arbiter = ctx.r[1];
    arm::Store<uint32_t>(base, 0x08002000, 0);
    ctx.r[0] = arbiter, ctx.r[1] = 0x08002000, ctx.r[2] = 0, ctx.r[3] = 1;
    kernel.Call(ctx, 0x22);
    Expect(ctx.r[0] == ctr::Success, "a signal");
    ctx.r[0] = arbiter, ctx.r[1] = 0x08002000, ctx.r[2] = 2, ctx.r[3] = 0;
    kernel.Call(ctx, 0x22);
    Expect(ctx.r[0] == ctr::Success && arm::Load<uint32_t>(base, 0x08002000) == 0, "no wait, no decrement");
    ctx.r[0] = arbiter, ctx.r[1] = 0x08002000, ctx.r[2] = 2, ctx.r[3] = 1;
    kernel.Call(ctx, 0x22);
    Expect(ctx.r[0] == ctr::Success && arm::Load<uint32_t>(base, 0x08002000) == 0xFFFFFFFF, "a wait, decremented");
    ctx.r[0] = arbiter, ctx.r[1] = 0x08002000, ctx.r[2] = 3, ctx.r[3] = 1;
    kernel.Call(ctx, 0x22);
    Expect(ctx.r[0] == ctr::Timeout, "a wait with a timeout runs out");
    ctx.r[0] = 0x1234, ctx.r[2] = 0;
    kernel.Call(ctx, 0x22);
    Expect(ctx.r[0] == ctr::InvalidHandle, "no arbiter");

    ctx.r[1] = ctr::CurrentProcess;
    kernel.Call(ctx, 0x38);
    const uint32_t limit = ctx.r[1];
    arm::Store<uint64_t>(base, 0x08000000, ~0ull);
    ctx.r[0] = 0x08000000, ctx.r[1] = limit, ctx.r[2] = 0x08000100, ctx.r[3] = 1;
    kernel.Call(ctx, 0x3A);
    Expect(ctx.r[0] == ctr::Success && arm::Load<uint64_t>(base, 0x08000000) == 0, "a resource limit's values");

    // A port, a request to another service answered "not implemented", then the service manager's: the stop.
    memcpy(base + 0x08001000, "srv:", 5);
    memcpy(base + 0x08001010, "err:f", 6);
    ctx.r[1] = 0x08001010;
    kernel.Call(ctx, 0x2D);
    const uint32_t other = ctx.r[1];
    ctx.r[1] = 0x08001000;
    kernel.Call(ctx, 0x2D);
    const uint32_t srv = ctx.r[1];
    Expect(ctx.r[0] == ctr::Success && srv != other, "two ports");
    arm::Store<uint32_t>(base, ctr::ThreadLocalBase + 0x80, 0x00010002);
    ctx.r[0] = other;
    Expect(kernel.Call(ctx, 0x32) == Outcome::Continue && ctx.r[0] == ctr::NotImplemented, "another service");
    ctx.r[0] = 0x1234;
    Expect(kernel.Call(ctx, 0x32) == Outcome::Continue && ctx.r[0] == ctr::InvalidHandle, "no session");
    ctx.r[0] = srv;
    Expect(kernel.Call(ctx, 0x32) == Outcome::Stop && kernel.StopReason().find("00010002") != std::string::npos,
        "the service manager's first request");

    // The rest.
    kernel.Call(ctx, 0x28);
    const uint64_t first = ctx.r[0] | uint64_t(ctx.r[1]) << 32;
    ctx.r[0] = 2000000, ctx.r[1] = 0;
    kernel.Call(ctx, 0x0A);
    kernel.Call(ctx, 0x28);
    Expect((ctx.r[0] | uint64_t(ctx.r[1]) << 32) > first + 268111856ull / 1000, "ticks go on through a sleep");
    Expect(kernel.Call(ctx, 0x7F) == Outcome::Continue && ctx.r[0] == ctr::NotImplemented, "an unknown call");
    Expect(kernel.Call(ctx, 0x3C) == Outcome::Exit, "a break ends the program");

    printf(g_failures == 0 ? "OK\n" : "%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
