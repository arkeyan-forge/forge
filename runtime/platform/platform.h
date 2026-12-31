#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

// Host operating system services used by the runtime. Everything OS-specific lives behind this header:
// platform_posix.cpp (macOS, Linux) and platform_win32.cpp (Windows desktop, later UWP / Xbox Dev Mode).
// timebase.cpp holds the CPU-specific counter frequency.

// Process-wide setup, first thing in main().
void PlatformInit();

// Metal device creation can be denied before the backend can read its device name.
bool PlatformHasMetalDevice();

// Fatal faults (bad memory access, illegal instruction, trap) call `onFault` with a short description and the
// faulting address (the data address for memory faults), then the platform prints a backtrace, calls `onEnd` and
// exits with 1.
void PlatformInstallFaultHandler(
    void (*onFault)(const char* description, const void* address), void (*onEnd)() = nullptr);

// Windows: names the translated functions of a crash report. `before` gives the guest address and the start of the last
// one at or before a host address, 0 when there is none. The other systems read the executable's symbols.
void PlatformNameGuestCode(uint32_t (*before)(const void* address, const void*& start));

// `before` for a translation's table, which ends with a null host.
template <auto& Table>
uint32_t GuestFunctionBefore(const void* address, const void*& start)
{
    uint32_t guest = 0;
    uintptr_t nearest = 0;
    for (const auto* function = &Table[0]; function->host != nullptr; function++)
        if (const uintptr_t host = reinterpret_cast<uintptr_t>(function->host);
            host <= reinterpret_cast<uintptr_t>(address) && host > nearest)
        {
            nearest = host;
            guest = uint32_t(function->guest);
            start = reinterpret_cast<const void*>(function->host);
        }
    return guest;
}

// `size` bytes of zero-filled, readable and writable address space whose pages take host memory once touched.
// Returns nullptr on failure.
uint8_t* PlatformReserveMemory(size_t size);

// An address space mapped range by range, where one memory can sit at several addresses (the Wii's: each memory
// has a second address, its uncached mirror). `size` bytes, none accessible yet; nullptr on failure. The ranges below
// are aligned to 64 KB (Windows maps no finer), inside one such reservation, and never overlap.
uint8_t* PlatformReserveAddressSpace(size_t size);
// Zero-filled, readable and writable memory at `address`.
bool PlatformMapPrivate(uint8_t* address, size_t size);
// Memory to map at several addresses: -1 on failure.
using PlatformSharedMemory = intptr_t;
PlatformSharedMemory PlatformCreateSharedMemory(size_t size);
// The whole of `memory` (`size` bytes, as created) at `address`; every address it is mapped at sees the same bytes.
bool PlatformMapShared(uint8_t* address, size_t size, PlatformSharedMemory memory);

// Makes the page-aligned range inaccessible: any access faults.
bool PlatformProtectNoAccess(void* address, size_t size);

// Makes the page-aligned range read-only (a write faults), or readable and writable again.
bool PlatformProtectReadOnly(void* address, size_t size, bool readOnly);

// The granularity of PlatformProtectReadOnly (16 KB on Apple silicon, 4 KB elsewhere).
size_t PlatformPageSize();

// Memory faults are first offered to `handled` (write_watch.cpp), on the faulting thread inside the signal handler: it
// returns true when it made the access possible, which is then retried (POSIX: SIGSEGV/SIGBUS; Windows: a vectored
// exception handler, writes only). False if the hook cannot be installed: nothing may then rely on it.
bool PlatformInstallWriteFaultFilter(bool (*handled)(void* address));

// Runs `body` on a new detached host thread with a stack of `stackSize` bytes.
void PlatformStartThread(size_t stackSize, std::function<void()> body);

// Names the calling thread for debuggers and crash reports.
void PlatformSetThreadName(const char* name);

// Desktop Windows: starts a new copy of this program with the same command line and `name`=`value` added to its
// environment (the switch to Vulkan, main.cpp). False when it did not start, and on the other systems.
bool PlatformStartAgain(const char* name, const char* value);

// CPU time (user and system) the whole process has used, in nanoseconds; false where it cannot be read.
bool PlatformProcessCpuNs(uint64_t& ns);
// The calling thread's CPU clock, which PlatformThreadCpuNs reads from any thread while the thread lives (0: none).
uint64_t PlatformThreadCpuClock();
bool PlatformThreadCpuNs(uint64_t clock, uint64_t& ns);

// Asks the scheduler to wake the calling thread on time, every `periodUs` microseconds, for a short computation (the
// emulated vertical blank). macOS: the real-time (time constraint) policy: timed waits otherwise ended 2-8 ms late
// (timer coalescing), 0.03 ms with it. Windows: the highest normal thread priority (timed waits are already precise
// with timeBeginPeriod(1) in PlatformInit). Linux: nothing yet. `periodUs` 0: back to the normal scheduling.
void PlatformSetThreadTimingCritical(uint32_t periodUs);

// While a game is online, the process goes ahead of other programs: in lockstep a busy PC slows both games. Swap Force
// at 30 FPS beside 16 busy processes: 27-29 FPS and p95 54-78 ms at normal priority, 30 FPS and p95 34 ms above it.
// Desktop Windows: above normal priority; elsewhere nothing (macOS and Linux need administrator rights to raise it).
void PlatformSetProcessAhead(bool ahead);

// Frequency of the counter the translated mftb instruction reads (__rdtsc in ppc_context.h).
uint64_t PlatformTimeBaseFrequency();
// That counter, raw: the guest reads it through ppc_mftb (paused time taken out).
uint64_t PlatformReadTimeBase();

// The process ends here: no atexit handler, no static destructor and, on Windows, none of the DLLs' own shutdown code. That
// code runs once the other threads are killed, and a graphics driver then waits for one of them for ever.
[[noreturn]] void PlatformExitProcess(int code);

// Read-only file for positional reads, safe to use from several threads at once. -1 is never a valid file.
using PlatformFile = intptr_t;
constexpr PlatformFile InvalidPlatformFile = -1;

// Before a system call reads or writes guest memory: a page the guest never touched may only be reserved (Windows short
// of memory, PlatformReserveMemory), and the call fails there instead of faulting. Nothing to do elsewhere.
void PlatformCommitMemory(const void* address, size_t size);

// `path` is UTF-8.
PlatformFile PlatformOpenFile(const char* path);
// Bytes read (0 at end of file), -1 on error.
int64_t PlatformReadFile(PlatformFile file, void* buffer, uint32_t size, uint64_t offset);
// The calling thread's last system error (errno, GetLastError), right after a failed call, for the log.
int PlatformLastError();
void PlatformCloseFile(PlatformFile file);
