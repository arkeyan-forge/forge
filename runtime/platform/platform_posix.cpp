#include "platform/platform.h"
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <iterator>
#include <memory>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>
// Bionic has backtrace() from Android 13 and memfd_create() from Android 11 only.
#if !defined(__ANDROID__) || __ANDROID_API__ >= 33
#define ARKEYAN_HAS_BACKTRACE 1
#include <execinfo.h>
#endif
#if defined(__ANDROID__) && __ANDROID_API__ < 30
#include <linux/memfd.h>
#include <sys/syscall.h>
#endif
#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#endif

namespace
{
    void (*g_onFault)(const char* description, const void* address);
    void (*g_onFaultEnd)();
    std::atomic<bool (*)(void* address)> g_writeFaultFilter;

    // The thread printing a fault report. A fault on another thread meanwhile waits for the report to end the
    // process; a fault inside the report itself ends it at once.
    std::atomic<bool> g_reporting;
    std::atomic<pthread_t> g_reporter;

    // Faults are reported on this stack when the thread has one (threads started by PlatformStartThread and the one
    // that installed the handler), so that a stack overflow can be reported too.
    constexpr size_t AltStackSize = 64 * 1024;
    // Keeps the block reachable for leak checkers while its thread runs: the kernel's record is not scanned.
    thread_local void* t_altStack;

    void InstallAltStack()
    {
        stack_t stack{};
        stack.ss_sp = t_altStack = malloc(AltStackSize);
        stack.ss_size = AltStackSize;
        if (stack.ss_sp != nullptr && sigaltstack(&stack, nullptr) != 0)
            free(stack.ss_sp);
    }

    void RemoveAltStack()
    {
        stack_t stack{}, previous{};
        stack.ss_flags = SS_DISABLE;
        if (sigaltstack(&stack, &previous) == 0 && !(previous.ss_flags & SS_DISABLE))
            free(previous.ss_sp);
    }

    void WriteError(const char* text)
    {
        ssize_t written = write(STDERR_FILENO, text, strlen(text));
        (void)written;
    }

    struct Registers
    {
        uintptr_t pc = 0, lr = 0, fp = 0, sp = 0;
    };

    Registers InterruptedRegisters(const void* context)
    {
        const auto* ucontext = static_cast<const ucontext_t*>(context);
        Registers r;
#if defined(__APPLE__) && defined(__aarch64__)
        r.pc = ucontext->uc_mcontext->__ss.__pc;
        r.lr = ucontext->uc_mcontext->__ss.__lr;
        r.fp = ucontext->uc_mcontext->__ss.__fp;
        r.sp = ucontext->uc_mcontext->__ss.__sp;
#elif defined(__APPLE__) && defined(__x86_64__)
        r.pc = ucontext->uc_mcontext->__ss.__rip;
        r.fp = ucontext->uc_mcontext->__ss.__rbp;
        r.sp = ucontext->uc_mcontext->__ss.__rsp;
#elif defined(__linux__) && defined(__aarch64__)
        r.pc = ucontext->uc_mcontext.pc;
        r.lr = ucontext->uc_mcontext.regs[30];
        r.fp = ucontext->uc_mcontext.regs[29];
        r.sp = ucontext->uc_mcontext.sp;
#elif defined(__linux__) && defined(__x86_64__)
        r.pc = ucontext->uc_mcontext.gregs[REG_RIP];
        r.fp = ucontext->uc_mcontext.gregs[REG_RBP];
        r.sp = ucontext->uc_mcontext.gregs[REG_RSP];
#endif
        return r;
    }

    // What the faulting access did, where the system says it.
    const char* AccessKind(const void* context)
    {
        [[maybe_unused]] const auto* ucontext = static_cast<const ucontext_t*>(context);
#if defined(__APPLE__) && defined(__aarch64__)
        const uint32_t syndrome = ucontext->uc_mcontext->__es.__esr, kind = syndrome >> 26;
        if (kind == 0x24 || kind == 0x25) // a data abort, whose bit 6 says a write
            return (syndrome & 0x40) != 0 ? " writing" : " reading";
        return kind == 0x20 || kind == 0x21 ? " executing" : "";
#elif defined(__linux__) && defined(__x86_64__)
        if (ucontext->uc_mcontext.gregs[REG_TRAPNO] != 14) // no page fault: the system does not know the address either
            return "";
        const auto error = ucontext->uc_mcontext.gregs[REG_ERR];
        return (error & 16) != 0 ? " executing" : (error & 2) != 0 ? " writing" : " reading";
#else
        return "";
#endif
    }

    // Translated code keeps the guest's values in them: the address that was wrong is one of these plus an offset.
    void PrintRegisters(const void* context)
    {
        [[maybe_unused]] const auto* ucontext = static_cast<const ucontext_t*>(context);
        fprintf(stderr, "[crash] registers:");
#if defined(__APPLE__) && defined(__aarch64__)
        for (int i = 0; i < 29; i++)
            fprintf(stderr, " x%d %llX", i, (unsigned long long)ucontext->uc_mcontext->__ss.__x[i]);
#elif defined(__linux__) && defined(__aarch64__)
        for (int i = 0; i < 29; i++)
            fprintf(stderr, " x%d %llX", i, (unsigned long long)ucontext->uc_mcontext.regs[i]);
#elif defined(__linux__) && defined(__x86_64__)
        // In the order of REG_R8 to REG_RSP.
        static constexpr const char* Names[] = { "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "rdi", "rsi",
            "rbp", "rbx", "rdx", "rax", "rcx", "rsp" };
        for (size_t i = 0; i < std::size(Names); i++)
            fprintf(stderr, " %s %llX", Names[i], (unsigned long long)ucontext->uc_mcontext.gregs[i]);
#else
        fprintf(stderr, " not known on this system");
#endif
        fprintf(stderr, "\n");
    }

    // The calling thread's stack, [low, high).
    bool ThreadStack(uintptr_t& low, uintptr_t& high)
    {
#if defined(__APPLE__)
        high = uintptr_t(pthread_get_stackaddr_np(pthread_self()));
        low = high - pthread_get_stacksize_np(pthread_self());
        return true;
#else
        pthread_attr_t attributes;
        void* address = nullptr;
        size_t size = 0;
        if (pthread_getattr_np(pthread_self(), &attributes) != 0)
            return false;
        pthread_attr_getstack(&attributes, &address, &size);
        pthread_attr_destroy(&attributes);
        low = uintptr_t(address);
        high = low + size;
        return true;
#endif
    }

    // The recompiled guest functions on the stack (sub_XXXXXXXX), innermost first: the crash report names the guest function
    // that was running from them.
    constexpr int MaxGuestFrames = 4;
    int g_guestFrames;
    char g_guestNames[MaxGuestFrames][32];
    int g_namedFrames; // frames dladdr named at all: none means the executable exports no symbols

    void PrintCodeAddress(const char* label, uintptr_t address)
    {
        Dl_info info{};
        // NOLINTNEXTLINE(performance-no-int-to-ptr): an address from the interrupted code
        bool found = address != 0 && dladdr(reinterpret_cast<void*>(address), &info) != 0;
        // The symbol is sub_XXXXXXXX, __imp__sub_XXXXXXXX or the C++ mangling of one: the guest address is the 8 hex digits.
        if (const char* at = found && info.dli_sname != nullptr ? strstr(info.dli_sname, "sub_") : nullptr;
            at != nullptr && g_guestFrames < MaxGuestFrames && strspn(at + 4, "0123456789ABCDEF") >= 8)
        {
            char name[13];
            snprintf(name, sizeof(name), "%.12s", at);
            if (g_guestFrames == 0 || strcmp(g_guestNames[g_guestFrames - 1], name) != 0)
                snprintf(g_guestNames[g_guestFrames++], sizeof(g_guestNames[0]), "%s", name);
        }
        if (found && info.dli_sname != nullptr)
        {
            g_namedFrames++;
            fprintf(stderr, "%s 0x%llx %s + %llu (%s)\n", label, (unsigned long long)address, info.dli_sname,
                (unsigned long long)(address - uintptr_t(info.dli_saddr)), info.dli_fname);
        }
        else if (found)
            fprintf(stderr, "%s 0x%llx (%s + 0x%llx)\n", label, (unsigned long long)address, info.dli_fname,
                (unsigned long long)(address - uintptr_t(info.dli_fbase)));
        else
            fprintf(stderr, "%s 0x%llx\n", label, (unsigned long long)address);
    }

    // The faulting instruction, the link register (when a wild function pointer is called, the frame chain cannot
    // name the caller but the link register still does), then the interrupted code's frame-pointer chain.
    void PrintFaultingCode(const void* context)
    {
        char name[64] = "";
        pthread_getname_np(pthread_self(), name, sizeof(name));
        Registers r = InterruptedRegisters(context);
        fprintf(
            stderr, "thread \"%s\", sp 0x%llx, fp 0x%llx\n", name, (unsigned long long)r.sp, (unsigned long long)r.fp);
        PrintCodeAddress("pc", r.pc);
        if (r.lr != 0)
            PrintCodeAddress("lr", r.lr);

        uintptr_t low = 0, high = 0;
        bool stackKnown = ThreadStack(low, high);
        int depth = 0;
        uintptr_t fp = r.fp;
        while (stackKnown && depth < 64)
        {
            // A frame record is { previous fp, return address }, deeper frames sit at higher addresses.
            if (fp < low || fp + 2 * sizeof(uintptr_t) > high || fp % sizeof(uintptr_t) != 0)
                break;
            // NOLINTNEXTLINE(performance-no-int-to-ptr): an address from the interrupted code
            const uintptr_t* record = reinterpret_cast<const uintptr_t*>(fp);
            if (record[1] == 0)
                break;
            char label[8];
            snprintf(label, sizeof(label), "#%d", depth++);
            PrintCodeAddress(label, record[1]);
            if (record[0] <= fp)
                break;
            fp = record[0];
        }
        if (depth == 0)
        {
            // No frame record to walk (code built without frame pointers): ask the unwinder, from this handler.
#ifdef ARKEYAN_HAS_BACKTRACE
            void* frames[64];
            backtrace_symbols_fd(frames, backtrace(frames, 64), STDERR_FILENO);
#else
            fprintf(stderr, "[crash] no frame record to walk\n");
#endif
        }

        // Which guest function it was: the innermost recompiled one on the host stack, then its callers.
        if (g_guestFrames > 0)
        {
            fprintf(stderr, "[crash] guest function: %s", g_guestNames[0]);
            for (int i = 1; i < g_guestFrames; i++)
                fprintf(stderr, "%s%s", i == 1 ? ", called from " : ", ", g_guestNames[i]);
            fprintf(stderr, "\n");
        }
        else if (g_namedFrames > 0)
            fprintf(stderr, "[crash] guest function: none named on the host stack (the fault is in host code)\n");
        else
            fprintf(stderr, "[crash] guest function: unknown (no symbol names: the executable exports none)\n");

        // Raw addresses can be symbolised later: atos -o <executable> -l <base> <address>...
        Dl_info self{};
        if (dladdr(reinterpret_cast<void*>(&PrintFaultingCode), &self) != 0)
            fprintf(stderr, "executable %s loaded at %p\n", self.dli_fname, self.dli_fbase);
    }

    void OnSignal(int signal, siginfo_t* info, void* context)
    {
        if (signal == SIGSEGV || signal == SIGBUS)
        {
            bool (*filter)(void*) = g_writeFaultFilter.load(std::memory_order_acquire);
            if (filter != nullptr && filter(info->si_addr))
                return;
        }
        if (g_onFault == nullptr)
        {
            // Only the write fault filter is installed (a unit test): the access faults again into the default action.
            ::signal(signal, SIG_DFL);
            return;
        }
        bool expected = false;
        if (!g_reporting.compare_exchange_strong(expected, true))
        {
            if (pthread_equal(g_reporter.load(), pthread_self()))
            {
                WriteError("\nFault while printing the fault report\n");
                _exit(1);
            }
            while (true)
                pause(); // the first report ends the process
        }
        g_reporter = pthread_self();

        char description[48];
        snprintf(description, sizeof(description), "signal %d%s%s", signal,
            signal == SIGABRT   ? " abort"
            : signal == SIGSEGV ? " segv"
            : signal == SIGBUS  ? " bus"
            : signal == SIGILL  ? " illegal"
            : signal == SIGTRAP ? " trap"
                                : "",
            signal == SIGSEGV || signal == SIGBUS ? AccessKind(context) : "");
        g_onFault(description, info->si_addr);
        PrintRegisters(context);
        PrintFaultingCode(context);
        if (g_onFaultEnd != nullptr)
            g_onFaultEnd();
        _exit(1);
    }

    void* ThreadMain(void* argument)
    {
        std::unique_ptr<std::function<void()>> body(static_cast<std::function<void()>*>(argument));
        InstallAltStack();
        (*body)();
        RemoveAltStack();
        return nullptr;
    }
}

void PlatformInit() {}

void PlatformInstallFaultHandler(void (*onFault)(const char* description, const void* address), void (*onEnd)())
{
    g_onFault = onFault;
    g_onFaultEnd = onEnd;
    InstallAltStack();

    struct sigaction action{};
    action.sa_sigaction = OnSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, nullptr);
    sigaction(SIGBUS, &action, nullptr);
    sigaction(SIGTRAP, &action, nullptr); // libc++ hardening assertions and __builtin_trap
    sigaction(SIGILL, &action, nullptr);
    sigaction(SIGABRT, &action,
        nullptr); // the runtime's own fatal errors (abort(): a full heap)
}

uint8_t* PlatformReserveMemory(size_t size)
{
    // Anonymous pages are committed lazily, so reserving a large range is cheap.
    void* memory = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    return memory != MAP_FAILED ? static_cast<uint8_t*>(memory) : nullptr;
}

uint8_t* PlatformReserveAddressSpace(size_t size)
{
    void* memory = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    return memory != MAP_FAILED ? static_cast<uint8_t*>(memory) : nullptr;
}

bool PlatformMapPrivate(uint8_t* address, size_t size)
{
    return mmap(address, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | MAP_FIXED, -1, 0) ==
           address;
}

PlatformSharedMemory PlatformCreateSharedMemory(size_t size)
{
#if defined(__ANDROID__) && __ANDROID_API__ < 30
    int fd = int(syscall(__NR_memfd_create, "arkeyan", MFD_CLOEXEC));
#elif defined(__linux__)
    int fd = memfd_create("arkeyan", MFD_CLOEXEC);
#else
    // No memfd on macOS: a POSIX shared memory object, unlinked at once so nothing outlives the process.
    static std::atomic<unsigned> counter{ 0 };
    char name[64];
    snprintf(name, sizeof(name), "/arkeyan-%d-%u", int(getpid()), counter.fetch_add(1));
    int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd >= 0)
        shm_unlink(name);
#endif
    if (fd < 0)
        return -1;
    if (ftruncate(fd, off_t(size)) != 0)
    {
        close(fd);
        return -1;
    }
    return fd;
}

bool PlatformMapShared(uint8_t* address, size_t size, PlatformSharedMemory memory)
{
    return mmap(address, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, int(memory), 0) == address;
}

bool PlatformProtectNoAccess(void* address, size_t size) { return mprotect(address, size, PROT_NONE) == 0; }

bool PlatformProtectReadOnly(void* address, size_t size, bool readOnly)
{
    return mprotect(address, size, readOnly ? PROT_READ : PROT_READ | PROT_WRITE) == 0;
}

size_t PlatformPageSize() { return size_t(sysconf(_SC_PAGESIZE)); }

bool PlatformInstallWriteFaultFilter(bool (*handled)(void* address))
{
    g_writeFaultFilter.store(handled, std::memory_order_release);
    if (g_onFault == nullptr)
    {
        struct sigaction action{};
        action.sa_sigaction = OnSignal;
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigaction(SIGSEGV, &action, nullptr);
        sigaction(SIGBUS, &action, nullptr);
    }
    return true;
}

void PlatformStartThread(size_t stackSize, std::function<void()> body)
{
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, stackSize);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);

    pthread_t handle;
    pthread_create(&handle, &attributes, ThreadMain, new std::function<void()>(std::move(body)));
    pthread_attr_destroy(&attributes);
}

void PlatformSetThreadName(const char* name)
{
#if defined(__APPLE__)
    pthread_setname_np(name);
#else
    // Linux rejects names longer than 15 bytes instead of truncating them.
    char truncated[16];
    snprintf(truncated, sizeof(truncated), "%s", name);
    pthread_setname_np(pthread_self(), truncated);
#endif
}

bool PlatformProcessCpuNs(uint64_t& ns)
{
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0)
        return false;
    auto total = [](const timeval& t) { return uint64_t(t.tv_sec) * 1'000'000'000ull + uint64_t(t.tv_usec) * 1000; };
    ns = total(usage.ru_utime) + total(usage.ru_stime);
    return true;
}

// The clock's kind in the high word (1), its id in the low one: macOS a Mach thread port, Linux a CPU clock id.
uint64_t PlatformThreadCpuClock()
{
#if defined(__APPLE__)
    return 1ull << 32 | pthread_mach_thread_np(pthread_self());
#else
    clockid_t clock;
    if (pthread_getcpuclockid(pthread_self(), &clock) != 0)
        return 0;
    return 1ull << 32 | uint32_t(clock);
#endif
}

bool PlatformThreadCpuNs(uint64_t clock, uint64_t& ns)
{
    if (clock >> 32 != 1)
        return false;
#if defined(__APPLE__)
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(mach_port_t(uint32_t(clock)), THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) !=
        KERN_SUCCESS)
        return false;
    auto total = [](const time_value_t& t) {
        return uint64_t(t.seconds) * 1'000'000'000ull + uint64_t(t.microseconds) * 1000;
    };
    ns = total(info.user_time) + total(info.system_time);
    return true;
#else
    timespec time{};
    if (clock_gettime(clockid_t(int32_t(uint32_t(clock))), &time) != 0)
        return false;
    ns = uint64_t(time.tv_sec) * 1'000'000'000ull + uint64_t(time.tv_nsec);
    return true;
#endif
}

void PlatformSetThreadTimingCritical(uint32_t periodUs)
{
#if defined(__APPLE__)
    // Up to an eighth of the period of work, done within a quarter of it; a thread that works longer is demoted by the
    // kernel to the normal policy, so a slow interrupt callback costs nothing worse than before.
    mach_timebase_info_data_t timebase;
    mach_timebase_info(&timebase);
    auto ticks = [&](uint64_t us) { return uint32_t(us * 1000 * timebase.denom / timebase.numer); };
    thread_time_constraint_policy_data_t policy{ ticks(periodUs), ticks(periodUs / 8), ticks(periodUs / 4), 1 };
    thread_standard_policy_data_t standard{};
    kern_return_t result =
        periodUs == 0 ? thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_STANDARD_POLICY,
                            reinterpret_cast<thread_policy_t>(&standard), THREAD_STANDARD_POLICY_COUNT)
                      : thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                            reinterpret_cast<thread_policy_t>(&policy), THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    if (result != KERN_SUCCESS)
        fprintf(stderr, "[platform] real-time thread policy refused (%d)\n", result);
#else
    (void)periodUs;
#endif
}

void PlatformSetProcessAhead(bool) {}

void PlatformCommitMemory(const void*, size_t) {}

PlatformFile PlatformOpenFile(const char* path) { return open(path, O_RDONLY); }

void PlatformExitProcess(int code) { std::_Exit(code); }

int64_t PlatformReadFile(PlatformFile file, void* buffer, uint32_t size, uint64_t offset)
{
    return pread(int(file), buffer, size, off_t(offset));
}

int PlatformLastError() { return errno; }

void PlatformCloseFile(PlatformFile file) { close(int(file)); }

bool PlatformStartAgain(const char*, const char*) { return false; }

void PlatformNameGuestCode(uint32_t (*)(const void*, const void*&)) {}
