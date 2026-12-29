#include "kernel.h"
#include "host/pause.h"
#include "ipc.h"
#include "platform/platform.h"
#include <algorithm>
#include <cstdarg>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <thread>

namespace ctr
{
    namespace
    {
        uint32_t g_linear = LinearBase; // UseKernelRelease
        constexpr uint64_t TickRate = 268111856; // the ARM11's clock, which GetSystemTick counts
        constexpr size_t HostStack = 16u << 20;  // translated frames are larger than the guest's
        constexpr uint32_t ThreadLocalSlots = 64;
        thread_local Thread* t_current = nullptr;

        // The host's clock, less the time it kept the game paused.
        uint64_t Nanoseconds()
        {
            return hostpause::Steady(uint64_t(Clock::now().time_since_epoch() / std::chrono::nanoseconds(1)));
        }
        const uint64_t g_start = Nanoseconds();

        Clock::time_point Deadline(int64_t nanoseconds)
        {
            // Negative, or past centuries (where the clock would overflow): no end.
            constexpr int64_t Centuries = int64_t(1) << 62;
            return nanoseconds < 0 || nanoseconds >= Centuries ? Clock::time_point::max()
                                                               : Clock::now() + std::chrono::nanoseconds(nanoseconds);
        }
    }

    void UseKernelRelease(uint32_t release) { g_linear = release >= 0x22C ? NewLinearBase : LinearBase; }
    uint32_t LinearHeap() { return g_linear; }

    uint32_t PhysicalOf(uint32_t address)
    {
        if (address - g_linear < LinearSize)
            return address - g_linear + 0x20000000;
        if (address >= VramBase && address < VramBase + VramSize)
            return address - VramBase + 0x18000000;
        return 0;
    }

    uint32_t VirtualOf(uint32_t physical)
    {
        if (physical - 0x20000000 < LinearSize)
            return physical - 0x20000000 + g_linear;
        if (physical >= 0x18000000 && physical < 0x18000000 + VramSize)
            return physical - 0x18000000 + VramBase;
        return 0;
    }

    void Event::Take(Thread&)
    {
        if (reset != ResetType::Sticky)
            signaled = false;
    }

    void Mutex::Take(Thread& thread)
    {
        owner = &thread;
        depth++;
    }

    bool Timer::Ready(const Thread&)
    {
        const Clock::time_point now = Clock::now();
        if (now >= next)
        {
            signaled = true;
            next = interval.count() > 0 ? next + interval : Clock::time_point::max();
            if (next < now) // late by more than an interval: no burst to catch up
                next = now + interval;
        }
        return signaled;
    }

    void Timer::Take(Thread&)
    {
        if (reset != ResetType::Sticky)
            signaled = false;
    }

    void Kernel::Log(const char* format, ...)
    {
        char text[512];
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(text, sizeof(text), format, arguments);
        va_end(arguments);
        fprintf(stderr, "[3ds] %s\n", text);
    }

    Kernel::Kernel(uint8_t* base) : m_base(base)
    {
        const char* trace = getenv("ARKEYAN_3DS_TRACE");
        m_trace = trace != nullptr ? atoi(trace) : 0;
        arm::Store<uint8_t>(m_base, ConfigMemory + 0x02, 0x1D); // kernel 2.29: the release the header asks for
        arm::Store<uint8_t>(m_base, ConfigMemory + 0x03, 2);
        arm::Store<uint8_t>(m_base, ConfigMemory + 0x14, 1); // a retail console
        arm::Store<uint32_t>(m_base, ConfigMemory + 0x40, ApplicationMemory);
        for (uint32_t i = ThreadLocalSlots; i-- > 1;)
            m_freeThreadLocal.push_back(ThreadLocalBase + i * ThreadLocalSize);
    }

    Thread* Kernel::Current() { return t_current; }

    uint32_t Kernel::Add(std::shared_ptr<Object> object)
    {
        std::lock_guard lock(m_lock);
        const uint32_t handle = m_nextHandle++;
        m_handles[handle] = std::move(object);
        return handle;
    }

    std::shared_ptr<Object> Kernel::Get(uint32_t handle)
    {
        std::lock_guard lock(m_lock);
        return Resolve(handle);
    }

    std::shared_ptr<Object> Kernel::Resolve(uint32_t handle)
    {
        if (handle == CurrentThread && t_current != nullptr)
            for (const auto& [h, object] : m_handles)
                if (object.get() == t_current)
                    return object;
        const auto it = m_handles.find(handle);
        return it == m_handles.end() ? nullptr : it->second;
    }

    void Kernel::Signal(Event& event)
    {
        std::lock_guard lock(m_lock);
        event.signaled = true;
        m_changed.notify_all();
    }

    std::shared_ptr<Event> Kernel::NewEvent(ResetType reset)
    {
        auto event = std::make_shared<Event>();
        event->reset = reset;
        return event;
    }

    std::shared_ptr<SharedMemory> Kernel::NewSharedMemory(uint32_t size)
    {
        auto block = std::make_shared<SharedMemory>();
        block->size = (size + 0xFFF) & ~0xFFFu;
        return block;
    }

    uint32_t Kernel::AllocateLinear(uint32_t size)
    {
        std::lock_guard lock(m_lock);
        size = (size + 0xFFF) & ~0xFFFu;
        if (size > g_linear + LinearSize - m_linearNext)
            return 0;
        const uint32_t address = m_linearNext;
        m_linearNext += size;
        return address;
    }

    std::string Kernel::GuestString(uint32_t address, uint32_t limit) const
    {
        std::string text;
        for (uint32_t i = 0; i < limit; i++)
        {
            const char c = char(arm::Load<uint8_t>(m_base, address + i));
            if (c == 0)
                break;
            text += c;
        }
        return text;
    }

    std::shared_ptr<Thread> Kernel::NewThread(int32_t priority, uint32_t stackTop, uint32_t argument)
    {
        std::lock_guard lock(m_lock);
        if (m_freeThreadLocal.empty())
            return nullptr;
        auto thread = std::make_shared<Thread>();
        m_threads++;
        thread->id = m_nextThread++;
        thread->priority = priority;
        thread->threadLocal = m_freeThreadLocal.back();
        m_freeThreadLocal.pop_back();
        memset(m_base + thread->threadLocal, 0, ThreadLocalSize);
        thread->ctx.r[0] = argument;
        thread->ctx.r[13] = stackTop & ~7u;
        thread->ctx.tls = thread->threadLocal;
        thread->ctx.exclusiveAddress = 1;
        return thread;
    }

    Thread* Kernel::Best(uint32_t core)
    {
        Thread* best = nullptr;
        for (Thread* thread : m_ready) // first come first served among equals
            if (thread->core == core && (best == nullptr || thread->priority < best->priority))
                best = thread;
        for (Thread* thread : m_waiting)
            if (thread->core == core && (best == nullptr || thread->priority < best->priority) && thread->runnable())
                best = thread;
        return best;
    }

    void Kernel::TakeCore(Lock& lock, Thread& self)
    {
        Thread*& running = m_running[self.core];
        if (running == &self)
            return;
        if (std::find(m_ready.begin(), m_ready.end(), &self) == m_ready.end())
            m_ready.push_back(&self);
        m_changed.notify_all();
        // Of lower priority, the running thread yields at its next system call or loop turn.
        if (running != nullptr && self.priority < running->priority)
            __atomic_store_n(&running->ctx.preempt, 1u, __ATOMIC_RELAXED);
        m_changed.wait(lock, [&] { return running == nullptr && Best(self.core) == &self; });
        std::erase(m_ready, &self);
        running = &self;
    }

    void Kernel::GiveWay(Lock& lock, Thread& self)
    {
        __atomic_store_n(&self.ctx.preempt, 0u, __ATOMIC_RELAXED);
        if (Thread* best = Best(self.core); best != nullptr && best != &self && best->priority < self.priority)
        {
            // Preempted, it keeps its turn before the others of its priority (a creator goes on before the thread
            // it made, even when a higher one ran in between).
            ReleaseCore(self);
            m_ready.insert(m_ready.begin(), &self);
            TakeCore(lock, self);
        }
    }

    template <class Wake>
    void Kernel::Block(Thread& self, Wake wait)
    {
        m_waiting.push_back(&self);
        wait();
        std::erase(m_waiting, &self);
        self.runnable = nullptr;
    }

    void Kernel::ReleaseCore(Thread& self)
    {
        if (m_running[self.core] == &self)
            m_running[self.core] = nullptr;
        m_changed.notify_all();
    }

    void Kernel::Run(const std::shared_ptr<Thread>& thread, uint32_t entry)
    {
        t_current = thread.get();
        {
            Lock lock(m_lock);
            TakeCore(lock, *thread);
        }
        thread->ctx.r[14] = 0; // a return from the entry ends the thread
        arm::Target(thread->ctx, entry)(thread->ctx, m_base);
        std::lock_guard lock(m_lock);
        Exit(*thread);
    }

    void Kernel::Exit(Thread& thread)
    {
        thread.exited = true;
        m_threads--;
        FreeThreadLocal(thread);
        ReleaseCore(thread);
    }

    void Kernel::FreeThreadLocal(Thread& thread)
    {
        // A game makes more threads over a run than there are slots. A slot outlives its thread until the last handle
        // is closed: the game may still read what the thread left there.
        if (!thread.exited || thread.threadLocal == ThreadLocalBase || thread.threadLocal == 0)
            return;
        for (const auto& [handle, object] : m_handles)
            if (object.get() == &thread)
                return;
        m_freeThreadLocal.push_back(thread.threadLocal);
        thread.threadLocal = 0;
    }

    Thread& Kernel::AdoptMain(uint32_t core)
    {
        auto thread = std::make_shared<Thread>();
        m_threads++;
        thread->id = m_nextThread++;
        thread->priority = 0x30;
        thread->core = core;
        thread->threadLocal = ThreadLocalBase;
        thread->ctx.r[13] = StackTop;
        thread->ctx.tls = ThreadLocalBase;
        thread->ctx.exclusiveAddress = 1;
        Add(thread);
        t_current = thread.get();
        Lock lock(m_lock);
        TakeCore(lock, *thread);
        return *thread;
    }

    void Kernel::Leave()
    {
        std::lock_guard lock(m_lock);
        if (t_current != nullptr)
            ReleaseCore(*t_current);
        t_current = nullptr;
    }

    void Kernel::RunMain(uint32_t entry)
    {
        Thread& thread = AdoptMain();
        arm::Target(thread.ctx, entry)(thread.ctx, m_base);
    }

    uint32_t Kernel::Wait(
        const std::vector<std::shared_ptr<Object>>& objects, bool all, int64_t nanoseconds, uint32_t& index)
    {
        Thread& self = *t_current;
        const Clock::time_point deadline = Deadline(nanoseconds);
        Lock lock(m_lock);
        // Back on the core before the program goes on, whatever the outcome.
        struct Resume
        {
            Kernel& kernel;
            Lock& lock;
            Thread& self;
            ~Resume() { kernel.TakeCore(lock, self); }
        } resume{ *this, lock, self };
        for (;;)
        {
            if (all)
            {
                bool ready = true;
                for (const auto& object : objects)
                    ready = ready && object->Ready(self);
                if (ready)
                {
                    for (const auto& object : objects)
                        object->Take(self);
                    index = 0;
                    return Success;
                }
            }
            else
                for (uint32_t i = 0; i < objects.size(); i++)
                    if (objects[i]->Ready(self))
                    {
                        objects[i]->Take(self);
                        index = i;
                        return Success;
                    }
            Clock::time_point wake = deadline;
            for (const auto& object : objects)
                wake = std::min(wake, object->Due());
            if (Clock::now() >= deadline)
                return Timeout;
            ReleaseCore(self);
            self.runnable = [&] {
                if (Clock::now() >= deadline)
                    return true;
                bool ready = all;
                for (const auto& object : objects)
                    ready = all ? ready && object->Ready(self) : ready || object->Ready(self);
                return ready;
            };
            Block(self, [&] {
                if (wake == Clock::time_point::max())
                    m_changed.wait(lock);
                else
                    m_changed.wait_until(lock, wake);
            });
        }
    }

    uint32_t Kernel::Arbitrate(uint32_t address, uint32_t type, int32_t value, int64_t nanoseconds)
    {
        Lock lock(m_lock);
        if (type == 0) // signal: wake value of the waiters on address, in the order they came; all when negative
        {
            for (auto it = m_arbiterWaiters.begin(); it != m_arbiterWaiters.end() && value != 0;)
                if ((*it)->address == address)
                {
                    (*it)->woken = true;
                    it = m_arbiterWaiters.erase(it);
                    value--;
                }
                else
                    ++it;
            m_changed.notify_all();
            return Success;
        }
        if (type > 4)
            return NotImplemented;
        const int32_t word = int32_t(arm::Load<uint32_t>(m_base, address));
        if (word >= value)
            return Success;
        if (type == 2 || type == 4)
            arm::Store<uint32_t>(m_base, address, uint32_t(word - 1));
        Waiter waiter{ address };
        m_arbiterWaiters.push_back(&waiter);
        Thread& self = *t_current;
        ReleaseCore(self);
        struct Resume
        {
            Kernel& kernel;
            Lock& lock;
            Thread& self;
            ~Resume() { kernel.TakeCore(lock, self); }
        } resume{ *this, lock, self };
        const Clock::time_point deadline = type >= 3 ? Deadline(nanoseconds) : Clock::time_point::max();
        self.runnable = [&] { return waiter.woken || Clock::now() >= deadline; };
        bool timedOut = false;
        Block(self, [&] {
            while (!waiter.woken && !timedOut)
                if (deadline == Clock::time_point::max())
                    m_changed.wait(lock);
                else if (m_changed.wait_until(lock, deadline) == std::cv_status::timeout && !waiter.woken)
                    timedOut = true;
        });
        if (timedOut)
        {
            std::erase(m_arbiterWaiters, &waiter);
            return Timeout;
        }
        return Success;
    }

    uint32_t Kernel::ControlMemory(uint32_t* r)
    {
        // The whole address space is there already, zeroed: committing is choosing the address.
        const uint32_t operation = r[0] & 0xFF, linear = r[0] & 0x10000, size = r[3];
        if (operation == 3 && linear)
        {
            const uint32_t address = AllocateLinear(size);
            if (address == 0)
                return InvalidAddress;
            r[1] = address;
            return Success;
        }
        if (operation == 3 && (r[1] < HeapBase || r[1] >= HeapEnd || size > HeapEnd - r[1]))
            return InvalidAddress;
        if (operation == 4) // map: the stack's mirror the program reads at r1 from r2
            memcpy(m_base + r[1], m_base + r[2], size);
        if (operation == 5) // unmap: what the program wrote to the mirror goes back
            memcpy(m_base + r[2], m_base + r[1], size);
        // Else a commit at the address asked for, which r1 holds already; free and protect change nothing.
        return Success;
    }

    void Kernel::Call(ArmContext& ctx, uint32_t number)
    {
        uint32_t* r = ctx.r;
        Thread& self = *t_current;
        if (number == ArmYield)
        {
            Lock lock(m_lock);
            GiveWay(lock, self);
            return;
        }
        if (m_trace >= 2)
            Log("thread %u: svc %02X (%08X %08X %08X %08X) lr %08X", self.id, number, r[0], r[1], r[2], r[3], r[14]);
        // A thread of higher priority made ready since (by a signal, a timer, the host) runs first; one this call made
        // ready (a new thread, a signal) runs before the program goes on, as on the console.
        struct Preempt
        {
            Kernel& kernel;
            Thread& self;
            void operator()() const
            {
                Lock lock(kernel.m_lock);
                kernel.GiveWay(lock, self);
            }
            ~Preempt() { (*this)(); }
        } preempt{ *this, self };
        preempt();
        switch (number)
        {
        case 0x01: // ControlMemory(operation, address, address 2, size, permissions) -> address
            if (m_trace >= 1)
                Log("ControlMemory(%08X, %08X, %08X, %08X, %u)", r[0], r[1], r[2], r[3], r[4]);
            r[0] = ControlMemory(r);
            break;
        case 0x02: // QueryMemory(-, -, address) -> base, size, permissions, state, page flags
            r[1] = r[2] & ~0xFFFu;
            r[2] = 0x1000;
            r[3] = 3;
            r[4] = 5;
            r[5] = 0;
            r[0] = Success;
            break;
        case 0x03: // ExitProcess()
            if (onExit)
                onExit("the program exited");
            break;
        case 0x08: // CreateThread(priority, entry, argument, stack top, processor) -> handle
        {
            const uint32_t entry = r[1];
            auto thread = NewThread(int32_t(r[0]), r[3], r[2]);
            if (thread == nullptr)
            {
                r[0] = OutOfRange;
                break;
            }
            r[1] = Add(thread);
            r[0] = Success;
            thread->core = int32_t(r[4]) == 1 ? 1 : 0;
            {
                std::lock_guard lock(m_lock);
                m_ready.push_back(thread.get()); // ready now: before its host thread starts
            }
            Log("CreateThread(%08X, argument %08X, stack %08X, priority %d, processor %d) -> thread %u", entry,
                thread->ctx.r[0], thread->ctx.r[13], int32_t(thread->priority), int32_t(r[4]), thread->id);
            PlatformStartThread(HostStack, [this, thread, entry] { Run(thread, entry); });
            break;
        }
        case 0x09: // ExitThread()
        {
            {
                std::lock_guard lock(m_lock);
                Exit(self);
            }
            for (;;) // the translated code above cannot unwind: this host thread just stays
                std::this_thread::sleep_for(std::chrono::hours(1));
        }
        case 0x0A: // SleepThread(nanoseconds, low then high): 0 lets the others of its priority run
        {
            Lock lock(m_lock);
            ReleaseCore(self);
            lock.unlock();
            std::this_thread::sleep_for(std::chrono::nanoseconds(int64_t(uint64_t(r[1]) << 32 | r[0])));
            lock.lock();
            TakeCore(lock, self);
            break;
        }
        case 0x0B: // GetThreadPriority(-, thread) -> priority
        {
            auto thread = Get<Thread>(r[1]);
            r[1] = thread ? uint32_t(thread->priority) : 0;
            r[0] = thread ? Success : InvalidHandle;
            break;
        }
        case 0x0C: // SetThreadPriority(thread, priority)
        {
            std::lock_guard lock(m_lock);
            auto thread = std::dynamic_pointer_cast<Thread>(Resolve(r[0]));
            if (thread)
                thread->priority = int32_t(r[1]);
            r[0] = thread ? Success : InvalidHandle;
            break;
        }
        case 0x11: // GetProcessorID() -> processor: a library keeps data per core, and two run at once
            r[0] = self.core;
            break;
        case 0x13: // CreateMutex(-, locked) -> handle
        {
            auto mutex = std::make_shared<Mutex>();
            if (r[1] != 0)
                mutex->Take(self);
            r[1] = Add(mutex);
            r[0] = Success;
            break;
        }
        case 0x14: // ReleaseMutex(mutex)
        {
            std::lock_guard lock(m_lock);
            auto mutex = std::dynamic_pointer_cast<Mutex>(Resolve(r[0]));
            if (mutex == nullptr || mutex->owner != &self)
            {
                r[0] = mutex == nullptr ? InvalidHandle : 0xD8E0041F;
                break;
            }
            if (--mutex->depth == 0)
                mutex->owner = nullptr;
            m_changed.notify_all();
            r[0] = Success;
            break;
        }
        case 0x15: // CreateSemaphore(-, initial, maximum) -> handle
        {
            auto semaphore = std::make_shared<Semaphore>();
            semaphore->count = int32_t(r[1]);
            semaphore->max = int32_t(r[2]);
            r[1] = Add(semaphore);
            r[0] = Success;
            break;
        }
        case 0x16: // ReleaseSemaphore(-, semaphore, count) -> the count before
        {
            std::lock_guard lock(m_lock);
            auto semaphore = std::dynamic_pointer_cast<Semaphore>(Resolve(r[1]));
            if (semaphore == nullptr)
            {
                r[0] = InvalidHandle;
                break;
            }
            r[1] = uint32_t(semaphore->count);
            semaphore->count = std::min(semaphore->max, semaphore->count + int32_t(r[2]));
            m_changed.notify_all();
            r[0] = Success;
            break;
        }
        case 0x17: // CreateEvent(-, reset type) -> handle
            r[1] = Add(NewEvent(ResetType(r[1] % 3)));
            r[0] = Success;
            break;
        case 0x18: // SignalEvent(event)
        case 0x19: // ClearEvent(event)
        {
            std::lock_guard lock(m_lock);
            auto event = std::dynamic_pointer_cast<Event>(Resolve(r[0]));
            if (event == nullptr)
            {
                r[0] = InvalidHandle;
                break;
            }
            event->signaled = number == 0x18;
            m_changed.notify_all();
            r[0] = Success;
            break;
        }
        case 0x1A: // CreateTimer(-, reset type) -> handle
        {
            auto timer = std::make_shared<Timer>();
            timer->reset = ResetType(r[1] % 3);
            r[1] = Add(timer);
            r[0] = Success;
            break;
        }
        case 0x1B: // SetTimer(timer, interval low, initial low, initial high, interval high)
        case 0x1C: // CancelTimer(timer)
        case 0x1D: // ClearTimer(timer)
        {
            std::lock_guard lock(m_lock);
            auto timer = std::dynamic_pointer_cast<Timer>(Resolve(r[0]));
            if (timer == nullptr)
            {
                r[0] = InvalidHandle;
                break;
            }
            if (number == 0x1B)
            {
                const int64_t initial = int64_t(uint64_t(r[3]) << 32 | r[2]);
                timer->interval = std::chrono::nanoseconds(int64_t(uint64_t(r[4]) << 32 | r[1]));
                timer->next = Clock::now() + std::chrono::nanoseconds(std::max<int64_t>(initial, 0));
            }
            else if (number == 0x1C)
                timer->next = Clock::time_point::max();
            else
                timer->signaled = false;
            m_changed.notify_all();
            r[0] = Success;
            break;
        }
        case 0x1E: // CreateMemoryBlock(other's permissions, address, size, own permissions) -> handle
        {
            auto block = std::make_shared<SharedMemory>();
            block->size = (r[2] + 0xFFF) & ~0xFFFu;
            block->address = r[1] != 0 ? r[1] : AllocateLinear(block->size);
            r[1] = Add(block);
            r[0] = Success;
            break;
        }
        case 0x1F: // MapMemoryBlock(block, address, own permissions, other's permissions)
        {
            std::lock_guard lock(m_lock);
            auto block = std::dynamic_pointer_cast<SharedMemory>(Resolve(r[0]));
            if (block == nullptr)
            {
                r[0] = InvalidHandle;
                break;
            }
            uint32_t address = r[1];
            if (address == 0)
            {
                address = m_sharedNext;
                m_sharedNext += block->size;
            }
            if (block->address != 0 && block->address != address)
                Log("MapMemoryBlock: a block at %08X mapped again at %08X, which does not follow it", block->address,
                    address);
            else
                block->address = address;
            r[0] = Success;
            break;
        }
        case 0x20: // UnmapMemoryBlock(block, address)
            r[0] = Success;
            break;
        case 0x21: // CreateAddressArbiter() -> handle
            r[1] = Add(std::make_shared<Simple>("arbiter"));
            r[0] = Success;
            break;
        case 0x22: // ArbitrateAddress(arbiter, address, type, value, nanoseconds low, high)
            r[0] = Get(r[0]) == nullptr ? InvalidHandle
                                        : Arbitrate(r[1], r[2], int32_t(r[3]), int64_t(uint64_t(r[5]) << 32 | r[4]));
            break;
        case 0x23: // CloseHandle(handle)
        {
            std::lock_guard lock(m_lock);
            const auto it = m_handles.find(r[0]);
            if (it == m_handles.end())
            {
                r[0] = InvalidHandle;
                break;
            }
            const auto thread = std::dynamic_pointer_cast<Thread>(it->second);
            m_handles.erase(it);
            if (thread)
                FreeThreadLocal(*thread);
            r[0] = Success;
            break;
        }
        case 0x24: // WaitSynchronization1(handle, -, nanoseconds low, high)
        {
            auto object = Get(r[0]);
            uint32_t index = 0;
            r[0] = object == nullptr ? InvalidHandle
                                     : Wait({ object }, false, int64_t(uint64_t(r[3]) << 32 | r[2]), index);
            break;
        }
        case 0x25: // WaitSynchronizationN(nanoseconds low, handles, count, all, nanoseconds high) -> index
        {
            std::vector<std::shared_ptr<Object>> objects;
            for (uint32_t i = 0; i < r[2] && i < 64; i++)
                if (auto object = Get(arm::Load<uint32_t>(m_base, r[1] + i * 4)))
                    objects.push_back(object);
                else
                {
                    objects.clear();
                    break;
                }
            uint32_t index = 0;
            r[0] = objects.empty() && r[2] != 0 ? InvalidHandle
                                                : Wait(objects, r[3] != 0, int64_t(uint64_t(r[4]) << 32 | r[0]), index);
            r[1] = index;
            break;
        }
        case 0x27: // DuplicateHandle(-, handle) -> handle
        {
            std::lock_guard lock(m_lock);
            std::shared_ptr<Object> object =
                r[1] == CurrentProcess ? std::make_shared<Simple>("process") : Resolve(r[1]);
            if (object == nullptr)
            {
                r[0] = InvalidHandle;
                break;
            }
            r[1] = Add(object);
            r[0] = Success;
            break;
        }
        case 0x28: // GetSystemTick() -> ticks, low then high
        {
            const uint64_t ticks = (Nanoseconds() - g_start) / 1000 * TickRate / 1000000;
            r[0] = uint32_t(ticks);
            r[1] = uint32_t(ticks >> 32);
            break;
        }
        case 0x2B: // GetProcessInfo(-, process, type) -> value low, high
            if (r[2] == 20) // what turns a linear address into the GPU's physical one, added
            {
                r[1] = 0x20000000 - LinearHeap();
                r[2] = 0;
                r[0] = Success;
                break;
            }
            [[fallthrough]];
        case 0x2A: // GetSystemInfo(-, type, parameter) -> value low, high
        case 0x2C: // GetThreadInfo(-, thread, type) -> value low, high
            Log("svc 0x%02X(%08X, %08X) answered 0", number, r[1], r[2]);
            r[1] = r[2] = 0;
            r[0] = Success;
            break;
        case 0x2D: // ConnectToPort(-, name) -> session
        {
            const std::string name = GuestString(r[1], 12);
            auto service = makeService ? makeService(name) : nullptr;
            if (service == nullptr)
            {
                Log("ConnectToPort(\"%s\"): no such port", name.c_str());
                r[0] = 0xD88007FA;
                break;
            }
            auto session = std::make_shared<Session>();
            session->service = std::move(service);
            r[1] = Add(session);
            r[0] = Success;
            break;
        }
        case 0x32: // SendSyncRequest(session): the request is in this thread's IPC buffer
        {
            auto session = Get<Session>(r[0]);
            if (session == nullptr)
            {
                r[0] = InvalidHandle;
                break;
            }
            Ipc ipc(m_base, self.threadLocal);
            const uint32_t header = ipc.Header(), first = ipc.Word(1), second = ipc.Word(2);
            session->service->Request(*this, ipc);
            if (m_trace)
                Log("thread %u: %s %08X (%08X %08X) -> %08X %08X %08X", self.id, session->service->Name(), header,
                    first, second, ipc.Word(1), ipc.Word(2), ipc.Word(3));
            r[0] = Success;
            break;
        }
        case 0x35: // GetProcessId(-, process) -> id
            r[1] = 0x24;
            r[0] = Success;
            break;
        case 0x36: // GetProcessIdOfThread(-, thread) -> id
            r[1] = 0x24;
            r[0] = Success;
            break;
        case 0x37: // GetThreadId(-, thread) -> id
        {
            auto thread = Get<Thread>(r[1]);
            r[1] = thread ? thread->id : 0;
            r[0] = thread ? Success : InvalidHandle;
            break;
        }
        case 0x38: // GetResourceLimit(-, process) -> handle
            r[1] = Add(std::make_shared<Simple>("limit"));
            r[0] = Success;
            break;
        case 0x39: // GetResourceLimitLimitValues(values, limit, names, count)
        case 0x3A: // GetResourceLimitCurrentValues(values, limit, names, count)
        {
            // Per name: priority, memory, threads, events, mutexes, semaphores, timers, shared memory, arbiters, CPU.
            static constexpr uint64_t limits[10] = { 0x18, ApplicationMemory, 32, 32, 32, 8, 8, 16, 2, 0 };
            for (uint32_t i = 0; i < r[3] && i < 16; i++)
            {
                const uint32_t name = arm::Load<uint32_t>(m_base, r[2] + i * 4);
                const uint64_t value = number == 0x39 && name < 10 ? limits[name] : 0;
                arm::Store<uint64_t>(m_base, r[0] + i * 8, value);
            }
            r[0] = Get(r[1]) ? Success : InvalidHandle;
            break;
        }
        case 0x3C: // Break(reason)
            if (onExit)
                onExit("the program broke into the debugger, reason " + std::to_string(r[0]));
            break;
        case 0x3D: // OutputDebugString(text, length)
            Log("debug: %s", GuestString(r[0], std::min<uint32_t>(r[1], 256)).c_str());
            break;
        case 0x52: // InvalidateProcessDataCache
        case 0x53: // StoreProcessDataCache
        case 0x54: // FlushProcessDataCache: one memory on the host
            r[0] = Success;
            break;
        default:
            Log("svc 0x%02X is not answered (r0 %08X r1 %08X r2 %08X r3 %08X, from before %08X)", number, r[0], r[1],
                r[2], r[3], r[14]);
            r[0] = NotImplemented;
            break;
        }
    }
}
