// The process: memory maps, the environment, ids and limits, signals, and what a game may ask of other processes.
// A game's runtime (Mono, a garbage collector) asks these where a native one does not.
#include "files.h"
#include "guest.h"
#include <cstring>
#include <map>
#include <mutex>
#include <string>

using namespace android;

namespace
{
    constexpr int NoMemory = 12, InvalidArgument = 22, NotSupported = 38; // ENOSYS
    constexpr uint32_t Page = 0x1000;
    constexpr uint32_t MapFixed = 0x10, MapAnonymous = 0x20;

    int32_t Fail(int error)
    {
        SetErrno(error);
        return -1;
    }

    // Each map is a heap block of whole pages, zeroed or read from its file: every page can be read, written and run
    // (translated code never runs guest bytes). By its address.
    std::mutex g_mapsMutex;
    std::map<uint32_t, uint32_t> g_maps;

    uint32_t MapHolding(uint32_t address, uint32_t size) // the map's start, or 0
    {
        auto it = g_maps.upper_bound(address);
        if (it == g_maps.begin())
            return 0;
        --it;
        return uint64_t(address) + size <= uint64_t(it->first) + it->second ? it->first : 0;
    }
    void Fill(uint32_t address, uint32_t size, uint32_t flags, int32_t descriptor, uint64_t offset)
    {
        memset(Host<uint8_t>(address), 0, size);
        if ((flags & MapAnonymous) == 0 && descriptor >= 0)
            ReadFileAt(descriptor, offset, Host<uint8_t>(address), size);
    }
}

ANDROID_IMPORT(mmap, [](uint32_t address, uint32_t size, int, uint32_t flags, int32_t descriptor, uint32_t offset) {
    if (size == 0 || size > 0xF0000000u)
        return uint32_t(Fail(InvalidArgument));
    const uint32_t bytes = (size + Page - 1) & ~(Page - 1);
    std::lock_guard lock(g_mapsMutex);
    if ((flags & MapFixed) != 0)
    {
        // Over a part of an earlier map, as a runtime does to give back or take again what it reserved.
        if (address % Page != 0 || MapHolding(address, bytes) == 0)
            return uint32_t(Fail(InvalidArgument));
        Fill(address, bytes, flags, descriptor, offset);
        return address;
    }
    const uint32_t block = AllocateAligned(Page, bytes);
    if (block == 0)
        return uint32_t(Fail(NoMemory));
    Fill(block, bytes, flags, descriptor, offset);
    g_maps[block] = bytes;
    return block;
})
// shortcut: a part of a map given back stays taken until the whole map is; split maps if a runtime's memory grows.
ANDROID_IMPORT(munmap, [](uint32_t address, uint32_t size) {
    std::lock_guard lock(g_mapsMutex);
    const auto it = g_maps.find(address);
    if (it != g_maps.end() && size >= it->second)
    {
        Free(address);
        g_maps.erase(it);
        return 0;
    }
    return MapHolding(address, size) != 0 ? 0 : Fail(InvalidArgument);
})
ANDROID_IMPORT(mremap, [](uint32_t address, uint32_t oldSize, uint32_t newSize, uint32_t flags) {
    constexpr uint32_t MayMove = 1;
    std::lock_guard lock(g_mapsMutex);
    const auto it = g_maps.find(address);
    if (it == g_maps.end() || oldSize > it->second)
        return uint32_t(Fail(InvalidArgument));
    const uint32_t bytes = (newSize + Page - 1) & ~(Page - 1);
    if (bytes <= it->second)
        return address;
    if ((flags & MayMove) == 0)
        return uint32_t(Fail(NoMemory));
    const uint32_t block = AllocateAligned(Page, bytes);
    if (block == 0)
        return uint32_t(Fail(NoMemory));
    memcpy(Host<uint8_t>(block), Host<uint8_t>(address), it->second);
    memset(Host<uint8_t>(block) + it->second, 0, bytes - it->second);
    Free(address);
    g_maps.erase(it);
    g_maps[block] = bytes;
    return block;
})
ANDROID_IMPORT(mprotect, []() { return 0; })
ANDROID_IMPORT(madvise, []() { return 0; })

// ---- The environment: the game's own variables, none of the host's.
namespace
{
    std::mutex g_environmentMutex;
    std::map<std::string, uint32_t> g_environment; // a name to its guest copy of the value
}
ANDROID_IMPORT(getenv, [](const char* name) {
    std::lock_guard lock(g_environmentMutex);
    const auto it = g_environment.find(name);
    return it != g_environment.end() ? it->second : 0;
})
ANDROID_IMPORT(setenv, [](const char* name, const char* value, int replace) {
    if (name == nullptr || *name == 0 || strchr(name, '=') != nullptr)
        return Fail(InvalidArgument);
    std::lock_guard lock(g_environmentMutex);
    uint32_t& kept = g_environment[name];
    if (kept == 0 || replace != 0)
        kept = CopyString(value); // never freed: the game may still hold the old one
    return 0;
})
ANDROID_IMPORT(unsetenv, [](const char* name) {
    std::lock_guard lock(g_environmentMutex);
    g_environment.erase(name);
    return 0;
})

// ---- Ids and limits: one process, one user.
namespace
{
    constexpr uint32_t ProcessId = 1000, UserId = 10000;
}
ANDROID_IMPORT(getpid, []() { return ProcessId; })
ANDROID_IMPORT(gettid, []() { return Current().id; })
ANDROID_IMPORT(getuid, []() { return UserId; })
ANDROID_IMPORT(geteuid, []() { return UserId; })
ANDROID_IMPORT(getresuid, [](uint32_t* real, uint32_t* effective, uint32_t* saved) {
    *real = *effective = *saved = UserId;
    return 0;
})
ANDROID_IMPORT(setresuid, []() { return 0; })
ANDROID_IMPORT(getpriority, []() { return 0; })
ANDROID_IMPORT(setpriority, []() { return 0; })
ANDROID_IMPORT(getdtablesize, []() { return 1024; })
ANDROID_IMPORT(getrusage, [](int, uint8_t* to) {
    memset(to, 0, 72); // struct rusage
    return 0;
})
ANDROID_IMPORT(uname, [](char* to) {
    // Six fields of 65 bytes: a phone of the game's time.
    const char* fields[] = { "Linux", "localhost", "3.4.0", "#1 SMP PREEMPT", "armv7l", "localdomain" };
    for (size_t i = 0; i < 6; i++)
        strncpy(to + i * 65, fields[i], 65);
    return 0;
})
ANDROID_IMPORT(prctl, []() { return 0; }) // a thread's name, which pthread_setname_np gives too
ANDROID_IMPORT(isatty, []() { return 0; })

// ---- Signals. Nothing sends one but the game, and it only sends them to its own threads (pthread_kill), which is not
// done yet: it is refused.
ANDROID_IMPORT(sigaction, [](int, uint32_t, uint8_t* old) {
    if (old != nullptr)
        memset(old, 0, 16);
    return 0;
})
ANDROID_IMPORT(sigprocmask, [](int, uint32_t, uint32_t* old) {
    if (old != nullptr)
        *old = 0;
    return 0;
})
ANDROID_IMPORT(pthread_sigmask, [](int, uint32_t, uint32_t* old) {
    if (old != nullptr)
        *old = 0;
    return 0;
})
ANDROID_IMPORT(setitimer, []() { return 0; })
ANDROID_IMPORT(pthread_kill, [](uint32_t, int signal) {
    if (signal != 0)
        Log("pthread_kill(%d) is not supported", signal);
    return signal == 0 ? 0 : NotSupported;
})

// ---- Other processes: there are none.
ANDROID_IMPORT(fork, []() { return Fail(NotSupported); })
ANDROID_IMPORT(waitpid, []() { return Fail(NotSupported); })
ANDROID_IMPORT(system, []() { return -1; })
ANDROID_IMPORT(popen, []() { return 0; })
ANDROID_IMPORT(pclose, []() { return -1; })
ANDROID_IMPORT(kill, []() { return Fail(NotSupported); })
ANDROID_IMPORT(ptrace, []() { return Fail(NotSupported); })

// ---- Threads: the attributes, from the stack each guest thread has.
namespace
{
    // bionic's pthread_attr_t: flags, stack base, stack size, guard size, policy, priority.
    struct GuestAttributes
    {
        uint32_t flags, stackBase, stackSize, guardSize, policy, priority;
    };
}
ANDROID_IMPORT(pthread_getattr_np, [](uint32_t id, GuestAttributes* to) {
    const Thread* thread = FindThread(id);
    if (thread == nullptr)
        return 3; // ESRCH
    *to = { 0, thread->stack, DefaultStack, Page, 0, 0 };
    return 0;
})
ANDROID_IMPORT(pthread_attr_getstack, [](const GuestAttributes* from, uint32_t* base, uint32_t* size) {
    *base = from->stackBase;
    *size = from->stackSize;
    return 0;
})
ANDROID_IMPORT(pthread_attr_getdetachstate, [](const GuestAttributes* from, uint32_t* state) {
    *state = from->flags & 1;
    return 0;
})
ANDROID_IMPORT(pthread_attr_setschedpolicy, []() { return 0; })
ANDROID_IMPORT(pthread_getschedparam, [](uint32_t, uint32_t* policy, uint32_t* priority) {
    *policy = 0;
    *priority = 0;
    return 0;
})
ANDROID_IMPORT(pthread_equal, [](uint32_t a, uint32_t b) { return int(a == b); })
// bionic's __pthread_cleanup_t: the one before, the routine, its argument.
ANDROID_IMPORT(__pthread_cleanup_push, [](uint32_t* cleanup, uint32_t routine, uint32_t argument) {
    cleanup[1] = routine;
    cleanup[2] = argument;
})
ANDROID_IMPORT(__pthread_cleanup_pop, [](const uint32_t* cleanup, int execute) {
    if (execute != 0)
        Call(cleanup[1], { cleanup[2] });
})
