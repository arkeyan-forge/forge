// bionic's threads: the guest's mutexes, conditions and semaphores are host ones found by their address.
#include "guest.h"
#include "platform/platform.h"
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

using namespace android;

namespace
{
    constexpr int Busy = 16, Invalid = 22, TimedOut = 110, Again = 11, NoThread = 3;

    struct Mutex
    {
        std::mutex mutex;
        std::condition_variable free;
        uint32_t owner = 0, depth = 0;
        bool recursive = false;

        bool Lock(uint32_t thread, bool wait)
        {
            std::unique_lock lock(mutex);
            if (owner == thread && recursive)
            {
                depth++;
                return true;
            }
            if (!wait && owner != 0)
                return false;
            if (owner != 0)
            {
                lock.unlock();
                Blocking blocking;
                lock.lock();
                free.wait(lock, [&] { return owner == 0; });
            }
            owner = thread;
            depth = 1;
            return true;
        }
        void Unlock()
        {
            std::lock_guard lock(mutex);
            if (depth == 0 || --depth != 0)
                return;
            owner = 0;
            free.notify_one();
        }
    };
    struct Condition
    {
        std::mutex mutex;
        std::condition_variable changed;
        uint64_t tickets = 0, released = 0; // waiters take a ticket; a signal releases the oldest
    };
    struct Semaphore
    {
        std::mutex mutex;
        std::condition_variable changed;
        uint32_t count = 0;
    };

    // The host's object for a guest address, made at its first use: a static one is never initialized by a call.
    template <typename T>
    class Objects
    {
    public:
        std::shared_ptr<T> Find(uint32_t address)
        {
            Shard& shard = m_shards[address >> 2 & 63];
            std::lock_guard lock(shard.mutex);
            std::shared_ptr<T>& object = shard.objects[address];
            if (object == nullptr)
            {
                object = std::make_shared<T>();
                // PTHREAD_RECURSIVE_MUTEX_INITIALIZER, or what pthread_mutex_init below wrote.
                if constexpr (std::is_same_v<T, Mutex>)
                    object->recursive = *Host<uint32_t>(address) == 0x4000;
            }
            return object;
        }
        void Forget(uint32_t address)
        {
            Shard& shard = m_shards[address >> 2 & 63];
            std::lock_guard lock(shard.mutex);
            shard.objects.erase(address);
        }

    private:
        struct Shard
        {
            std::mutex mutex;
            std::unordered_map<uint32_t, std::shared_ptr<T>> objects;
        };
        std::array<Shard, 64> m_shards;
    };
    Objects<Mutex> g_mutexes;
    Objects<Condition> g_conditions;
    Objects<Semaphore> g_semaphores;

    // Waits for a signal, with the guest's mutex released; `until` in the system's time, null for ever.
    int Wait(uint32_t conditionAddress, uint32_t mutexAddress, const int32_t* until)
    {
        const std::shared_ptr<Condition> condition = g_conditions.Find(conditionAddress);
        const std::shared_ptr<Mutex> mutex = g_mutexes.Find(mutexAddress);
        Blocking blocking;
        bool signaled = true;
        {
            std::unique_lock lock(condition->mutex);
            const uint64_t ticket = condition->tickets++;
            mutex->Unlock();
            auto released = [&] { return condition->released > ticket; };
            if (until == nullptr)
                condition->changed.wait(lock, released);
            else
            {
                using namespace std::chrono;
                const system_clock::time_point end(
                    duration_cast<system_clock::duration>(seconds(until[0]) + nanoseconds(until[1])));
                signaled = condition->changed.wait_until(lock, end, released);
                if (!signaled)
                    condition->released++; // its ticket no longer takes a signal
            }
        }
        mutex->Lock(Current().id, true);
        return signaled ? 0 : TimedOut;
    }

    struct Started
    {
        std::mutex mutex;
        std::condition_variable changed;
        bool done = false;
        uint32_t result = 0;
        std::string name;
    };
    std::mutex g_threadsMutex;
    std::unordered_map<uint32_t, std::shared_ptr<Started>> g_threads;

    std::mutex g_keysMutex;
    std::array<uint32_t, 128> g_destructors;
    uint32_t g_nextKey = 1;
}

// ---- Threads
ANDROID_IMPORT(pthread_self, []() { return Current().id; })
ANDROID_IMPORT(pthread_create, [](uint32_t* id, const uint32_t* attributes, uint32_t function, uint32_t argument) {
    (void)attributes; // a stack of 1 MB for every one
    const auto started = std::make_shared<Started>();
    std::mutex mutex;
    std::condition_variable ready;
    uint32_t newId = 0;
    // The host's stack holds the translated code's frames, larger than the guest's.
    PlatformStartThread(16 << 20, [&mutex, &ready, &newId, started, function, argument] {
        Thread& thread = Current();
        {
            std::scoped_lock lock(g_threadsMutex, mutex);
            g_threads[thread.id] = started;
            newId = thread.id;
            ready.notify_one(); // under the lock: the creator's locals end with its wait
        }
        uint32_t result;
        if (setjmp(thread.exit) == 0)
            result = Call(function, { argument });
        else
            result = thread.result;
        for (uint32_t key = 1; key < thread.specific.size(); key++)
            if (const uint32_t value = std::exchange(thread.specific[key], 0); value != 0 && g_destructors[key] != 0)
                Call(g_destructors[key], { value });
        std::lock_guard lock(started->mutex);
        started->result = result;
        started->done = true;
        started->changed.notify_all();
    });
    std::unique_lock lock(mutex);
    ready.wait(lock, [&] { return newId != 0; });
    *id = newId;
    return 0;
})
ANDROID_IMPORT(pthread_join, [](uint32_t id, uint32_t* result) {
    std::shared_ptr<Started> started;
    {
        std::lock_guard lock(g_threadsMutex);
        const auto it = g_threads.find(id);
        if (it == g_threads.end())
            return NoThread;
        started = it->second;
    }
    Blocking blocking;
    std::unique_lock lock(started->mutex);
    started->changed.wait(lock, [&] { return started->done; });
    if (result != nullptr)
        *result = started->result;
    std::lock_guard threads(g_threadsMutex);
    g_threads.erase(id);
    return 0;
})
ANDROID_IMPORT(pthread_detach, [](uint32_t id) {
    std::lock_guard lock(g_threadsMutex);
    g_threads.erase(id);
    return 0;
})
ANDROID_IMPORT(pthread_exit, [](uint32_t result) {
    Current().result = result;
    longjmp(Current().exit, 1);
})
ANDROID_IMPORT(pthread_setname_np, [](uint32_t id, const char* name) {
    if (id == Current().id)
        Current().name = name;
    return 0;
})
ANDROID_IMPORT(pthread_setschedparam, []() { return 0; })
ANDROID_IMPORT(sched_get_priority_max, []() { return 99; })
ANDROID_IMPORT(sched_get_priority_min, []() { return 1; })
ANDROID_IMPORT(sched_yield, []() {
    std::this_thread::yield();
    return 0;
})
ANDROID_IMPORT(usleep, [](uint32_t microseconds) {
    Blocking blocking;
    std::this_thread::sleep_for(std::chrono::microseconds(microseconds));
    return 0;
})
ANDROID_IMPORT(sleep, [](uint32_t seconds) {
    Blocking blocking;
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    return 0;
})
ANDROID_IMPORT(nanosleep, [](const int32_t* time, int32_t* left) {
    Blocking blocking;
    std::this_thread::sleep_for(std::chrono::seconds(time[0]) + std::chrono::nanoseconds(time[1]));
    if (left != nullptr)
        left[0] = left[1] = 0;
    return 0;
})
ANDROID_IMPORT(pthread_attr_init, []() { return 0; })
ANDROID_IMPORT(pthread_attr_destroy, []() { return 0; })
ANDROID_IMPORT(pthread_attr_setstacksize, []() { return 0; })
ANDROID_IMPORT(pthread_attr_setschedparam, []() { return 0; })
ANDROID_IMPORT(pthread_attr_setdetachstate, []() { return 0; })

// ---- Thread-specific values, and what runs once
ANDROID_IMPORT(pthread_key_create, [](uint32_t* key, uint32_t destructor) {
    std::lock_guard lock(g_keysMutex);
    if (g_nextKey == g_destructors.size())
        return Again;
    g_destructors[g_nextKey] = destructor;
    *key = g_nextKey++;
    return 0;
})
ANDROID_IMPORT(pthread_key_delete, [](uint32_t key) {
    std::lock_guard lock(g_keysMutex);
    if (key < g_destructors.size())
        g_destructors[key] = 0;
    return 0;
})
ANDROID_IMPORT(pthread_getspecific, [](uint32_t key) { return key < 128 ? Current().specific[key] : 0; })
ANDROID_IMPORT(pthread_setspecific, [](uint32_t key, uint32_t value) {
    if (key >= 128)
        return Invalid;
    Current().specific[key] = value;
    return 0;
})
ANDROID_IMPORT(pthread_once, [](uint32_t* once, uint32_t function) {
    static std::recursive_mutex mutex;
    std::lock_guard lock(mutex);
    if (*once != 1)
    {
        *once = 1;
        Call(function, {});
    }
    return 0;
})
namespace
{
    std::mutex g_guardMutex;
    std::condition_variable g_guardChanged;
}
// The guard of a function's static object: byte 0 says it is made, byte 1 that a thread is making it.
ANDROID_IMPORT(__cxa_guard_acquire, [](uint8_t* guard) {
    Blocking blocking;
    std::unique_lock lock(g_guardMutex);
    g_guardChanged.wait(lock, [&] { return guard[0] != 0 || guard[1] == 0; });
    if (guard[0] != 0)
        return 0;
    guard[1] = 1;
    return 1;
})
ANDROID_IMPORT(__cxa_guard_release, [](uint8_t* guard) {
    std::lock_guard lock(g_guardMutex);
    guard[1] = 0;
    std::atomic_thread_fence(std::memory_order_release); // the game reads byte 0 without a lock
    guard[0] = 1;
    g_guardChanged.notify_all();
})

// ---- Mutexes
ANDROID_IMPORT(pthread_mutexattr_init, [](uint32_t* attributes) {
    *attributes = 0;
    return 0;
})
ANDROID_IMPORT(pthread_mutexattr_settype, [](uint32_t* attributes, uint32_t type) {
    *attributes = type; // 1: recursive
    return 0;
})
ANDROID_IMPORT(pthread_mutexattr_destroy, []() { return 0; })
ANDROID_IMPORT(pthread_mutex_init, [](uint32_t* mutex, const uint32_t* attributes) {
    g_mutexes.Forget(Guest(mutex));
    *mutex = attributes != nullptr && (*attributes & 3) == 1 ? 0x4000 : 0;
    return 0;
})
ANDROID_IMPORT(pthread_mutex_destroy, [](uint32_t mutex) {
    g_mutexes.Forget(mutex);
    return 0;
})
ANDROID_IMPORT(pthread_mutex_lock, [](uint32_t mutex) {
    g_mutexes.Find(mutex)->Lock(Current().id, true);
    return 0;
})
ANDROID_IMPORT(
    pthread_mutex_trylock, [](uint32_t mutex) { return g_mutexes.Find(mutex)->Lock(Current().id, false) ? 0 : Busy; })
ANDROID_IMPORT(pthread_mutex_unlock, [](uint32_t mutex) {
    g_mutexes.Find(mutex)->Unlock();
    return 0;
})

// ---- Conditions
ANDROID_IMPORT(pthread_condattr_init, []() { return 0; })
ANDROID_IMPORT(pthread_condattr_destroy, []() { return 0; })
ANDROID_IMPORT(pthread_cond_init, [](uint32_t condition) {
    g_conditions.Forget(condition);
    return 0;
})
ANDROID_IMPORT(pthread_cond_destroy, [](uint32_t condition) {
    g_conditions.Forget(condition);
    return 0;
})
ANDROID_IMPORT(pthread_cond_wait, [](uint32_t condition, uint32_t mutex) { return Wait(condition, mutex, nullptr); })
ANDROID_IMPORT(pthread_cond_timedwait,
    [](uint32_t condition, uint32_t mutex, const int32_t* until) { return Wait(condition, mutex, until); })
ANDROID_IMPORT(pthread_cond_signal, [](uint32_t address) {
    const auto condition = g_conditions.Find(address);
    std::lock_guard lock(condition->mutex);
    if (condition->released < condition->tickets)
        condition->released++;
    condition->changed.notify_all();
    return 0;
})
ANDROID_IMPORT(pthread_cond_broadcast, [](uint32_t address) {
    const auto condition = g_conditions.Find(address);
    std::lock_guard lock(condition->mutex);
    condition->released = condition->tickets;
    condition->changed.notify_all();
    return 0;
})

// ---- Semaphores
ANDROID_IMPORT(sem_init, [](uint32_t address, int, uint32_t count) {
    g_semaphores.Forget(address);
    g_semaphores.Find(address)->count = count;
    return 0;
})
ANDROID_IMPORT(sem_destroy, [](uint32_t address) {
    g_semaphores.Forget(address);
    return 0;
})
ANDROID_IMPORT(sem_post, [](uint32_t address) {
    const auto semaphore = g_semaphores.Find(address);
    std::lock_guard lock(semaphore->mutex);
    semaphore->count++;
    semaphore->changed.notify_one();
    return 0;
})
ANDROID_IMPORT(sem_wait, [](uint32_t address) {
    const auto semaphore = g_semaphores.Find(address);
    Blocking blocking;
    std::unique_lock lock(semaphore->mutex);
    semaphore->changed.wait(lock, [&] { return semaphore->count != 0; });
    semaphore->count--;
    return 0;
})
ANDROID_IMPORT(sem_trywait, [](uint32_t address) {
    const auto semaphore = g_semaphores.Find(address);
    std::lock_guard lock(semaphore->mutex);
    if (semaphore->count == 0)
    {
        SetErrno(Again);
        return -1;
    }
    semaphore->count--;
    return 0;
})
