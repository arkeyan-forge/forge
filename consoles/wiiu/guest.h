#pragma once

// What every module of the Wii U host shares: how a console library's function is answered and how a game function is
// replaced. Both are bound by name: the link step (loader/) writes the glue between these names and the addresses of
// the game's executable, so the same host objects serve every version of a game.
#include "ppc_config.h"
#include "ppc_context.h"
#include "memory.h"
#include <initializer_list>
#include <cstdint>
#include <string>

// Answers the import `name` of a console library (coreinit, gx2, ...); C++ names in their mangled form.
//     WIIU_EXPORT(OSGetCoreId) { wiiu::Return(ctx, wiiu::CurrentCore()); }
#define WIIU_EXPORT(name) extern "C" void wiiu_export_##name(PPCContext& __restrict ctx, uint8_t* base)

// Replaces the game's own function `name` (its symbol). The original stays callable: declare it with WIIU_ORIGINAL(name)
// then call WIIU_CALL_ORIGINAL(name). The name must be listed in games/*/<id>/hooks.txt.
#define WIIU_HOOK(name) extern "C" void wiiu_hook_##name(PPCContext& __restrict ctx, uint8_t* base)
#define WIIU_ORIGINAL(name) extern "C" void wiiu_original_##name(PPCContext& __restrict ctx, uint8_t* base)
#define WIIU_CALL_ORIGINAL(name) wiiu_original_##name(ctx, base)

namespace wiiu
{
    // The console's address space, as the host lays it out.
    constexpr uint32_t CodeBase = 0x02000000;
    constexpr uint32_t DataBase = 0x10000000;
    constexpr uint32_t Mem2End = 0x50000000;      // the application's 1 GB: the image's data, then the default heap
    constexpr uint32_t FunctionTable = 0x60000000; // the translated code's lookup table (never the guest's)
    constexpr uint32_t HostBase = 0x70000000;     // GuestMemory::SystemAlloc: objects the host makes for the guest
    constexpr uint32_t ForegroundBase = 0xE0000000, ForegroundSize = 0x02800000;
    constexpr uint32_t Mem1Base = 0xF4000000, Mem1Size = 0x02000000;
    constexpr uint32_t LockedCacheBase = 0xF8000000;

    constexpr uint64_t BusClock = 248625000;
    constexpr uint64_t TimeBaseClock = BusClock / 4; // OSGetTime's unit
    constexpr uint64_t CoreClock = 1243125000;

    // The arguments: r3-r10, then the stack at r1+8. A 64-bit one takes an odd-numbered register and the next, high first.
    inline uint32_t Arg(const PPCContext& ctx, const uint8_t* base, uint32_t index)
    {
        switch (index)
        {
        case 0: return ctx.r3.u32;
        case 1: return ctx.r4.u32;
        case 2: return ctx.r5.u32;
        case 3: return ctx.r6.u32;
        case 4: return ctx.r7.u32;
        case 5: return ctx.r8.u32;
        case 6: return ctx.r9.u32;
        case 7: return ctx.r10.u32;
        default: return __builtin_bswap32(*reinterpret_cast<const uint32_t*>(base + ctx.r1.u32 + 8 + (index - 8) * 4));
        }
    }
    inline uint64_t Arg64(const PPCContext& ctx, const uint8_t* base, uint32_t index)
    {
        return uint64_t(Arg(ctx, base, index)) << 32 | Arg(ctx, base, index + 1);
    }
    inline void Return(PPCContext& ctx, uint32_t value) { ctx.r3.u64 = value; }
    inline void Return64(PPCContext& ctx, uint64_t value)
    {
        ctx.r3.u64 = uint32_t(value >> 32);
        ctx.r4.u64 = uint32_t(value);
    }

    // --- loader/ ----------------------------------------------------------------------------------------------------
    // A guest address that calls `function` (OSDynLoad_FindExport, callbacks the host hands to the guest); one per function.
    uint32_t GuestAddressOf(PPCFunc* function);
    // The library function with this name, nullptr when the host does not answer it.
    PPCFunc* FindExport(const char* name);
    // The guest address of the game's symbol (function or data) listed in games/*/<id>/hooks.txt, 0 when it has none.
    uint32_t SymbolAddress(const char* name);
    // The guest address of a library's data import (__atexit_cleanup, _iob, MEMAllocFromDefaultHeapEx...), 0 when unused.
    uint32_t DataImportAddress(const char* name);
    // What the executable asks of the system: where its data ends (the default heap may start there, page aligned), the
    // first thread's stack size, and the small-data bases every thread starts with (r13, r2).
    struct ImageInfo
    {
        uint32_t dataEnd, stackSize, smallData, smallData2;
    };
    const ImageInfo& Image();
    // "name+0x1C" of the game's function at a guest address, for a report ("0x..." when there is none). Slow.
    std::string FunctionName(uint32_t address);

    // --- coreinit/ --------------------------------------------------------------------------------------------------
    uint32_t CurrentCore();      // 0-2
    uint32_t CurrentThread();    // the guest's OSThread*
    // Calls a guest function on the calling guest thread, r3... = `arguments`; returns r3. The caller's context is kept.
    uint32_t CallGuest(PPCContext& ctx, uint8_t* base, uint32_t function, std::initializer_list<uint32_t> arguments);
    // A host thread that may run guest code (the sound's frame, asynchronous files' answers, vertical blanks): a guest
    // thread of its own on `core`, never ended. `body` runs on it.
    void StartGuestThread(
        const char* name, uint32_t core, uint32_t priority, void (*body)(PPCContext& ctx, uint8_t* base));
    uint64_t Now(); // OSGetTime's value, 64-bit, in TimeBaseClock

    // --- main.cpp ---------------------------------------------------------------------------------------------------
    [[noreturn]] void StopGame(int code);
}
