// Mutexes, condition variables, semaphores, events and 64-bit atomics. Their state lives in the guest's own objects, so
// nothing is made or lost with them; the words below are the host's only (the game never reads them), in host order.
#include "wiiu/coreinit/thread.h"
#include <cstdio>
#include <thread>

namespace wiiu::coreinit
{
    namespace
    {
        // OSMutex and OSFastMutex (0x2C bytes), OSCond (0x1C), OSSemaphore (0x20), OSEvent (0x24).
        constexpr uint32_t Tag = 0x00, Name = 0x04;
        constexpr uint32_t MutexWaiters = 0x0C, MutexOwner = 0x1C, MutexCount = 0x20;
        constexpr uint32_t SpinOwner = 0x00, SpinCount = 0x08;
        constexpr uint32_t SemaphoreCount = 0x0C, SemaphoreWaiters = 0x10;
        constexpr uint32_t EventSignaled = 0x0C, EventMode = 0x20;
        constexpr uint32_t AutoReset = 1;

        void InitObject(uint32_t object, uint32_t tag, uint32_t name, uint32_t size)
        {
            memset(g_memory.Translate(object), 0, size);
            g_memory.Write<uint32_t>(object + Tag, tag);
            g_memory.Write<uint32_t>(object + Name, name);
        }

        // Waits until `attempt` takes what `object` guards. Whoever releases it changes the object, then reads the
        // word at `waiters`; a waiter counts itself there, then tries again: one of the two sees the other.
        template <typename Attempt>
        void Acquire(uint32_t object, uint32_t waiters, const Attempt& attempt)
        {
            while (!attempt())
            {
                const Parked parked = Park(object, [&] {
                    HostWord(waiters).fetch_add(1);
                    return !attempt();
                });
                HostWord(waiters).fetch_sub(1);
                if (parked == Parked::NotNeeded)
                    return;
            }
        }

        void Release(uint32_t object, uint32_t waiters)
        {
            if (HostWord(waiters).load() != 0)
                Unpark(object, [](uint32_t) { return 1u; });
        }

        bool Own(uint32_t mutex)
        {
            const uint32_t self = CurrentThread();
            const auto owner = HostWord(mutex + MutexOwner);
            uint32_t expected = 0;
            return owner.compare_exchange_strong(expected, self);
        }

        // The count before, 0 when there was nothing to take.
        uint32_t TakeSemaphore(uint32_t semaphore)
        {
            const auto count = HostWord(semaphore + SemaphoreCount);
            uint32_t value = count.load();
            while (int32_t(value) > 0 && !count.compare_exchange_weak(value, value - 1))
            {}
            return int32_t(value) > 0 ? value : 0;
        }

        void InitSemaphore(uint32_t semaphore, uint32_t count, uint32_t name)
        {
            InitObject(semaphore, 0x73456D41, name, 0x20); // "sEmA"
            HostWord(semaphore + SemaphoreCount).store(count);
        }

        void InitEvent(uint32_t event, uint32_t signaled, uint32_t mode, uint32_t name)
        {
            InitObject(event, 0x65566E54, name, 0x24); // "eVnT"
            HostWord(event + EventSignaled).store(signaled != 0);
            HostWord(event + EventMode).store(mode);
        }

        bool WaitEvent(uint32_t event, const Deadline& deadline)
        {
            const bool automatic = HostWord(event + EventMode).load(std::memory_order_relaxed) == AutoReset;
            const auto signaled = HostWord(event + EventSignaled);
            if (!automatic && signaled.load() != 0)
                return true;
            const Parked parked = Park(
                event,
                [&] {
                    if (signaled.load() == 0)
                        return true;
                    if (automatic)
                        signaled.store(0);
                    return false;
                },
                deadline);
            return parked != Parked::TimedOut;
        }

        // An automatic event goes to the waiters without staying signaled: to one, or to all of them.
        void SignalEvent(uint32_t event, bool all)
        {
            Unpark(event, [&](uint32_t waiting) -> uint32_t {
                const auto signaled = HostWord(event + EventSignaled);
                if (signaled.load() != 0)
                    return 0;
                if (HostWord(event + EventMode).load(std::memory_order_relaxed) == AutoReset && waiting != 0)
                    return all ? waiting : 1;
                signaled.store(1);
                return waiting;
            });
        }

        template <typename Change>
        uint64_t ChangeAtomic64(uint32_t address, const Change& change)
        {
            const std::atomic_ref<uint64_t> value(*reinterpret_cast<uint64_t*>(g_memory.base + address));
            uint64_t before = value.load(std::memory_order_relaxed);
            while (!value.compare_exchange_weak(before, __builtin_bswap64(change(__builtin_bswap64(before)))))
            {}
            return __builtin_bswap64(before);
        }
    } // namespace

    void InitMutex(uint32_t mutex) { InitObject(mutex, 0x6D557458, 0, 0x2C); } // "mUtX"

    bool TryLockMutex(uint32_t mutex)
    {
        const auto count = HostWord(mutex + MutexCount); // only the owner touches it
        if (HostWord(mutex + MutexOwner).load(std::memory_order_relaxed) == CurrentThread())
            count.store(count.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        else if (Own(mutex))
            count.store(1, std::memory_order_relaxed);
        else
            return false;
        return true;
    }

    void LockMutex(uint32_t mutex)
    {
        if (TryLockMutex(mutex))
            return;
        Acquire(mutex, mutex + MutexWaiters, [&] { return Own(mutex); });
        HostWord(mutex + MutexCount).store(1, std::memory_order_relaxed);
    }

    void UnlockMutex(uint32_t mutex)
    {
        const auto owner = HostWord(mutex + MutexOwner), count = HostWord(mutex + MutexCount);
        if (owner.load(std::memory_order_relaxed) != CurrentThread())
        {
            static std::atomic_flag logged;
            if (!logged.test_and_set())
                fprintf(stderr, "[wiiu] thread 0x%08X unlocks mutex 0x%08X, held by 0x%08X (logged once)\n",
                    CurrentThread(), mutex, owner.load());
            return;
        }
        const uint32_t left = count.load(std::memory_order_relaxed) - 1;
        count.store(left, std::memory_order_relaxed);
        if (left == 0)
        {
            owner.store(0);
            Release(mutex, mutex + MutexWaiters);
        }
    }
} // namespace wiiu::coreinit

namespace wiiu
{
    using namespace coreinit;

    WIIU_EXPORT(OSInitMutex) { InitMutex(ctx.r3.u32); }
    WIIU_EXPORT(OSInitMutexEx) { InitMutex(ctx.r3.u32); } // with a name, for a debugger
    WIIU_EXPORT(OSLockMutex) { LockMutex(ctx.r3.u32); }
    WIIU_EXPORT(OSTryLockMutex) { Return(ctx, TryLockMutex(ctx.r3.u32)); }
    WIIU_EXPORT(OSUnlockMutex) { UnlockMutex(ctx.r3.u32); }

    WIIU_EXPORT(OSFastMutex_Init) { InitObject(ctx.r3.u32, 0x664D7458, ctx.r4.u32, 0x2C); } // "fMtX"
    WIIU_EXPORT(OSFastMutex_Lock) { LockMutex(ctx.r3.u32); }
    WIIU_EXPORT(OSFastMutex_TryLock) { Return(ctx, TryLockMutex(ctx.r3.u32)); }
    WIIU_EXPORT(OSFastMutex_Unlock) { UnlockMutex(ctx.r3.u32); }

    // OSSpinLock (0x10 bytes) has no room for waiters: they try again. Taken again by its owner, it counts.
    WIIU_EXPORT(OSInitSpinLock) { memset(g_memory.Translate(ctx.r3.u32), 0, 0x10); }
    WIIU_EXPORT(OSAcquireSpinLock)
    {
        const uint32_t lock = ctx.r3.u32;
        const auto owner = HostWord(lock + SpinOwner), count = HostWord(lock + SpinCount);
        if (owner.load(std::memory_order_relaxed) == CurrentThread())
            count.store(count.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        else
            for (uint32_t expected = 0; !owner.compare_exchange_weak(expected, CurrentThread()); expected = 0)
                std::this_thread::yield();
        Return(ctx, 1);
    }
    WIIU_EXPORT(OSReleaseSpinLock)
    {
        const uint32_t lock = ctx.r3.u32;
        const auto owner = HostWord(lock + SpinOwner), count = HostWord(lock + SpinCount);
        if (owner.load(std::memory_order_relaxed) == CurrentThread())
        {
            const uint32_t again = count.load(std::memory_order_relaxed);
            if (again != 0)
                count.store(again - 1, std::memory_order_relaxed);
            else
                owner.store(0);
        }
        Return(ctx, 1);
    }

    WIIU_EXPORT(OSInitCond) { InitObject(ctx.r3.u32, 0x634E6456, 0, 0x1C); } // "cNdV"
    WIIU_EXPORT(OSWaitCond)
    {
        const uint32_t condition = ctx.r3.u32, mutex = ctx.r4.u32;
        const uint32_t count = HostWord(mutex + MutexCount).load(std::memory_order_relaxed);
        // The mutex is let go once this thread is in the queue: a signal sent right after finds it.
        Park(
            condition, [] { return true; }, {},
            [&] {
                HostWord(mutex + MutexCount).store(1, std::memory_order_relaxed);
                UnlockMutex(mutex);
            });
        LockMutex(mutex);
        HostWord(mutex + MutexCount).store(count, std::memory_order_relaxed);
    }
    // Wakes every waiter: the console has no other way.
    WIIU_EXPORT(OSSignalCond)
    {
        Unpark(ctx.r3.u32, [](uint32_t waiting) { return waiting; });
    }

    WIIU_EXPORT(OSInitSemaphore) { InitSemaphore(ctx.r3.u32, ctx.r4.u32, 0); }
    WIIU_EXPORT(OSInitSemaphoreEx) { InitSemaphore(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }
    // These return the count before.
    WIIU_EXPORT(OSWaitSemaphore)
    {
        const uint32_t semaphore = ctx.r3.u32;
        uint32_t before = 0;
        Acquire(semaphore, semaphore + SemaphoreWaiters, [&] { return (before = TakeSemaphore(semaphore)) != 0; });
        Return(ctx, before);
    }
    WIIU_EXPORT(OSTryWaitSemaphore) { Return(ctx, TakeSemaphore(ctx.r3.u32)); }
    WIIU_EXPORT(OSSignalSemaphore)
    {
        const uint32_t semaphore = ctx.r3.u32;
        Return(ctx, HostWord(semaphore + SemaphoreCount).fetch_add(1));
        Release(semaphore, semaphore + SemaphoreWaiters);
    }
    WIIU_EXPORT(OSGetSemaphoreCount) { Return(ctx, HostWord(ctx.r3.u32 + SemaphoreCount).load()); }

    WIIU_EXPORT(OSInitEvent) { InitEvent(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, 0); }
    WIIU_EXPORT(OSInitEventEx) { InitEvent(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32); }
    WIIU_EXPORT(OSSignalEvent) { SignalEvent(ctx.r3.u32, false); }
    WIIU_EXPORT(OSSignalEventAll) { SignalEvent(ctx.r3.u32, true); }
    WIIU_EXPORT(OSResetEvent)
    {
        const uint32_t event = ctx.r3.u32;
        Unpark(event, [&](uint32_t) {
            HostWord(event + EventSignaled).store(0);
            return 0u;
        });
    }
    WIIU_EXPORT(OSWaitEvent) { WaitEvent(ctx.r3.u32, {}); }
    // BOOL OSWaitEventWithTimeout(event, nanoseconds in r5:r6): 0 asks without waiting.
    WIIU_EXPORT(OSWaitEventWithTimeout)
    {
        const std::chrono::nanoseconds timeout(int64_t(Arg64(ctx, base, 2)));
        const auto now = std::chrono::steady_clock::now();
        // Past a day: for ever, and the sum below cannot overflow.
        Return(ctx, WaitEvent(ctx.r3.u32, timeout > std::chrono::hours(24) ? Deadline() : Deadline(now + timeout)));
    }

    WIIU_EXPORT(OSAddAtomic64)
    {
        const uint64_t operand = Arg64(ctx, base, 2);
        Return64(ctx, ChangeAtomic64(ctx.r3.u32, [&](uint64_t value) { return value + operand; }));
    }
    WIIU_EXPORT(OSAndAtomic64)
    {
        const uint64_t operand = Arg64(ctx, base, 2);
        Return64(ctx, ChangeAtomic64(ctx.r3.u32, [&](uint64_t value) { return value & operand; }));
    }
    WIIU_EXPORT(OSOrAtomic64)
    {
        const uint64_t operand = Arg64(ctx, base, 2);
        Return64(ctx, ChangeAtomic64(ctx.r3.u32, [&](uint64_t value) { return value | operand; }));
    }
    // BOOL OSCompareAndSwapAtomic64(address, expected in r5:r6, new value in r7:r8)
    WIIU_EXPORT(OSCompareAndSwapAtomic64)
    {
        const std::atomic_ref<uint64_t> value(*reinterpret_cast<uint64_t*>(base + ctx.r3.u32));
        uint64_t expected = __builtin_bswap64(Arg64(ctx, base, 2));
        Return(ctx, value.compare_exchange_strong(expected, __builtin_bswap64(Arg64(ctx, base, 4))));
    }
}
