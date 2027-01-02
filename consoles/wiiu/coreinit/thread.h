#pragma once

#include "wiiu/guest.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <optional>
#include <string>

// What the parts of coreinit/ share: the OSThread's layout and the waits every primitive is built on.
namespace wiiu::coreinit
{
    // The OSThread's fields used here. The game itself reads the context's error (errno) and the runtime's
    // per-thread data (__ghs_GetThreadLocalStorageItem), and copies whole OSThreads.
    namespace os_thread
    {
        constexpr uint32_t Size = 0x6A0;
        constexpr uint32_t Error = 0x300;
        constexpr uint32_t Tag = 0x320, TagValue = 0x74487244; // "tHrD"
        constexpr uint32_t State = 0x324, Attributes = 0x325, Id = 0x326; // u8, u8, u16
        constexpr uint32_t SuspendCount = 0x328, Priority = 0x32C, BasePriority = 0x330, ExitValue = 0x334;
        constexpr uint32_t StackStart = 0x394, StackEnd = 0x398, Entry = 0x39C;
        constexpr uint32_t Specific = 0x57C; // 16 words
        constexpr uint32_t Name = 0x5C0;

        constexpr uint8_t None = 0, Ready = 1, Running = 2, Moribund = 8;
        constexpr uint8_t AffinityMask = 7, Detached = 8;
    }

    // A word of a guest object that only the host reads: in host order, so that it can be counted atomically.
    inline std::atomic_ref<uint32_t> HostWord(uint32_t address)
    {
        return std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(g_memory.base + address));
    }

    using Deadline = std::optional<std::chrono::steady_clock::time_point>; // none: for ever

    enum class Parked
    {
        NotNeeded, // `check` found nothing to wait for
        Woken,
        TimedOut
    };
    // Blocks the calling thread on the object at guest address `key` until Unpark picks it. `check` runs with the
    // object's queue locked and returns whether to wait; `queued`, when given, runs once the thread is in the queue. A
    // thread never comes back from here without a reason: the game waits on its condition variables without a loop.
    Parked Park(uint32_t key, const std::function<bool()>& check, const Deadline& deadline = {},
        const std::function<void()>& queued = {});
    // Wakes the threads waiting on `key`, the most urgent first, then the longest waiting: `decide` runs with the
    // queue locked, gets how many wait and returns how many to wake.
    void Unpark(uint32_t key, const std::function<uint32_t(uint32_t waiting)>& decide);

    // OSMutex, also the fast ones and the C library's.
    void InitMutex(uint32_t mutex);
    void LockMutex(uint32_t mutex);
    bool TryLockMutex(uint32_t mutex);
    void UnlockMutex(uint32_t mutex);

    // The text of a call like OSReport: its format is argument `first`, the values follow in the registers, then on the
    // stack.
    std::string FormatMessage(PPCContext& ctx, uint8_t* base, uint32_t first);

    void InitHeaps();
    void InitRuntimeLibrary();
}
