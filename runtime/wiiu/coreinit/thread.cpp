// The guest's threads: each is a host thread with its own registers, free to run beside the others. (On the console a
// core runs one thread at a time, the most urgent; the engine does not count on it: it also shipped on consoles whose
// threads share a core or move between them.)
#include "wiiu/coreinit/thread.h"
#include "wiiu/coreinit/coreinit.h"
#include "platform/platform.h"
#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace wiiu::coreinit
{
    namespace
    {
        using namespace os_thread;

        constexpr size_t HostStackSize = 16 << 20; // translated calls nest on the host's stack, committed as used

        struct Thread
        {
            uint32_t address = 0; // its OSThread
            uint32_t entry = 0, argc = 0, argv = 0;
            std::function<void(PPCContext&, uint8_t*)> body; // a host thread's, instead of `entry`
            std::unique_ptr<PPCContext> context = std::make_unique<PPCContext>();
            uint32_t stackStart = 0, stackEnd = 0; // the high end, the low one
            uint16_t id = 0;
            std::atomic<uint32_t> core{ 1 };
            std::atomic<uint32_t> waitingOn{ 0 };
            // Under g_lock:
            std::string name;
            uint32_t suspendCount = 1;
            bool started = false, detached = false, joining = false, exited = false;
            uint32_t exitValue = 0;
        };

        std::mutex g_lock;
        std::condition_variable g_exited;
        std::unordered_map<uint32_t, std::shared_ptr<Thread>> g_threads; // by OSThread
        uint16_t g_nextId = 1;

        thread_local Thread* t_thread = nullptr;
        thread_local uint32_t t_osThread = 0;

        // --- waits ------------------------------------------------------------------------------------------------
        struct Waiter
        {
            std::condition_variable wake;
            uint32_t key = 0;
            uint32_t priority = 0;
            bool woken = false;
            Waiter *previous = nullptr, *next = nullptr;
        };
        struct alignas(64) Queue
        {
            std::mutex lock;
            Waiter *first = nullptr, *last = nullptr;

            void Add(Waiter& waiter)
            {
                waiter.previous = last;
                waiter.next = nullptr;
                (last != nullptr ? last->next : first) = &waiter;
                last = &waiter;
            }
            void Remove(Waiter& waiter)
            {
                (waiter.previous != nullptr ? waiter.previous->next : first) = waiter.next;
                (waiter.next != nullptr ? waiter.next->previous : last) = waiter.previous;
            }
        };
        std::array<Queue, 256> g_queues; // by the object's address: objects may share one
        thread_local Waiter t_waiter;

        Queue& QueueOf(uint32_t key) { return g_queues[(key >> 2 ^ key >> 10) % g_queues.size()]; }

        // --- threads ----------------------------------------------------------------------------------------------
        uint32_t LowestCore(uint32_t affinity) { return affinity & 1 ? 0 : affinity & 2 ? 1 : 2; }

        // The registers a thread starts with: its stack (the console leaves the first frame's words zero) and the
        // executable's small-data bases.
        void PrepareContext(Thread& thread)
        {
            PPCContext& ctx = *thread.context;
            const uint32_t top = (thread.stackStart & ~0xFu) - 0x10;
            g_memory.Write<uint32_t>(top, 0);
            g_memory.Write<uint32_t>(top + 4, 0);
            ctx.r1.u64 = top;
            ctx.r2.u64 = Image().smallData2;
            ctx.r13.u64 = Image().smallData;
            // The console's quantized formats: 2 to 5 are u8, u16, s8, s16 with no scale.
            for (uint32_t i = 2; i < 6; i++)
                ctx.gqr[i] = (i + 2) * 0x10001;
            ctx.r3.u64 = thread.argc;
            ctx.r4.u64 = thread.argv;
        }

        // Fills a new OSThread. Its owner may have made one there before.
        std::shared_ptr<Thread> Create(uint32_t address, uint32_t entry, uint32_t argc, uint32_t argv,
            uint32_t stackStart, uint32_t stackSize, uint32_t priority, uint32_t attributes)
        {
            auto thread = std::make_shared<Thread>();
            thread->address = address;
            thread->entry = entry;
            thread->argc = argc;
            thread->argv = argv;
            thread->stackStart = stackStart;
            thread->stackEnd = stackStart - stackSize;
            thread->detached = (attributes & Detached) != 0;
            uint32_t affinity = attributes & AffinityMask;
            if (affinity == 0)
                affinity = 1u << CurrentCore(); // the creator's
            thread->core = affinity == AffinityMask ? CurrentCore() : LowestCore(affinity);

            memset(g_memory.Translate(address), 0, Size);
            g_memory.Write<uint32_t>(address + Tag, TagValue);
            g_memory.Write<uint8_t>(address + State, Ready);
            g_memory.Write<uint8_t>(address + Attributes, uint8_t((attributes & ~uint32_t(AffinityMask)) | affinity));
            g_memory.Write<uint32_t>(address + SuspendCount, 1);
            g_memory.Write<uint32_t>(address + Priority, priority);
            g_memory.Write<uint32_t>(address + BasePriority, priority);
            g_memory.Write<uint32_t>(address + ExitValue, UINT32_MAX);
            g_memory.Write<uint32_t>(address + StackStart, thread->stackStart);
            g_memory.Write<uint32_t>(address + StackEnd, thread->stackEnd);
            g_memory.Write<uint32_t>(address + Entry, entry);

            std::lock_guard lock(g_lock);
            thread->id = g_nextId++;
            g_memory.Write<uint16_t>(address + Id, thread->id);
            const auto [it, added] = g_threads.insert_or_assign(address, thread);
            if (!added)
                fprintf(stderr, "[wiiu] thread 0x%08X made again while the last one was never joined\n", address);
            return thread;
        }

        void Finish(Thread& thread, uint32_t exitValue)
        {
            std::lock_guard lock(g_lock);
            const uint32_t address = thread.address;
            // The owner of a detached thread may have freed its OSThread already, as the console allows: written only
            // while it is still this thread's.
            const bool present = g_memory.Read<uint32_t>(address + Tag) == TagValue &&
                                 g_memory.Read<uint16_t>(address + Id) == thread.id;
            if (present)
            {
                g_memory.Write<uint32_t>(address + ExitValue, exitValue);
                g_memory.Write<uint8_t>(address + State, thread.detached ? None : Moribund);
            }
            thread.exitValue = exitValue;
            thread.exited = true;
            if (thread.detached)
            {
                const auto it = g_threads.find(address);
                if (it != g_threads.end() && it->second.get() == &thread)
                    g_threads.erase(it);
            }
            g_exited.notify_all();
        }

        void Run(const std::shared_ptr<Thread>& thread)
        {
            t_thread = thread.get();
            t_osThread = thread->address;
            {
                std::lock_guard lock(g_lock);
                if (!thread->name.empty())
                    PlatformSetThreadName(thread->name.c_str());
            }
            PPCContext& ctx = *thread->context;
            ctx.fpscr.loadFromHost(); // the flush-mode switches write this cache back: unseeded, it unmasks traps
            g_memory.Write<uint8_t>(thread->address + State, Running);
            uint32_t exitValue = 0;
            if (thread->body)
                thread->body(ctx, g_memory.base);
            else
                exitValue = CallGuest(ctx, g_memory.base, thread->entry, { thread->argc, thread->argv });
            Finish(*thread, exitValue);
            t_osThread = 0;
            t_thread = nullptr;
        }

        // Call with g_lock held.
        void Start(const std::shared_ptr<Thread>& thread)
        {
            thread->started = true;
            PrepareContext(*thread);
            PlatformStartThread(HostStackSize, [thread] { Run(thread); });
        }

        std::shared_ptr<Thread> Find(uint32_t address)
        {
            const auto it = g_threads.find(address);
            return it != g_threads.end() ? it->second : nullptr;
        }

        // A thread of the host's making: its OSThread and its stack are never given back.
        std::shared_ptr<Thread> CreateHostThread(
            const char* name, uint32_t core, uint32_t priority, uint32_t stackSize, uint32_t entry)
        {
            const uint32_t address = g_memory.SystemAlloc(Size);
            const uint32_t stack = g_memory.SystemAlloc(stackSize);
            const uint32_t guestName = g_memory.SystemAlloc(uint32_t(strlen(name)) + 1);
            memcpy(g_memory.Translate(guestName), name, strlen(name) + 1);
            auto thread = Create(address, entry, 0, 0, stack + stackSize, stackSize, priority, 1u << core | Detached);
            g_memory.Write<uint32_t>(address + Name, guestName);
            thread->name = name;
            return thread;
        }

        // The return addresses above `ctx`: lr, then the word each frame's caller keeps for it. Another thread's may
        // change meanwhile: every read stays on its stack.
        std::string CallChain(const Thread& thread)
        {
            char text[16];
            const PPCContext& ctx = *thread.context;
            snprintf(text, sizeof(text), "0x%08X", uint32_t(ctx.lr));
            std::string chain = text;
            uint32_t frame = ctx.r1.u32;
            for (int depth = 0; depth < 16; depth++)
            {
                if (frame < thread.stackEnd || frame >= thread.stackStart - 8)
                    break;
                const uint32_t caller = g_memory.Read<uint32_t>(frame);
                if (caller <= frame || caller >= thread.stackStart - 8)
                    break;
                snprintf(text, sizeof(text), " < 0x%08X", g_memory.Read<uint32_t>(caller + 4));
                chain += text;
                frame = caller;
            }
            return chain;
        }

        void PrintThread(const char* tag, const Thread& thread, const char* state)
        {
            fprintf(stderr, "%s thread %u \"%s\" (0x%08X, core %u, priority %u): %s, r3 0x%08X, from %s\n", tag,
                thread.id, thread.name.c_str(), thread.address, thread.core.load(),
                g_memory.Read<uint32_t>(thread.address + Priority), state, thread.context->r3.u32,
                CallChain(thread).c_str());
        }
    } // namespace

    Parked Park(
        uint32_t key, const std::function<bool()>& check, const Deadline& deadline, const std::function<void()>& queued)
    {
        Queue& queue = QueueOf(key);
        std::unique_lock lock(queue.lock);
        if (!check())
            return Parked::NotNeeded;
        if (deadline && *deadline <= std::chrono::steady_clock::now())
            return Parked::TimedOut;
        Waiter& waiter = t_waiter;
        waiter.key = key;
        waiter.priority = t_osThread != 0 ? g_memory.Read<uint32_t>(t_osThread + Priority) : 0;
        waiter.woken = false;
        queue.Add(waiter);
        if (t_thread != nullptr)
            t_thread->waitingOn.store(key, std::memory_order_relaxed);
        if (queued)
        {
            lock.unlock();
            queued();
            lock.lock();
        }
        const auto woken = [&] { return waiter.woken; };
        if (!deadline)
            waiter.wake.wait(lock, woken);
        else if (!waiter.wake.wait_until(lock, *deadline, woken))
            queue.Remove(waiter);
        if (t_thread != nullptr)
            t_thread->waitingOn.store(0, std::memory_order_relaxed);
        return waiter.woken ? Parked::Woken : Parked::TimedOut;
    }

    void Unpark(uint32_t key, const std::function<uint32_t(uint32_t waiting)>& decide)
    {
        Queue& queue = QueueOf(key);
        std::lock_guard lock(queue.lock);
        uint32_t waiting = 0;
        for (const Waiter* waiter = queue.first; waiter != nullptr; waiter = waiter->next)
            waiting += waiter->key == key;
        for (uint32_t count = std::min(decide(waiting), waiting); count != 0; count--)
        {
            Waiter* chosen = nullptr;
            for (Waiter* waiter = queue.first; waiter != nullptr; waiter = waiter->next)
                if (waiter->key == key && (chosen == nullptr || waiter->priority < chosen->priority))
                    chosen = waiter;
            queue.Remove(*chosen);
            chosen->woken = true;
            chosen->wake.notify_one();
        }
    }

    void StartMain(uint32_t entry, const std::vector<std::string>& arguments)
    {
        const uint32_t argv = g_memory.SystemAlloc(uint32_t(arguments.size() + 1) * 4);
        for (size_t i = 0; i < arguments.size(); i++)
        {
            const uint32_t text = g_memory.SystemAlloc(uint32_t(arguments[i].size()) + 1);
            memcpy(g_memory.Translate(text), arguments[i].c_str(), arguments[i].size() + 1);
            g_memory.Write<uint32_t>(argv + uint32_t(i) * 4, text);
        }
        const auto thread = CreateHostThread("main", 1, 16, std::max(Image().stackSize, 0x10000u), entry);
        thread->body = [entry, argv, argc = uint32_t(arguments.size())](PPCContext& ctx, uint8_t* base) {
            StopGame(int(CallGuest(ctx, base, entry, { argc, argv })));
        };
        std::lock_guard lock(g_lock);
        thread->suspendCount = 0;
        Start(thread);
    }

    uint32_t RunningThreads()
    {
        std::lock_guard lock(g_lock);
        return uint32_t(std::count_if(g_threads.begin(), g_threads.end(),
            [](const auto& thread) { return thread.second->started && !thread.second->exited; }));
    }

    void PrintThreads(const char* tag)
    {
        std::vector<std::shared_ptr<Thread>> threads;
        {
            std::lock_guard lock(g_lock);
            for (const auto& [address, thread] : g_threads)
                threads.push_back(thread);
        }
        std::sort(threads.begin(), threads.end(), [](const auto& a, const auto& b) { return a->id < b->id; });
        for (const auto& thread : threads)
        {
            char state[48] = "running, sleeping or yielding";
            if (thread->exited)
                snprintf(state, sizeof(state), "ended");
            else if (!thread->started)
                snprintf(state, sizeof(state), "not started");
            else if (const uint32_t key = thread->waitingOn.load(std::memory_order_relaxed))
                snprintf(state, sizeof(state), "waiting on 0x%08X", key);
            PrintThread(tag, *thread, state);
        }
    }

    void PrintCurrentThread(const char* tag)
    {
        if (t_thread != nullptr)
        {
            PrintThread(tag, *t_thread, "running");
            const PPCContext& ctx = *t_thread->context;
            const PPCRegister registers[] = { ctx.r0, ctx.r1, ctx.r2, ctx.r3, ctx.r4, ctx.r5, ctx.r6, ctx.r7, ctx.r8,
                ctx.r9, ctx.r10, ctx.r11, ctx.r12, ctx.r13, ctx.r14, ctx.r15, ctx.r16, ctx.r17, ctx.r18, ctx.r19,
                ctx.r20, ctx.r21, ctx.r22, ctx.r23, ctx.r24, ctx.r25, ctx.r26, ctx.r27, ctx.r28, ctx.r29, ctx.r30,
                ctx.r31 };
            for (int i = 0; i < 32; i++)
                fprintf(stderr, "%s%08X",
                    i % 8 != 0 ? " "
                    : i == 0   ? "r0  "
                    : i == 8   ? "\nr8  "
                    : i == 16  ? "\nr16 "
                               : "\nr24 ",
                    registers[i].u32);
            fprintf(stderr, "\nlr %08X ctr %08X\n", uint32_t(ctx.lr), ctx.ctr.u32);
        }
        else
            fprintf(stderr, "%s not on a guest thread\n", tag);
    }
} // namespace wiiu::coreinit

namespace wiiu
{
    using namespace coreinit;
    using namespace coreinit::os_thread;

    uint32_t CurrentCore() { return t_thread != nullptr ? t_thread->core.load(std::memory_order_relaxed) : 1; }
    uint32_t CurrentThread() { return t_osThread; }

    uint32_t CallGuest(PPCContext& ctx, uint8_t* base, uint32_t function, std::initializer_list<uint32_t> arguments)
    {
        PPCFunc* host = nullptr;
        if (function >= CodeBase && function < DataBase && (function & 3) == 0)
            memcpy(
                reinterpret_cast<char*>(&host), base + FunctionTable + uint64_t(function - CodeBase) * 2, sizeof(host));
        if (host == nullptr)
        {
            fprintf(stderr, "[wiiu] call to 0x%08X, which is no function\n", function);
            return 0;
        }
        const PPCContext saved = ctx;
        PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10 };
        size_t index = 0;
        for (const uint32_t argument : arguments)
            if (index < std::size(registers))
                registers[index++]->u64 = argument;
        host(ctx, base);
        const uint32_t result = ctx.r3.u32;
        ctx = saved;
        return result;
    }

    void StartGuestThread(
        const char* name, uint32_t core, uint32_t priority, void (*body)(PPCContext& ctx, uint8_t* base))
    {
        const auto thread = CreateHostThread(name, core, priority, 0x40000, 0);
        thread->body = body;
        std::lock_guard lock(g_lock);
        thread->suspendCount = 0;
        Start(thread);
    }

    // BOOL OSCreateThread(thread, entry, argc, argv, top of the stack, its size, priority, attributes)
    WIIU_EXPORT(OSCreateThread)
    {
        const uint32_t priority = Arg(ctx, base, 6);
        if (priority > 31)
        {
            fprintf(stderr, "[wiiu] OSCreateThread(0x%08X) refused: priority %d\n", ctx.r3.u32, int32_t(priority));
            Return(ctx, 0);
            return;
        }
        Create(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, priority,
            Arg(ctx, base, 7) & 0xFFFF);
        Return(ctx, 1);
    }

    // The previous suspend count. A thread is made suspended once; nothing suspends it later (no OSSuspendThread).
    WIIU_EXPORT(OSResumeThread)
    {
        std::lock_guard lock(g_lock);
        const auto thread = Find(ctx.r3.u32);
        const uint32_t before = thread != nullptr ? thread->suspendCount : 0;
        if (before != 0)
        {
            thread->suspendCount--;
            g_memory.Write<uint32_t>(thread->address + SuspendCount, thread->suspendCount);
            if (thread->suspendCount == 0 && !thread->started)
                Start(thread);
        }
        Return(ctx, before);
    }

    // BOOL OSJoinThread(thread, int* exit value): the thread's memory is its owner's again on return.
    WIIU_EXPORT(OSJoinThread)
    {
        const uint32_t address = ctx.r3.u32, result = ctx.r4.u32;
        std::unique_lock lock(g_lock);
        const auto thread = Find(address);
        if (thread == nullptr || thread->detached || thread->joining)
        {
            Return(ctx, 0);
            return;
        }
        thread->joining = true;
        if (t_thread != nullptr)
            t_thread->waitingOn.store(address, std::memory_order_relaxed);
        g_exited.wait(lock, [&] { return thread->exited; });
        if (t_thread != nullptr)
            t_thread->waitingOn.store(0, std::memory_order_relaxed);
        g_threads.erase(address);
        g_memory.Write<uint8_t>(address + State, None);
        if (result != 0)
            g_memory.Write<uint32_t>(result, thread->exitValue);
        Return(ctx, 1);
    }

    WIIU_EXPORT(OSDetachThread)
    {
        const uint32_t address = ctx.r3.u32;
        std::lock_guard lock(g_lock);
        if (const auto thread = Find(address))
        {
            thread->detached = true;
            g_memory.Write<uint8_t>(
                address + Attributes, uint8_t(g_memory.Read<uint8_t>(address + Attributes) | Detached));
            if (thread->exited)
            {
                g_memory.Write<uint8_t>(address + State, None);
                g_threads.erase(address);
            }
        }
    }

    WIIU_EXPORT(OSIsThreadTerminated)
    {
        const uint8_t state = g_memory.Read<uint8_t>(ctx.r3.u32 + State);
        Return(ctx, state == None || state == Moribund);
    }

    WIIU_EXPORT(OSGetCurrentThread) { Return(ctx, t_osThread); }
    WIIU_EXPORT(OSGetCoreId) { Return(ctx, CurrentCore()); }

    WIIU_EXPORT(OSGetThreadPriority) { Return(ctx, g_memory.Read<uint32_t>(ctx.r3.u32 + BasePriority)); }
    WIIU_EXPORT(OSSetThreadPriority)
    {
        const uint32_t address = ctx.r3.u32, priority = ctx.r4.u32;
        if (priority > 31)
        {
            Return(ctx, 0);
            return;
        }
        // The host's scheduler is left alone: the priority only orders the waiters of an object.
        g_memory.Write<uint32_t>(address + Priority, priority);
        g_memory.Write<uint32_t>(address + BasePriority, priority);
        Return(ctx, 1);
    }

    WIIU_EXPORT(OSSetThreadAffinity)
    {
        const uint32_t address = ctx.r3.u32, affinity = ctx.r4.u32 & AffinityMask;
        if (affinity == 0)
        {
            Return(ctx, 0);
            return;
        }
        g_memory.Write<uint8_t>(
            address + Attributes, uint8_t((g_memory.Read<uint8_t>(address + Attributes) & ~AffinityMask) | affinity));
        std::lock_guard lock(g_lock);
        if (const auto thread = Find(address); thread != nullptr && (affinity >> thread->core & 1) == 0)
            thread->core = LowestCore(affinity);
        Return(ctx, 1);
    }

    WIIU_EXPORT(OSSetThreadName)
    {
        const uint32_t address = ctx.r3.u32, name = ctx.r4.u32;
        g_memory.Write<uint32_t>(address + Name, name);
        std::lock_guard lock(g_lock);
        if (const auto thread = Find(address); thread != nullptr && name != 0)
        {
            thread->name = static_cast<const char*>(g_memory.Translate(name));
            if (thread.get() == t_thread)
                PlatformSetThreadName(thread->name.c_str());
        }
    }

    // Called thousands of times a frame.
    WIIU_EXPORT(OSGetThreadSpecific)
    {
        Return(ctx, g_memory.Read<uint32_t>(t_osThread + Specific + (ctx.r3.u32 & 15) * 4));
    }
    WIIU_EXPORT(OSSetThreadSpecific)
    {
        g_memory.Write<uint32_t>(t_osThread + Specific + (ctx.r3.u32 & 15) * 4, ctx.r4.u32);
    }

    WIIU_EXPORT(OSYieldThread) { std::this_thread::yield(); }

    WIIU_EXPORT(__gh_errno_ptr) { Return(ctx, t_osThread + Error); }
    WIIU_EXPORT(__gh_set_errno) { g_memory.Write<uint32_t>(t_osThread + Error, ctx.r3.u32); }
}
