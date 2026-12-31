// Windows 10+ desktop. The UWP build (Xbox Dev Mode) compiles this file with WINAPI_FAMILY=WINAPI_FAMILY_APP, so
// it only uses calls of the SDK's APP partition, except where marked desktop-only.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "platform/platform.h"
#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <windows.h>
#include <timeapi.h>

extern "C" IMAGE_DOS_HEADER __ImageBase; // this executable, provided by the linker

#if !WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
// In the UWP API surface (windowsapp), but declared for the desktop partition only.
extern "C" WINBASEAPI PVOID WINAPI AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER handler);
#endif

namespace
{
    void (*g_onFault)(const char* description, const void* address);
    void (*g_onFaultEnd)();

    // The ranges that could only be reserved (guest memory, then the tables that cover it): their pages are committed on
    // first access. Written before the count, by the thread that starts the game.
    struct LazyRange
    {
        uint8_t* base;
        size_t size;
    };
    LazyRange g_lazy[8];
    std::atomic<size_t> g_lazyCount{ 0 };

    void* Commit(void* address, size_t size, ULONG protection)
    {
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
        return VirtualAlloc(address, size, MEM_COMMIT, protection);
#else
        return VirtualAllocFromApp(address, size, MEM_COMMIT, protection);
#endif
    }

    // Commits the 64 KB granule holding `address` if it lies in the lazily committed guest space and is only reserved.
    bool CommitOnDemand(const void* address)
    {
        auto* byte = static_cast<const uint8_t*>(address);
        const LazyRange* end = g_lazy + g_lazyCount.load(std::memory_order_acquire);
        if (std::find_if(static_cast<const LazyRange*>(g_lazy), end,
                [&](const LazyRange& range) { return byte >= range.base && byte < range.base + range.size; }) == end)
            return false;
        MEMORY_BASIC_INFORMATION info;
        if (VirtualQuery(byte, &info, sizeof(info)) == 0)
            return false;
        // Another thread may have committed it since this access faulted: then retrying is enough.
        if (info.State == MEM_COMMIT)
            return info.Protect == PAGE_READWRITE;
        if (info.State != MEM_RESERVE)
            return false;
        auto* granule = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(byte) & ~uintptr_t(0xFFFF));
        return Commit(granule, 0x10000, PAGE_READWRITE) != nullptr;
    }

    // First access to a reserved guest page. Runs before the unhandled-exception filter; anything else is passed on.
    LONG WINAPI OnFirstAccess(EXCEPTION_POINTERS* pointers)
    {
        const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
        if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2 &&
            CommitOnDemand(reinterpret_cast<const void*>(record.ExceptionInformation[1])))
            return EXCEPTION_CONTINUE_EXECUTION;
        return EXCEPTION_CONTINUE_SEARCH;
    }

    std::wstring Widen(const char* utf8)
    {
        int length = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
        if (length <= 1)
            return {};
        std::wstring wide(length - 1, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide.data(), length);
        return wide;
    }

    // Each frame as module+offset. The loader rewrites the in-memory ImageBase to where ASLR put the executable, so the
    // executable's frames are printed at the linker's base (0x140000000) for llvm-symbolizer and addr2line.
    void PrintFrame(const void* address)
    {
        HMODULE module = nullptr;
        wchar_t path[MAX_PATH];
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                static_cast<LPCWSTR>(address), &module) ||
            GetModuleFileNameW(module, path, MAX_PATH) == 0)
        {
            fprintf(stderr, "  %p\n", address);
            return;
        }
        auto offset = static_cast<unsigned long long>(
            static_cast<const uint8_t*>(address) - reinterpret_cast<const uint8_t*>(module));
        const wchar_t* name = wcsrchr(path, L'\\') != nullptr ? wcsrchr(path, L'\\') + 1 : path;
        if (module == reinterpret_cast<HMODULE>(&__ImageBase))
            fprintf(stderr, "  0x%llX (executable +0x%llX)\n", 0x140000000ull + offset, offset);
        else
            fprintf(stderr, "  %p %ls+0x%llX\n", address, name, offset);
    }

    // Translated code keeps the guest's values in them: the address that was wrong is one of these plus an offset.
    void PrintRegisters(const CONTEXT& c)
    {
#if defined(_M_X64) || defined(__x86_64__)
        const std::pair<const char*, DWORD64> registers[] = { { "rax", c.Rax }, { "rbx", c.Rbx }, { "rcx", c.Rcx },
            { "rdx", c.Rdx }, { "rsi", c.Rsi }, { "rdi", c.Rdi }, { "rbp", c.Rbp }, { "rsp", c.Rsp }, { "r8", c.R8 },
            { "r9", c.R9 }, { "r10", c.R10 }, { "r11", c.R11 }, { "r12", c.R12 }, { "r13", c.R13 }, { "r14", c.R14 },
            { "r15", c.R15 } };
        fprintf(stderr, "[crash] registers:");
        for (const auto& [name, value] : registers)
            fprintf(stderr, " %s %llX", name, value);
        fprintf(stderr, "\n");
#endif
    }

    uint32_t (*g_guestBefore)(const void* address, const void*& start);

    // The translated function holding `address`, 0 when it is the runtime's or the system's code.
    uint32_t GuestFunction(const void* address)
    {
        void* module = nullptr;
        const void* start = nullptr;
        if (RtlPcToFileHeader(const_cast<void*>(address), &module) == nullptr || module != &__ImageBase)
            return 0;
        const uint32_t guest = g_guestBefore(address, start);
        if (guest == 0)
            return 0;
        // A function that never moves the stack has no unwind entry: then the one before the address must have none too.
        DWORD64 image = 0;
        const auto* entry = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(address), &image, nullptr);
        const bool holds = entry != nullptr
                               ? image + entry->BeginAddress == reinterpret_cast<DWORD64>(start)
                               : RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(start), &image, nullptr) == nullptr;
        return holds ? guest : 0;
    }

    void PrintBacktrace()
    {
        fprintf(stderr, "Backtrace:\n");
        void* frames[64];
        const USHORT count = RtlCaptureStackBackTrace(0, 64, frames, nullptr);
        for (USHORT i = 0; i < count; i++)
            PrintFrame(frames[i]);
        if (g_guestBefore == nullptr)
            return;
        // Innermost first, as platform_posix.cpp says it.
        uint32_t last = 0;
        int named = 0;
        for (USHORT i = 0; i < count && named < 4; i++)
        {
            const uint32_t guest = GuestFunction(frames[i]);
            if (guest == 0 || guest == last)
                continue;
            last = guest;
            fprintf(stderr, "%ssub_%08X",
                named == 0   ? "[crash] guest function: "
                : named == 1 ? ", called from "
                             : ", ",
                guest);
            named++;
        }
        fprintf(stderr, "%s",
            named != 0 ? "\n" : "[crash] guest function: none named on the host stack (the fault is in host code)\n");
    }

    // An unhandled-exception filter rather than a vectored handler: vectored handlers also see first-chance faults
    // that DLLs (GPU drivers) handle themselves, and AddVectoredExceptionHandler is desktop-only in the SDK headers.
    LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* pointers)
    {
        const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
        const void* address = record.ExceptionAddress;
        const char* access = "";
        if ((record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || record.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
            record.NumberParameters >= 2)
        {
            address = reinterpret_cast<const void*>(record.ExceptionInformation[1]);
            const ULONG_PTR kind = record.ExceptionInformation[0];
            access = kind == 0 ? " reading" : kind == 1 ? " writing" : " executing";
        }

        char description[48];
        snprintf(description, sizeof(description), "exception 0x%08lX%s", record.ExceptionCode, access);
        g_onFault(description, address);

        fprintf(stderr, "Executable loaded at %p (frames below at the linker's base 0x140000000)\n",
            static_cast<void*>(&__ImageBase));
        fprintf(stderr, "Faulting instruction:\n");
        PrintFrame(record.ExceptionAddress);
        PrintRegisters(*pointers->ContextRecord);
        PrintBacktrace();
        if (g_onFaultEnd != nullptr)
            g_onFaultEnd();
        PlatformExitProcess(1);
    }

    // abort() (the runtime's own fatal errors) does not reach the unhandled-exception filter: same report from SIGABRT.
    void OnAbort(int)
    {
        g_onFault("abort", nullptr);
        PrintBacktrace();
        if (g_onFaultEnd != nullptr)
            g_onFaultEnd();
        PlatformExitProcess(1);
    }

    DWORD WINAPI ThreadMain(void* argument)
    {
        std::unique_ptr<std::function<void()>> body(static_cast<std::function<void()>*>(argument));
        (*body)();
        return 0;
    }
}

void PlatformInit()
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    // Sleeps and timed waits (the 1 ms KeTimeStampBundle tick, VBlank pacing, KeDelayExecutionThread) otherwise
    // round up to the 15.6 ms system tick. Desktop-only: UWP has no equivalent.
    timeBeginPeriod(1);
    // Since Windows 11, a process whose window is behind another or minimised loses that 1 ms timer and is slowed down
    // (power throttling): the game and its sound then ran in slow motion out of focus. Opt out of both.
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif
    PROCESS_POWER_THROTTLING_STATE throttling{};
    throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    throttling.ControlMask =
        PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    throttling.StateMask = 0;
    if (!SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling, sizeof(throttling)))
        fprintf(stderr, "[system] power throttling: could not opt out (error %lu)\n", GetLastError());
    else
        fprintf(stderr, "[system] power throttling: off (full speed and 1 ms timers out of focus)\n");
#endif
}

void PlatformInstallFaultHandler(void (*onFault)(const char* description, const void* address), void (*onEnd)())
{
    g_onFault = onFault;
    g_onFaultEnd = onEnd;
    SetUnhandledExceptionFilter(OnUnhandledException);
    signal(SIGABRT, OnAbort);
}

void PlatformNameGuestCode(uint32_t (*before)(const void* address, const void*& start)) { g_guestBefore = before; }

uint8_t* PlatformReserveMemory(size_t size)
{
    // Committed up front, as the guest may touch any of it. Unlike mmap's MAP_NORESERVE, this counts against the
    // system commit limit (RAM + page file) immediately, though pages still take memory only once touched.
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    void* memory = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void* memory = VirtualAllocFromApp(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#endif
    if (memory != nullptr)
        return static_cast<uint8_t*>(memory);

    // Over the commit limit (no page file, or a console's per-title budget: about 5 GB for an Xbox One game): reserve
    // only, and commit 64 KB at a time where the guest first touches it (PlatformCommitMemory covers system calls).
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    memory = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_READWRITE);
#else
    memory = VirtualAllocFromApp(nullptr, size, MEM_RESERVE, PAGE_READWRITE);
#endif
    const size_t count = g_lazyCount.load(std::memory_order_relaxed);
    if (memory == nullptr || count == std::size(g_lazy) ||
        (count == 0 && AddVectoredExceptionHandler(1, OnFirstAccess) == nullptr))
        return nullptr;
    g_lazy[count] = { static_cast<uint8_t*>(memory), size };
    g_lazyCount.store(count + 1, std::memory_order_release);
    fprintf(
        stderr, "[platform] cannot commit %zu MB up front: guest memory is committed on first access\n", size >> 20);
    return static_cast<uint8_t*>(memory);
}

// The address space of PlatformReserveAddressSpace: a placeholder (Windows 10 1803 and later), split at each range
// mapped into it. Without the placeholder functions (looked up, as older systems and Wine versions lack them), the
// reservation is released at once and each range is mapped at its address: nothing else is expected to allocate there
// in between, as the host maps it right after.
namespace
{
#ifndef MEM_RESERVE_PLACEHOLDER
    constexpr ULONG MEM_RESERVE_PLACEHOLDER = 0x00040000;
    constexpr ULONG MEM_REPLACE_PLACEHOLDER = 0x00004000;
    constexpr ULONG MEM_PRESERVE_PLACEHOLDER = 0x00000002;
#endif
    using VirtualAlloc2Function = void*(WINAPI*)(HANDLE, void*, SIZE_T, ULONG, ULONG, void*, ULONG);
    using MapViewOfFile3Function = void*(WINAPI*)(HANDLE, HANDLE, void*, ULONG64, SIZE_T, ULONG, ULONG, void*, ULONG);
    struct Placeholders
    {
        VirtualAlloc2Function allocate = nullptr;
        MapViewOfFile3Function map = nullptr;
    };
    const Placeholders& PlaceholderFunctions()
    {
        static const Placeholders functions = [] {
            Placeholders found;
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
            if (HMODULE kernel = GetModuleHandleW(L"kernelbase.dll"))
            {
                found.allocate = reinterpret_cast<VirtualAlloc2Function>(GetProcAddress(kernel, "VirtualAlloc2"));
                found.map = reinterpret_cast<MapViewOfFile3Function>(GetProcAddress(kernel, "MapViewOfFile3"));
            }
#endif
            if (found.allocate == nullptr || found.map == nullptr)
                found = {};
            return found;
        }();
        return functions;
    }
} // namespace

uint8_t* PlatformReserveAddressSpace(size_t size)
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    const Placeholders& placeholders = PlaceholderFunctions();
    if (placeholders.allocate != nullptr)
        return static_cast<uint8_t*>(placeholders.allocate(
            nullptr, nullptr, size, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, nullptr, 0));
    void* memory = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
    if (memory != nullptr)
        VirtualFree(memory, 0, MEM_RELEASE);
    return static_cast<uint8_t*>(memory);
#else
    (void)size;
    return nullptr; // not in the UWP build yet
#endif
}

bool PlatformMapPrivate(uint8_t* address, size_t size)
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    const Placeholders& placeholders = PlaceholderFunctions();
    if (placeholders.allocate == nullptr)
        return VirtualAlloc(address, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == address;
    // Splits the range out of the placeholder: refused, harmlessly, when the range is the whole placeholder.
    VirtualFree(address, size, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER);
    return placeholders.allocate(nullptr, address, size, MEM_RESERVE | MEM_COMMIT | MEM_REPLACE_PLACEHOLDER,
               PAGE_READWRITE, nullptr, 0) == address;
#else
    (void)address;
    (void)size;
    return false;
#endif
}

PlatformSharedMemory PlatformCreateSharedMemory(size_t size)
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    HANDLE mapping = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, DWORD(uint64_t(size) >> 32), DWORD(size), nullptr);
    return mapping != nullptr ? reinterpret_cast<PlatformSharedMemory>(mapping) : -1;
#else
    (void)size;
    return -1;
#endif
}

bool PlatformMapShared(uint8_t* address, size_t size, PlatformSharedMemory memory)
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    HANDLE mapping = reinterpret_cast<HANDLE>(memory);
    const Placeholders& placeholders = PlaceholderFunctions();
    if (placeholders.map == nullptr)
        return MapViewOfFileEx(mapping, FILE_MAP_ALL_ACCESS, 0, 0, size, address) == address;
    VirtualFree(address, size, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER);
    return placeholders.map(mapping, GetCurrentProcess(), address, 0, size, MEM_REPLACE_PLACEHOLDER, PAGE_READWRITE,
               nullptr, 0) == address;
#else
    (void)address;
    (void)size;
    (void)memory;
    return false;
#endif
}

bool PlatformProtectNoAccess(void* address, size_t size)
{
    ULONG previous;
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    if (VirtualProtect(address, size, PAGE_NOACCESS, &previous))
        return true;
#else
    if (VirtualProtectFromApp(address, size, PAGE_NOACCESS, &previous))
        return true;
#endif
    // Only reserved (lazy commit): committing it inaccessible keeps OnFirstAccess away from it.
    return Commit(address, size, PAGE_NOACCESS) != nullptr;
}

bool PlatformProtectReadOnly(void* address, size_t size, bool readOnly)
{
    ULONG previous;
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    return VirtualProtect(address, size, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous);
#else
    return VirtualProtectFromApp(address, size, readOnly ? PAGE_READONLY : PAGE_READWRITE, &previous);
#endif
}

size_t PlatformPageSize()
{
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return info.dwPageSize;
}

namespace
{
    bool (*volatile g_writeFaultFilter)(void* address);

    // A write to a page write_watch.cpp made read-only; anything else goes on to the other handlers. ExceptionInformation:
    // [0] 1 for a write, [1] the address.
    LONG WINAPI OnWriteFault(EXCEPTION_POINTERS* pointers)
    {
        const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
        bool (*filter)(void*) = g_writeFaultFilter;
        if (filter != nullptr && record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2 &&
            record.ExceptionInformation[0] == 1 && filter(reinterpret_cast<void*>(record.ExceptionInformation[1])))
            return EXCEPTION_CONTINUE_EXECUTION;
        return EXCEPTION_CONTINUE_SEARCH;
    }
}

bool PlatformInstallWriteFaultFilter(bool (*handled)(void* address))
{
    g_writeFaultFilter = handled;
    static void* const installed = AddVectoredExceptionHandler(1, OnWriteFault);
    return installed != nullptr;
}

void PlatformStartThread(size_t stackSize, std::function<void()> body)
{
    // The stack size is a reservation: pages are committed as the stack grows.
    HANDLE thread = CreateThread(nullptr, stackSize, ThreadMain, new std::function<void()>(std::move(body)),
        STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread != nullptr)
        CloseHandle(thread);
}

void PlatformSetThreadName(const char* name) { SetThreadDescription(GetCurrentThread(), Widen(name).c_str()); }

#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
namespace
{
    uint64_t CpuNs(const FILETIME& kernel, const FILETIME& user)
    {
        auto ticks = [](const FILETIME& t) { return uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime; };
        return (ticks(kernel) + ticks(user)) * 100; // 100 ns units
    }
}

bool PlatformProcessCpuNs(uint64_t& ns)
{
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        return false;
    ns = CpuNs(kernel, user);
    return true;
}

// A handle of its own, kept for the run (one per measured thread).
uint64_t PlatformThreadCpuClock()
{
    HANDLE thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentThreadId());
    return thread != nullptr ? uint64_t(reinterpret_cast<uintptr_t>(thread)) : 0;
}

bool PlatformThreadCpuNs(uint64_t clock, uint64_t& ns)
{
    FILETIME created, exited, kernel, user;
    if (clock == 0 || !GetThreadTimes(reinterpret_cast<HANDLE>(uintptr_t(clock)), &created, &exited, &kernel, &user))
        return false;
    ns = CpuNs(kernel, user);
    return true;
}
#else
bool PlatformProcessCpuNs(uint64_t&) { return false; }
uint64_t PlatformThreadCpuClock() { return 0; }
bool PlatformThreadCpuNs(uint64_t, uint64_t&) { return false; }
#endif

void PlatformSetThreadTimingCritical(uint32_t periodUs)
{
    // timeBeginPeriod(1) (PlatformInit) already makes timed waits precise to about 1 ms. Highest, not time critical: a
    // title's mixing thread spins while its worker runs, and at time critical it could keep the game off a small CPU.
    if (!SetThreadPriority(GetCurrentThread(), periodUs == 0 ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_HIGHEST))
        fprintf(stderr, "[platform] thread priority: not raised (error %lu)\n", GetLastError());
}

void PlatformSetProcessAhead(bool ahead)
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    if (!SetPriorityClass(GetCurrentProcess(), ahead ? ABOVE_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS))
        fprintf(stderr, "[system] process priority: not changed (error %lu)\n", GetLastError());
    else
        fprintf(stderr, "[system] process priority: %s\n", ahead ? "above normal while online" : "normal");
#else
    (void)ahead;
#endif
}

void PlatformCommitMemory(const void* address, size_t size)
{
    if (g_lazyCount.load(std::memory_order_acquire) == 0 || size == 0)
        return;
    auto* begin = static_cast<uint8_t*>(const_cast<void*>(address));
    for (size_t at = 0; at < size; at += 0x10000)
        CommitOnDemand(begin + at);
    CommitOnDemand(begin + size - 1);
}

PlatformFile PlatformOpenFile(const char* path)
{
    // CreateFile2 is the call both desktop and UWP have. A UWP app can only open paths it has access to
    // (CreateFile2FromAppW with the broadFileSystemAccess capability for a user-chosen ISO).
    HANDLE file = CreateFile2(Widen(path).c_str(), GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING, nullptr);
    return reinterpret_cast<PlatformFile>(file); // INVALID_HANDLE_VALUE is -1
}

int64_t PlatformReadFile(PlatformFile file, void* buffer, uint32_t size, uint64_t offset)
{
    PlatformCommitMemory(buffer, size);

    // On a synchronous handle, ReadFile reads at the OVERLAPPED offset, so concurrent reads don't share a file pointer.
    OVERLAPPED overlapped{};
    overlapped.Offset = uint32_t(offset);
    overlapped.OffsetHigh = uint32_t(offset >> 32);
    DWORD read = 0;
    if (!ReadFile(reinterpret_cast<HANDLE>(file), buffer, size, &read, &overlapped))
        return GetLastError() == ERROR_HANDLE_EOF ? 0 : -1;
    return read;
}

int PlatformLastError() { return int(GetLastError()); }

void PlatformCloseFile(PlatformFile file) { CloseHandle(reinterpret_cast<HANDLE>(file)); }

void PlatformExitProcess(int code)
{
    TerminateProcess(GetCurrentProcess(), UINT(code));
    std::_Exit(code);
}

bool PlatformStartAgain(const char* name, const char* value)
{
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
    std::wstring program(32768, L'\0');
    program.resize(GetModuleFileNameW(nullptr, program.data(), DWORD(program.size())));
    if (program.empty() || !SetEnvironmentVariableA(name, value))
        return false;
    std::wstring commandLine = GetCommandLineW(); // CreateProcessW may write into it
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(
            program.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#else
    (void)name;
    (void)value;
    return false;
#endif
}
