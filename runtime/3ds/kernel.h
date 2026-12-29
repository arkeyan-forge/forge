#pragma once

// Horizon's kernel as a 3DS program calls it (svc), answered by the host: memory, handles, threads, synchronisation
// objects, shared memory and the requests to services. What each system call takes and gives: docs/runtime/3ds/kernel.md.
#include "arm_context.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csetjmp>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ctr
{
    // The address space's fixed places.
    constexpr uint32_t CodeBase = 0x00100000;
    constexpr uint32_t HeapBase = 0x08000000, HeapEnd = 0x10000000;
    constexpr uint32_t StackTop = 0x10000000;                            // the main thread's stack ends here
    constexpr uint32_t SharedBase = 0x10000000, SharedEnd = 0x14000000; // where the kernel maps its shared memory
    constexpr uint32_t LinearBase = 0x14000000, LinearSize = 0x08000000; // FCRAM, physical 0x20000000
    constexpr uint32_t NewLinearBase = 0x30000000; // where kernel 2.44 and later put it
    constexpr uint32_t VramBase = 0x1F000000, VramSize = 0x00600000;    // physical 0x18000000
    constexpr uint32_t DspBase = 0x1FF00000, DspSize = 0x00080000;
    constexpr uint32_t ConfigMemory = 0x1FF80000, SharedPage = 0x1FF81000;
    constexpr uint32_t ThreadLocalBase = 0x1FF82000, ThreadLocalSize = 0x200; // one per thread; IPC at +0x80
    constexpr uint32_t CurrentThread = 0xFFFF8000, CurrentProcess = 0xFFFF8001;

    // Result codes.
    constexpr uint32_t Success = 0;
    constexpr uint32_t NotImplemented = 0xF8C007F4;
    constexpr uint32_t InvalidHandle = 0xD8E007F7;
    constexpr uint32_t InvalidAddress = 0xE0E01BF5;
    constexpr uint32_t Timeout = 0x09401BFE;
    constexpr uint32_t OutOfRange = 0xD8E007FD;

    constexpr uint32_t ApplicationMemory = 0x04000000; // an original 3DS's 64 MB for the application

    // The GPU's addresses for the linear heap and VRAM, and back: 0 outside them.
    // The linear heap's place for a program whose header asks for this kernel release (0x22C is 2.44); before the
    // kernel is made.
    void UseKernelRelease(uint32_t release);
    uint32_t LinearHeap();
    uint32_t PhysicalOf(uint32_t address);
    uint32_t VirtualOf(uint32_t physical);

    struct Thread;
    class Kernel;
    class Ipc;

    using Clock = std::chrono::steady_clock;

    // What a handle names.
    struct Object
    {
        virtual ~Object() = default;
        virtual const char* Kind() const = 0;
        // Under the kernel's lock: whether a wait on it would end now, and the taking of what it holds (a mutex, a
        // count) when it does.
        virtual bool Ready(const Thread&) { return false; }
        virtual void Take(Thread&) {}
        // Under the kernel's lock: when it becomes ready by itself (a timer).
        virtual Clock::time_point Due() const { return Clock::time_point::max(); }
    };

    enum class ResetType : uint32_t
    {
        OneShot,
        Sticky,
        Pulse,
    };

    struct Event : Object
    {
        ResetType reset = ResetType::OneShot;
        bool signaled = false;
        const char* Kind() const override { return "event"; }
        bool Ready(const Thread&) override { return signaled; }
        void Take(Thread&) override;
    };

    struct Mutex : Object
    {
        Thread* owner = nullptr;
        uint32_t depth = 0;
        const char* Kind() const override { return "mutex"; }
        bool Ready(const Thread& thread) override { return owner == nullptr || owner == &thread; }
        void Take(Thread& thread) override;
    };

    struct Semaphore : Object
    {
        int32_t count = 0, max = 0;
        const char* Kind() const override { return "semaphore"; }
        bool Ready(const Thread&) override { return count > 0; }
        void Take(Thread&) override { count--; }
    };

    struct Timer : Object
    {
        ResetType reset = ResetType::OneShot;
        bool signaled = false;
        Clock::time_point next = Clock::time_point::max();
        std::chrono::nanoseconds interval{ 0 };
        const char* Kind() const override { return "timer"; }
        bool Ready(const Thread&) override;
        void Take(Thread&) override;
        Clock::time_point Due() const override { return next; }
    };

    struct SharedMemory : Object
    {
        uint32_t address = 0; // where the program sees it; 0 until it is mapped
        uint32_t size = 0;
        const char* Kind() const override { return "shared memory"; }
    };

    // A service the host answers: one object per session (a file), or one that every session to it shares.
    class Service
    {
    public:
        virtual ~Service() = default;
        virtual const char* Name() const = 0;
        // The request in the calling thread's IPC buffer; the answer is written back there.
        virtual void Request(Kernel& kernel, Ipc& ipc) = 0;
    };

    struct Session : Object
    {
        std::shared_ptr<Service> service;
        const char* Kind() const override { return "session"; }
    };

    struct Thread : Object
    {
        uint32_t id = 0;
        uint32_t threadLocal = 0;
        int32_t priority = 0;
        uint32_t core = 0; // 1: the system core, which a thread created for processor 1 runs on beside the others
        bool exited = false;
        std::condition_variable_any wake; // its host thread sleeps here until it has the core
        // Its wait, under the kernel's lock: on objects (one or all of them) or on an arbiter's address.
        const std::vector<std::shared_ptr<Object>>* objects = nullptr;
        uint32_t address = 0;
        uint32_t result = 0, index = 0;
        bool waiting = false, all = false;
        ArmContext ctx{};
        jmp_buf leave; // where ExitThread takes the host thread, when hosted: below the translated frames
        bool hosted = false;
        const char* Kind() const override { return "thread"; }
        bool Ready(const Thread&) override { return exited; }
    };

    struct Simple : Object
    {
        const char* kind;
        explicit Simple(const char* k) : kind(k) {}
        const char* Kind() const override { return kind; }
    };

    class Kernel
    {
    public:
        // Fills the configuration memory the program reads (its memory size, the console's kind, the kernel version).
        explicit Kernel(uint8_t* base);

        // The host's services by name ("fs:USER"); nullptr for one it does not answer.
        std::function<std::shared_ptr<Service>(const std::string& name)> makeService;
        // Called when the program ends itself (ExitProcess, Break), with why.
        std::function<void(const std::string& why)> onExit;

        // Makes the calling host thread the program's main thread (its stack, its thread-local storage), on `core`.
        Thread& AdoptMain(uint32_t core = 0);
        // The calling host thread stops being a guest thread, and gives the core back.
        void Leave();
        // Runs the program's main thread from entry on the calling host thread.
        void RunMain(uint32_t entry);
        // svc #number from the calling guest thread, ctx's registers in, its results written back to them.
        void Call(ArmContext& ctx, uint32_t number);

        uint8_t* Base() const { return m_base; }
        uint32_t Threads() const { return m_threads; } // the program's, alive
        uint32_t LinearUsed() const { return m_linearNext - LinearHeap(); }
        // The calling host thread's guest thread (nullptr on a host thread of the host's own).
        static Thread* Current();

        // For services; each takes the kernel's lock itself.
        uint32_t Add(std::shared_ptr<Object> object);
        std::shared_ptr<Object> Get(uint32_t handle);
        template <typename T>
        std::shared_ptr<T> Get(uint32_t handle)
        {
            return std::dynamic_pointer_cast<T>(Get(handle));
        }
        void Signal(Event& event);
        std::shared_ptr<Event> NewEvent(ResetType reset);
        // A block the kernel places itself (a service's: the GPU's, the inputs'), mapped already.
        std::shared_ptr<SharedMemory> NewSharedMemory(uint32_t size);
        // A block in the linear heap, for a service's own buffers.
        uint32_t AllocateLinear(uint32_t size);

        static void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));

    private:
        uint8_t* m_base;
        int m_trace = 0; // ARKEYAN_3DS_TRACE: 1 logs every request to a service, 2 every system call too
        std::recursive_mutex m_lock;
        std::map<uint32_t, std::shared_ptr<Object>> m_handles;
        // The application's core and the system one, as Horizon gives them: on each the thread running guest code,
        // and those ready to, by priority, first come first served among equals.
        Thread* m_running[2] = {};
        std::vector<Thread*> m_ready;
        std::vector<Thread*> m_waiting; // blocked, in the order they came
        std::vector<uint32_t> m_freeThreadLocal;
        uint32_t m_nextHandle = 0x10;
        uint32_t m_nextThread = 1;
        std::atomic<uint32_t> m_threads{ 0 };
        uint32_t m_linearNext = LinearHeap();
        uint32_t m_sharedNext = SharedBase;

        using Lock = std::unique_lock<std::recursive_mutex>;
        void TakeCore(Lock& lock, Thread& self);
        void ReleaseCore(Thread& self);
        void Exit(Thread& self); // under m_lock
        void FreeThreadLocal(Thread& thread); // under m_lock
        // The ready thread to run next on a core: the highest priority, first come first served among equals.
        Thread* Best(uint32_t core);
        // After a thread became ready, left the core or changed priority: gives a free core to the best ready thread
        // and wakes that one alone; else asks the running thread to yield when a better one is ready.
        void Reschedule(uint32_t core);
        // Gives the core to a thread of higher priority when Reschedule asked for it, and takes it back after.
        void GiveWay(Thread& self);
        // Whether the thread's wait on objects can end now, and the taking of what it waited for.
        static bool CanEnd(Thread& thread);
        static void Take(Thread& thread);
        // After an object changed: ends the waits it allows, the highest priority first.
        void EndWaits();
        void MakeReady(Thread& thread, uint32_t result);
        // Leaves the core until the wait set in `self` ends or the deadline passes; back on the core after.
        uint32_t Block(Lock& lock, Thread& self, Clock::time_point deadline);
        std::shared_ptr<Thread> NewThread(int32_t priority, uint32_t stackTop, uint32_t argument);
        void Run(const std::shared_ptr<Thread>& thread, uint32_t entry);
        uint32_t Wait(
            const std::vector<std::shared_ptr<Object>>& objects, bool all, int64_t nanoseconds, uint32_t& index);
        uint32_t Arbitrate(uint32_t address, uint32_t type, int32_t value, int64_t nanoseconds);
        uint32_t ControlMemory(uint32_t* r);
        std::shared_ptr<Object> Resolve(uint32_t handle);
        std::string GuestString(uint32_t address, uint32_t limit) const;
    };
}
