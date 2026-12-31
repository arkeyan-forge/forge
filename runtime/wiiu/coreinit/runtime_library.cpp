// What the Green Hills C library in the game asks of coreinit (locks, errno, the standard streams, exit), and the calls
// with little behind them on a PC: messages, caches, plain copies, dynamic modules, the HOME button.
#include "wiiu/coreinit/coreinit.h"
#include "wiiu/coreinit/thread.h"
#include "kernel/guest_format.h"
#include <cstdio>
#include <mutex>
#include <vector>

// The game reaches these through pointers alone: no function import names them.
WIIU_EXPORT(MEMAllocFromDefaultHeap);
WIIU_EXPORT(MEMAllocFromDefaultHeapEx);
WIIU_EXPORT(MEMFreeToDefaultHeap);

namespace wiiu::coreinit
{
    namespace
    {
        constexpr uint32_t MutexSize = 0x2C;
        constexpr uint32_t OpenMax = 100, FileSize = 0x10, FileFlags = 0x0C; // FILE: next, base, left, flags
        constexpr uint32_t FlagWrite = 2, FlagRead = 4, DescriptorShift = 18;

        uint32_t g_libraryMutex = 0;
        uint32_t g_files = 0; // _iob
        uint32_t g_fileLocks = 0; // OpenMax mutexes, 0 until __ghs_flock_create

        std::mutex g_mutexesLock;
        std::vector<uint32_t> g_freeMutexes;

        uint32_t NewMutex()
        {
            uint32_t mutex = 0;
            {
                std::lock_guard lock(g_mutexesLock);
                if (!g_freeMutexes.empty())
                {
                    mutex = g_freeMutexes.back();
                    g_freeMutexes.pop_back();
                }
            }
            if (mutex == 0)
                mutex = g_memory.SystemAlloc(MutexSize);
            InitMutex(mutex);
            return mutex;
        }

        void DeleteMutex(uint32_t pointer)
        {
            const uint32_t mutex = g_memory.Read<uint32_t>(pointer);
            if (mutex == 0)
                return;
            g_memory.Write<uint32_t>(pointer, 0);
            std::lock_guard lock(g_mutexesLock);
            g_freeMutexes.push_back(mutex);
        }

        void SetData(const char* name, uint32_t value)
        {
            if (const uint32_t address = DataImportAddress(name))
                g_memory.Write<uint32_t>(address, value);
        }

        // The integer arguments of `format` that take a register pair, in order.
        std::vector<bool> LongArguments(const char* format)
        {
            std::vector<bool> arguments;
            for (const char* p = format; *p != '\0'; p++)
            {
                if (*p != '%')
                    continue;
                bool isLong = false;
                for (p++; *p != '\0' && strchr("-+ #0123456789.*hlLzt", *p) != nullptr; p++)
                {
                    if (*p == '*')
                        arguments.push_back(false);
                    isLong = isLong || (p[0] == 'l' && p[1] == 'l');
                }
                if (*p == '\0')
                    break;
                if (strchr("diuoxXcCsSpn", *p) != nullptr)
                    arguments.push_back(isLong);
            }
            return arguments;
        }

        // NOLINTNEXTLINE(bugprone-unused-return-value)
        void Print(const std::string& text) { fwrite(text.data(), 1, text.size(), stderr); }
    } // namespace

    std::string FormatMessage(PPCContext& ctx, uint8_t* base, uint32_t first)
    {
        const uint32_t address = Arg(ctx, base, first);
        if (address == 0)
            return {};
        const char* format = reinterpret_cast<const char*>(base + address);
        const std::vector<bool> isLong = LongArguments(format);
        const PPCRegister* const reals[] = { &ctx.f1, &ctx.f2, &ctx.f3, &ctx.f4, &ctx.f5, &ctx.f6, &ctx.f7, &ctx.f8 };
        uint32_t word = first + 1, real = 0;
        size_t integer = 0;
        const auto pair = [&] {
            word += word & 1; // r3 is argument 0: a pair starts at an even one, on the stack too
            word += 2;
            return Arg64(ctx, base, word - 2);
        };
        return FormatGuest(format, [&](bool floating) -> uint64_t {
            if (floating)
                return real < std::size(reals) ? reals[real++]->u64 : pair();
            const size_t index = integer++;
            return index < isLong.size() && isLong[index] ? pair() : Arg(ctx, base, word++);
        });
    }

    void InitRuntimeLibrary()
    {
        g_libraryMutex = NewMutex();
        g_fileLocks = g_memory.SystemAlloc(OpenMax * 4);
        g_files = DataImportAddress("_iob");
        if (g_files != 0)
        {
            const uint32_t flags[] = { FlagRead, FlagWrite, FlagWrite }; // stdin, stdout, stderr
            for (uint32_t i = 0; i < std::size(flags); i++)
            {
                g_memory.Write<uint32_t>(g_files + i * FileSize + FileFlags, i << DescriptorShift | flags[i]);
                g_memory.Write<uint32_t>(g_fileLocks + i * 4, NewMutex());
            }
        }
        if (const uint32_t openMax = DataImportAddress("__gh_FOPEN_MAX"))
            g_memory.Write<uint16_t>(openMax, OpenMax);
        SetData("environ", g_memory.SystemAlloc(4)); // no variable
        SetData("MEMAllocFromDefaultHeap", GuestAddressOf(wiiu_export_MEMAllocFromDefaultHeap));
        SetData("MEMAllocFromDefaultHeapEx", GuestAddressOf(wiiu_export_MEMAllocFromDefaultHeapEx));
        SetData("MEMFreeToDefaultHeap", GuestAddressOf(wiiu_export_MEMFreeToDefaultHeap));
        // __atexit_cleanup, __stdio_cleanup, __cpp_exception_*_ptr: the game's library writes them.
    }

    void Init()
    {
        InitHeaps();
        InitRuntimeLibrary();
    }
} // namespace wiiu::coreinit

namespace wiiu
{
    using namespace coreinit;

    // --- the C library's locks ----------------------------------------------------------------------------------
    WIIU_EXPORT(__ghsLock) { LockMutex(g_libraryMutex); }
    WIIU_EXPORT(__ghsUnlock) { UnlockMutex(g_libraryMutex); }

    // Each gets the address of the variable that names the mutex.
    WIIU_EXPORT(__ghs_mtx_init) { g_memory.Write<uint32_t>(ctx.r3.u32, NewMutex()); }
    WIIU_EXPORT(__ghs_mtx_dst) { DeleteMutex(ctx.r3.u32); }
    WIIU_EXPORT(__ghs_mtx_lock) { LockMutex(g_memory.Read<uint32_t>(ctx.r3.u32)); }
    WIIU_EXPORT(__ghs_mtx_unlock) { UnlockMutex(g_memory.Read<uint32_t>(ctx.r3.u32)); }

    WIIU_EXPORT(__ghs_flock_ptr)
    {
        const uint32_t index = (ctx.r3.u32 - g_files) / FileSize;
        Return(ctx, index < OpenMax ? g_fileLocks + index * 4 : 0);
    }
    WIIU_EXPORT(__ghs_flock_create) { g_memory.Write<uint32_t>(ctx.r3.u32, NewMutex()); }
    WIIU_EXPORT(__ghs_flock_destroy) { DeleteMutex(ctx.r3.u32); }
    WIIU_EXPORT(__ghs_flock_file) { LockMutex(ctx.r3.u32); } // the mutex itself
    WIIU_EXPORT(__ghs_funlock_file) { UnlockMutex(ctx.r3.u32); }

    WIIU_EXPORT(_Exit) { StopGame(ctx.r3.s32); }
    WIIU_EXPORT(exit)
    {
        const int code = ctx.r3.s32;
        for (const char* name : { "__atexit_cleanup", "__stdio_cleanup" })
            if (const uint32_t address = DataImportAddress(name))
                if (const uint32_t function = g_memory.Read<uint32_t>(address))
                    CallGuest(ctx, base, function, {});
        StopGame(code);
    }

    // --- messages -----------------------------------------------------------------------------------------------
    WIIU_EXPORT(OSReport) { Print(FormatMessage(ctx, base, 0)); }
    WIIU_EXPORT(COSWarn) { Print("[wiiu] warning: " + FormatMessage(ctx, base, 1)); } // after the module's number
    // NOLINTNEXTLINE(bugprone-unused-return-value)
    WIIU_EXPORT(OSConsoleWrite) { fwrite(base + ctx.r3.u32, 1, ctx.r4.u32, stderr); }
    // OSPanic(file, line, format, ...)
    WIIU_EXPORT(OSPanic)
    {
        const std::string text = FormatMessage(ctx, base, 2);
        fprintf(stderr, "[wiiu] panic at %s:%u: %s\n",
            ctx.r3.u32 != 0 ? reinterpret_cast<const char*>(base + ctx.r3.u32) : "?", ctx.r4.u32, text.c_str());
        PrintCurrentThread("[wiiu]");
        StopGame(1);
    }
    WIIU_EXPORT(OSSetExceptionCallback) { Return(ctx, 0); } // the host reports its own faults
    WIIU_EXPORT(OSIsDebuggerPresent) { Return(ctx, 0); }
    WIIU_EXPORT(OSIsDebuggerInitialized) { Return(ctx, 0); }

    // --- memory -------------------------------------------------------------------------------------------------
    WIIU_EXPORT(memcpy) { memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); } // r3 stays the result
    WIIU_EXPORT(memmove) { memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); }
    WIIU_EXPORT(memset) { memset(base + ctx.r3.u32, int(ctx.r4.u32 & 0xFF), ctx.r5.u32); }
    WIIU_EXPORT(OSBlockMove) { memmove(base + ctx.r3.u32, base + ctx.r4.u32, ctx.r5.u32); }
    WIIU_EXPORT(OSBlockSet) { memset(base + ctx.r3.u32, int(ctx.r4.u32 & 0xFF), ctx.r5.u32); }
    // Whole cache lines, as dcbz.
    WIIU_EXPORT(DCZeroRange)
    {
        const uint32_t first = ctx.r3.u32 & ~31u, last = (ctx.r3.u32 + ctx.r4.u32 + 31) & ~31u;
        if (ctx.r4.u32 != 0)
            memset(base + first, 0, last - first);
    }
    WIIU_EXPORT(DCFlushRange) {}
    WIIU_EXPORT(DCFlushRangeNoSync) {}

    // --- dynamic modules: the game asks for the system's keyboard and error viewer only, which the host has not -----
    WIIU_EXPORT(OSDynLoad_SetAllocator) { Return(ctx, 0); }
    WIIU_EXPORT(OSDynLoad_Acquire)
    {
        const char* name = reinterpret_cast<const char*>(base + ctx.r3.u32);
        fprintf(stderr, "[wiiu] OSDynLoad_Acquire(\"%s\"): refused\n", name);
        g_memory.Write<uint32_t>(ctx.r4.u32, 0);
        Return(ctx, 0xBAD10017); // not found
    }
    // OSDynLoad_FindExport(module, is data, name, void** address)
    WIIU_EXPORT(OSDynLoad_FindExport)
    {
        const char* name = reinterpret_cast<const char*>(base + ctx.r5.u32);
        PPCFunc* function = ctx.r4.u32 == 0 ? FindExport(name) : nullptr;
        const uint32_t address = function != nullptr ? GuestAddressOf(function) : DataImportAddress(name);
        if (address == 0)
            fprintf(stderr, "[wiiu] OSDynLoad_FindExport(\"%s\"): not found\n", name);
        g_memory.Write<uint32_t>(ctx.r6.u32, address);
        Return(ctx, address != 0 ? 0 : 0xBAD10017);
    }
    WIIU_EXPORT(OSDynLoad_Release) {}

    // --- the HOME menu and the switch to another program: a PC has neither ----------------------------------------
    WIIU_EXPORT(OSEnableHomeButtonMenu) { Return(ctx, 1); }
    WIIU_EXPORT(OSIsHomeButtonMenuEnabled) { Return(ctx, 0); }
    WIIU_EXPORT(OSEnableForegroundExit) {}
    WIIU_EXPORT(OSBlockThreadsOnExit) {}
    WIIU_EXPORT(OSSavesDone_ReadyToRelease) {}
}
