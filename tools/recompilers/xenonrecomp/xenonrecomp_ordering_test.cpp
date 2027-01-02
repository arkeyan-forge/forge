// Runs XenonRecomp's translation of the console's synchronisation idioms (ordering_gen.cpp) on several host threads:
// each barrier must keep its meaning on the host (ARM64 reorders much as the Xenon does). The controls, the same code
// without the barrier, only report what they saw: they show whether this host can reorder at all. A spin on lwarx
// alone must see another thread's store: its load used to be a plain one the compiler hoisted out of the loop.
// Usage: ArkeyanXenonRecompOrderingTest [scale], scale multiplying the iterations (1 by default).
#include <xenonrecomp_ordering_sample.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

static uint8_t* memory; // the guest memory, never freed: a hung thread may still read it at exit
static std::atomic<const char*> g_case{ "start" };

static int checks = 0, failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

constexpr uint32_t WaitAt = 0x100, LockAt = 0x200, AddAt = 0x300, MpAt = 0x400, SbAt = 0x1000;

static uint32_t Get(uint32_t address)
{
    return __builtin_bswap32(__atomic_load_n(reinterpret_cast<uint32_t*>(memory + address), __ATOMIC_SEQ_CST));
}

static void Set(uint32_t address, uint32_t value)
{
    __atomic_store_n(reinterpret_cast<uint32_t*>(memory + address), __builtin_bswap32(value), __ATOMIC_SEQ_CST);
}

template <class F>
static void Parallel(int threads, F body)
{
    std::vector<std::thread> pool;
    for (int id = 0; id < threads; id++)
        pool.emplace_back(body, id);
    for (auto& thread : pool)
        thread.join();
}

static void Control(const char* what, uint64_t seen, uint64_t runs)
{
    printf("control, %s: %llu in %llu\n", what, (unsigned long long)seen, (unsigned long long)runs);
}

// A wait that only reads the reservation sees another thread's store: the load stays in the loop.
static bool SpinWaitEnds()
{
    g_case = "spin wait";
    Set(WaitAt, 1);
    std::atomic<bool> done{ false };
    std::thread waiter([&] {
        PPCContext ctx{};
        ctx.r3.u64 = WaitAt;
        ord_spin_wait(ctx, memory);
        done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const bool early = done; // the loop was dropped
    Set(WaitAt, 0);
    for (int i = 0; i < 500 && !done; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (!done)
    {
        waiter.detach(); // spins forever: the load was hoisted out of the loop
        return false;
    }
    waiter.join();
    return !early;
}

// Every thread takes the lock n times and adds 1 to the plain counter inside: returns the counter.
static uint32_t LockAdd(PPCFunc* add, int threads, int n)
{
    g_case = "spin lock";
    Set(LockAt, 0);
    Set(LockAt + 4, 0);
    Parallel(threads, [&](int id) {
        PPCContext ctx{};
        for (int i = 0; i < n; i++)
        {
            ctx.r3.u64 = LockAt;
            ctx.r4.u64 = uint32_t(id + 1);
            add(ctx, memory);
        }
    });
    return Get(LockAt + 4);
}

static uint32_t AtomicAdd(PPCFunc* add, int threads, int n)
{
    g_case = "atomic add";
    Set(AddAt, 0);
    Parallel(threads, [&](int) {
        PPCContext ctx{};
        for (int i = 0; i < n; i++)
        {
            ctx.r3.u64 = AddAt;
            ctx.r4.u64 = 1;
            add(ctx, memory);
        }
    });
    return Get(AddAt);
}

// One writer stores 1..n as data then flag; the reader reads flag then data until the writer ends. Returns how often
// the data was older than the flag.
static uint64_t MessagePassing(PPCFunc* write, PPCFunc* read, int n, uint64_t& reads)
{
    g_case = "message passing";
    Set(MpAt, 0);
    Set(MpAt + 128, 0);
    std::atomic<bool> done{ false };
    std::thread writer([&] {
        PPCContext ctx{};
        for (int i = 1; i <= n; i++)
        {
            ctx.r3.u64 = MpAt;
            ctx.r4.u64 = uint32_t(i);
            write(ctx, memory);
        }
        done.store(true, std::memory_order_relaxed);
    });
    PPCContext ctx{};
    uint64_t stale = 0;
    reads = 0;
    while (!done.load(std::memory_order_relaxed))
    {
        ctx.r3.u64 = MpAt;
        read(ctx, memory);
        stale += ctx.r6.u32 < ctx.r5.u32;
        reads++;
    }
    writer.join();
    return stale;
}

// Two threads, in step: each stores 1 to its word of round i, then reads the other's. Returns the rounds where both
// read 0.
static uint64_t StoreBuffering(PPCFunc* run, int n)
{
    g_case = "store buffering";
    memset(memory + SbAt, 0, size_t(n) * 8);
    std::atomic<uint32_t> arrived{ 0 };
    std::vector<uint8_t> seen[2] = { std::vector<uint8_t>(n), std::vector<uint8_t>(n) };
    Parallel(2, [&](int id) {
        PPCContext ctx{};
        const uint32_t mine = SbAt + (id ? 4 * uint32_t(n) : 0), other = SbAt + (id ? 0 : 4 * uint32_t(n));
        for (int i = 0; i < n; i++)
        {
            arrived.fetch_add(1);
            while (arrived.load(std::memory_order_relaxed) < 2 * uint32_t(i + 1))
            {}
            ctx.r3.u64 = mine + 4 * uint32_t(i);
            ctx.r4.u64 = other + 4 * uint32_t(i);
            run(ctx, memory);
            seen[id][i] = uint8_t(ctx.r6.u32);
        }
    });
    uint64_t both = 0;
    for (int i = 0; i < n; i++)
        both += !seen[0][i] && !seen[1][i];
    return both;
}

int main(int argc, char** argv)
{
    const int scale = std::max(1, argc > 1 ? atoi(argv[1]) : 1);
    const int threads = int(std::clamp(std::thread::hardware_concurrency(), 2u, 4u));
    const int n = 100000 * scale;
    memory = new uint8_t[SbAt + size_t(n) * 8]();
    std::thread([scale] {
        std::this_thread::sleep_for(std::chrono::seconds(60 * scale));
        fprintf(stderr, "FAIL: hung in %s\n", g_case.load());
        std::_Exit(1);
    }).detach();

    CHECK(SpinWaitEnds());
    CHECK(LockAdd(ord_lock_add, threads, n) == uint32_t(threads * n));
    Control("spin lock without lwsync, lost increments",
        uint32_t(threads * n) - LockAdd(ord_lock_add_plain, threads, n), uint64_t(threads) * n);
    CHECK(AtomicAdd(ord_atomic_add, threads, n) == uint32_t(threads * n));
    Control("plain add, lost increments", uint32_t(threads * n) - AtomicAdd(ord_plain_add, threads, n),
        uint64_t(threads) * n);
    uint64_t reads = 0;
    CHECK(MessagePassing(ord_mp_write, ord_mp_read_lwsync, 10 * n, reads) == 0);
    // isync emits nothing, so on ARM64 this reader may see stale data; reported, not checked, until a run on ARM64
    // shows whether the hosts do it.
    Control("message passing, isync reader, stale data", MessagePassing(ord_mp_write, ord_mp_read_isync, 10 * n, reads),
        reads);
    uint64_t stale = MessagePassing(ord_mp_write_plain, ord_mp_read_plain, 10 * n, reads);
    Control("message passing without barriers, stale data", stale, reads);
    CHECK(StoreBuffering(ord_sb_sync, n) == 0);
    Control("store buffering without sync, both zero", StoreBuffering(ord_sb_plain, n), uint64_t(n));
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
