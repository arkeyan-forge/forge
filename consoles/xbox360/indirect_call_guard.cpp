#include "host/env.h"
#include "xbox360/kernel/objects.h"
#include "xbox360/thread.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#ifndef _WIN32
#include <pthread.h>
#endif

namespace
{
    // ARKEYAN_GUARD_STRICT=1 (tools/test_all.sh): a refused call stops the game with abort(), whose handler writes the
    // [crash] report next to the cause, unless the target is in ARKEYAN_GUARD_ALLOW (one hex target per line, `#`
    // comments: private/test-refs/<game>/guards.txt). Both are read at the first refused call: a cold path.
    bool StopsOn(uint32_t target)
    {
        static const bool strict = [] {
            const char* value = arkeyanenv::Get("ARKEYAN_GUARD_STRICT");
            return value != nullptr && std::string_view(value) == "1";
        }();
        if (!strict)
            return false;
        static const std::unordered_set<uint32_t> allowed = [] {
            std::unordered_set<uint32_t> targets;
            const char* path = arkeyanenv::Get("ARKEYAN_GUARD_ALLOW");
            std::ifstream file(path != nullptr ? path : "");
            for (std::string line; std::getline(file, line);)
            {
                char* end = nullptr;
                const unsigned long value = std::strtoul(line.c_str(), &end, 16);
                if (end != line.c_str())
                    targets.insert(uint32_t(value));
            }
            return targets;
        }();
        return !allowed.contains(target);
    }

    [[noreturn]] void Stop(uint32_t target)
    {
        fprintf(stderr, "[guard] ARKEYAN_GUARD_STRICT: 0x%08X is not in ARKEYAN_GUARD_ALLOW, stopping\n", target);
        fflush(stderr);
        abort();
    }
}

// Called by PPC_CALL_INDIRECT_FUNC (runtime/indirect_call_guard.h) for a target that is not a recompiled
// function. Logs it once per (caller, target) and skips the call: r3 = 0, as if the callee returned null/false (or
// stops, in strict mode).
extern "C" void SsaBadIndirectCall(PPCContext& ctx, uint8_t* base, uint32_t target)
{
    static std::mutex lock;
    static std::unordered_set<uint64_t> seen;
    static uint64_t count;

    const bool stop = StopsOn(target);
    uint32_t lr = uint32_t(ctx.lr);
    uint32_t object = ctx.r3.u32;
    bool first;
    uint64_t total;
    {
        std::lock_guard guard(lock);
        first = seen.insert((uint64_t(lr) << 32) | target).second;
        total = ++count;
    }
    if (first || stop)
    {
        // r3 is usually the callee's `this` and r31 the caller's: their first word is the vtable of a C++ object.
#ifdef PPC_CONFIG_NON_VOLATILE_AS_LOCAL
        uint32_t caller = 0; // r31 is the caller's local, not in the context (docs/tools/toolchain/xenonrecomp.md)
#else
        uint32_t caller = ctx.r31.u32;
#endif
        uint32_t threadId = ReadableWord(ReadableWord(ctx.r13.u32 + 0x100) + 0x14C);
        char name[64] = "";
#ifndef _WIN32
        pthread_getname_np(pthread_self(), name, sizeof(name));
#endif
        fprintf(stderr,
            "[guard] %s 0x%08X skipped: lr 0x%08X r3 0x%08X (*r3 0x%08X) r31 0x%08X (*r31 0x%08X) "
            "thread %u \"%s\" (%llu so far)\n",
            GuestCodeAddress(target) ? "Indirect call to unrecompiled guest code" : "bad indirect call to", target, lr,
            object, ReadableWord(object), caller, ReadableWord(caller), threadId, name, (unsigned long long)total);
    }
    if (stop)
        Stop(target);
    ctx.r3.u64 = 0;
}

bool GuestCodeAddress(uint32_t target)
{
    // The rotate moves the two alignment bits to the top, so a misaligned target is out of range too.
    return __builtin_rotateright32(target - uint32_t(PPC_CODE_BASE), 2) < uint32_t(PPC_CODE_SIZE / 4);
}

bool CallGuest(PPCContext& ctx, uint32_t target)
{
    PPCFunc* const function = GuestCodeAddress(target) ? PPC_LOOKUP_FUNC(g_memory.base, target) : nullptr;
    if (__builtin_expect(function != nullptr, 1))
    {
        function(ctx, g_memory.base);
        return true;
    }

    static std::mutex lock;
    static std::unordered_set<uint32_t> seen;
    bool first;
    {
        std::lock_guard guard(lock);
        first = seen.insert(target).second;
    }
    const bool stop = StopsOn(target);
    if (first || stop)
        fprintf(stderr, "[guard] host call to 0x%08X refused: %s\n", target,
            GuestCodeAddress(target) ? "no recompiled function starts there" : "outside the recompiled code");
    if (stop)
        Stop(target);
    ctx.r3.u64 = 0;
    return false;
}
