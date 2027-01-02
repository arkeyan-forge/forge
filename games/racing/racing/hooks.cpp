// SuperChargers Racing's hooks: the Wii host's answers (consoles/wii/os.h) bound to this game's SDK functions
// (addresses.h).
#include "game_hooks.h"
#include "ppc_recomp_shared.h"
#include "wii/gx_fifo.h"
#include "wii/memory_map.h"
#include "wii/module.h"
#include "wii/os.h"
#include <cstdio>
#if __has_include("ppc_module_link.h")
#include "ppc_module_link.h" // tools/rso_link.py's, beside the translation
#endif

PPC_FUNC(GAME_HOOK(OSReport)) { wii::os::Report(ctx, base); }
PPC_FUNC(GAME_HOOK(OSPanic)) { wii::os::Panic(ctx, base); }
PPC_FUNC(GAME_HOOK(OSFatal)) { wii::os::Fatal(ctx, base); }
PPC_FUNC(GAME_HOOK(OSDisableInterrupts)) { wii::os::DisableInterrupts(ctx); }
PPC_FUNC(GAME_HOOK(OSEnableInterrupts)) { wii::os::EnableInterrupts(ctx, base); }
PPC_FUNC(GAME_HOOK(OSRestoreInterrupts)) { wii::os::RestoreInterrupts(ctx, base); }
PPC_FUNC(GAME_HOOK(OSSaveContext)) { wii::os::SaveContext(ctx, base); }
PPC_FUNC(GAME_HOOK(OSLoadContext)) { wii::os::LoadContext(ctx, base); }
PPC_FUNC_IMPL(GAME_IMP(OSCreateThread));
PPC_FUNC(GAME_HOOK(OSCreateThread))
{
    wii::os::ThreadCreated(ctx);
    GAME_IMP(OSCreateThread)(ctx, base);
}

PPC_FUNC(GAME_HOOK(PPCMtdec)) { wii::os::SetDecrementer(ctx, base); }
PPC_FUNC(GAME_HOOK(PPCMfwpar)) { ctx.r3.u64 = wii::gx::GatherAddress; }
PPC_FUNC(GAME_HOOK(PPCMtwpar)) { wii::gx::GatherReset(); }
namespace
{
    // A psq_st through a pointer the translation could not follow: to the pipe when it points there.
    void StorePaired(uint8_t* base, uint32_t address, uint32_t gqr, bool single, double ps0, double ps1)
    {
        if ((address & ~0x1Fu) != (0xC0000000u | wii::gx::GatherAddress))
        {
            PPCStorePaired(base, address, gqr, single, ps0, ps1);
            return;
        }
        uint8_t quantized[8] = {};
        PPCStorePaired(quantized, 0, gqr, single, ps0, ps1);
        const uint32_t bytes = PPCQuantizedSize(gqr & 7) * (single ? 1 : 2);
        for (uint32_t i = 0; i < bytes; ++i)
            wii::gx::GatherWrite(base, quantized[i], 1);
    }
}

// psq_st f20,0(r3),0,0 then psq_st f21,0(r3),1,0: a position, three floats.
PPC_FUNC(GAME_HOOK(StorePos))
{
    StorePaired(base, ctx.r3.u32, ctx.gqr[0], false, ctx.f20.f64, ctx.ps1[20]);
    StorePaired(base, ctx.r3.u32, ctx.gqr[0], true, ctx.f21.f64, ctx.ps1[21]);
}
// CopyPos and CopyNorm load a vertex from r3 and store it the same way through r4.
PPC_FUNC(GAME_HOOK(CopyPos))
{
    PPCLoadPaired(base, ctx.r3.u32, ctx.gqr[0], false, ctx.f20.f64, ctx.ps1[20]);
    PPCLoadPaired(base, ctx.r3.u32 + 8, ctx.gqr[0], true, ctx.f21.f64, ctx.ps1[21]);
    StorePaired(base, ctx.r4.u32, ctx.gqr[0], false, ctx.f20.f64, ctx.ps1[20]);
    StorePaired(base, ctx.r4.u32, ctx.gqr[0], true, ctx.f21.f64, ctx.ps1[21]);
}
PPC_FUNC(GAME_HOOK(CopyNorm))
{
    PPCLoadPaired(base, ctx.r3.u32, ctx.gqr[7], false, ctx.f20.f64, ctx.ps1[20]);
    PPCLoadPaired(base, ctx.r3.u32 + 2, ctx.gqr[7], true, ctx.f21.f64, ctx.ps1[21]);
    StorePaired(base, ctx.r4.u32, ctx.gqr[7], false, ctx.f20.f64, ctx.ps1[20]);
    StorePaired(base, ctx.r4.u32, ctx.gqr[7], false, ctx.f21.f64, ctx.ps1[21]);
}
PPC_FUNC(GAME_HOOK(LCLoadBlocks)) { wii::LockedCacheDma(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, true); }
PPC_FUNC(GAME_HOOK(LCStoreBlocks)) { wii::LockedCacheDma(base, ctx.r4.u32, ctx.r3.u32, ctx.r5.u32, false); }
PPC_FUNC(GAME_HOOK(LCQueueLength)) { ctx.r3.u64 = 0; }
PPC_FUNC(GAME_HOOK(LCQueueWait)) {}
// The Home button opens nothing; Start keeps the game's own pause.
PPC_FUNC(GAME_HOOK(GEHomeMenu_Activate)) {}
// A PC has no strap: the screen goes from its first state to the one after it, its windows never shown.
PPC_EXTERN_FUNC(GAME_SetNextState);
PPC_FUNC(GAME_HOOK(StrapScreenFadeIn))
{
    ctx.r4.u64 = 3;
    ctx.r5.s64 = -1;
    GAME_SetNextState(ctx, base);
}
// psq_st f20,0(r3),0,7 then psq_st f21,0(r3),0,7: a normal, quantized by GQR7.
PPC_FUNC(GAME_HOOK(StoreNorm))
{
    StorePaired(base, ctx.r3.u32, ctx.gqr[7], false, ctx.f20.f64, ctx.ps1[20]);
    StorePaired(base, ctx.r3.u32, ctx.gqr[7], false, ctx.f21.f64, ctx.ps1[21]);
}
PPC_FUNC_IMPL(GAME_IMP(VIInit));
PPC_FUNC(GAME_HOOK(VIInit))
{
    GAME_IMP(VIInit)(ctx, base);
    wii::os::StartRetrace(base);
}
PPC_FUNC_IMPL(GAME_IMP(VIGetRetraceCount));
PPC_FUNC(GAME_HOOK(VIGetRetraceCount))
{
    wii::os::Poll(ctx, base);
    GAME_IMP(VIGetRetraceCount)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(VISetNextFrameBuffer));
PPC_FUNC(GAME_HOOK(VISetNextFrameBuffer))
{
    wii::os::FrameBuffer(ctx, base);
    GAME_IMP(VISetNextFrameBuffer)(ctx, base);
}

const wii::os::GameAddresses wii::os::g_game = { game::RunQueueBits, game::IdleContext, game::Reschedule,
    game::DecrementerHandler, game::RetraceHandler, game::ModuleArea, game::ModuleAreaSize };

// gamelogic.rso where its translation is for (consoles/wii/module.h): its file and its BSS from the host's area, its
// blocks never shrunk nor freed by the engine's heap, its link checked against the translation's.
namespace
{
    wii::module::Area g_moduleArea(game::ModuleArea, game::ModuleAreaSize);
    uint32_t g_moduleFile = 0, g_moduleFileSize = 0;
}

PPC_FUNC_IMPL(GAME_IMP(MMMemoryMgr_Alloc));
PPC_FUNC(GAME_HOOK(MMMemoryMgr_Alloc))
{
    const uint32_t from = uint32_t(ctx.lr), size = ctx.r4.u32;
    if (from != game::ModuleFileAllocated && from != game::ModuleBssAllocated)
    {
        GAME_IMP(MMMemoryMgr_Alloc)(ctx, base);
        return;
    }
    const uint32_t at = g_moduleArea.Place(size);
    if (from == game::ModuleFileAllocated)
    {
        g_moduleFile = at;
        g_moduleFileSize = size;
    }
    fprintf(stderr, "[rso] the module's %s: 0x%X bytes at 0x%08X\n", from == game::ModuleFileAllocated ? "file" : "BSS",
        size, at);
    ctx.r3.u64 = at;
}
PPC_FUNC_IMPL(GAME_IMP(MMMemoryMgr_Free));
PPC_FUNC(GAME_HOOK(MMMemoryMgr_Free))
{
    if (!g_moduleArea.Holds(ctx.r4.u32))
        GAME_IMP(MMMemoryMgr_Free)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(MMHeap_Realloc));
PPC_FUNC(GAME_HOOK(MMHeap_Realloc))
{
    if (!g_moduleArea.Holds(ctx.r3.u32)) // the module's block stays as it is (r3 back unchanged)
        GAME_IMP(MMHeap_Realloc)(ctx, base);
}
PPC_FUNC_IMPL(GAME_IMP(RSOLinkListFixed));
PPC_FUNC(GAME_HOOK(RSOLinkListFixed))
{
    const uint32_t module = ctx.r3.u32;
    GAME_IMP(RSOLinkListFixed)(ctx, base);
    if (module != g_moduleFile || module == 0)
        return;
#ifdef GAME_MODULE_LINK_HASH
    const uint32_t hash = wii::module::LinkedHash(base, module, g_moduleFileSize);
    if (hash != GAME_MODULE_LINK_HASH)
    {
        fprintf(stderr, "[rso] the module at 0x%08X is linked differently from its translation (0x%08X, not 0x%08X)\n",
            module, hash, GAME_MODULE_LINK_HASH);
        wii::StopBoot(1);
    }
    fprintf(stderr, "[rso] the module at 0x%08X is linked as its translation\n", module);
#else
    fprintf(stderr, "[rso] the module at 0x%08X: its link not checked (no ppc_module_link.h)\n", module);
#endif
}
PPC_FUNC(GAME_HOOK(EXIInit)) { wii::os::Skip(ctx, "EXIInit"); }
PPC_FUNC(GAME_HOOK(SIInit)) { wii::os::Skip(ctx, "SIInit"); }
PPC_FUNC(GAME_HOOK(__OSInitSram)) { wii::os::Skip(ctx, "__OSInitSram"); }
PPC_FUNC(GAME_HOOK(__OSInitAudioSystem)) { wii::os::Skip(ctx, "__OSInitAudioSystem"); }
// Started, for WPADInit to go on; as the stack's own start, only the first time: WPADInit then sets up its alarm, and a
// second WPADInit (Wwise's) must not set it again while it is queued.
PPC_FUNC(GAME_HOOK(WUDInit))
{
    static bool started = false;
    wii::os::Skip(ctx, "WUDInit", started ? 0 : 1);
    started = true;
}
PPC_FUNC(GAME_HOOK(WUDGetStatus)) { ctx.r3.u64 = 3; } // set up: the remotes' library ready, none connected
PPC_FUNC(GAME_HOOK(WPADProbe)) { wii::os::WpadProbe(ctx, base); }
PPC_FUNC(GAME_HOOK(KPADRead)) { wii::os::KpadRead(ctx, base); }
PPC_FUNC(GAME_HOOK(GXDrawDone)) { wii::os::Skip(ctx, "GXDrawDone"); }
PPC_FUNC(GAME_HOOK(GXWaitDrawDone)) { wii::os::Skip(ctx, "GXWaitDrawDone"); }
PPC_FUNC(GAME_HOOK(AIInit)) { wii::os::Skip(ctx, "AIInit"); }
PPC_FUNC(GAME_HOOK(AIRegisterDMACallback)) { wii::os::AiRegisterDmaCallback(ctx); }
PPC_FUNC_IMPL(GAME_IMP(AIInitDMA));
PPC_FUNC(GAME_HOOK(AIInitDMA))
{
    wii::os::AiInitDma(ctx);
    GAME_IMP(AIInitDMA)(ctx, base); // the interface's registers too, which AIGetDMAStartAddr reads
}
PPC_FUNC(GAME_HOOK(AIStartDMA)) { wii::os::AiStartDma(base); }
PPC_FUNC(GAME_HOOK(AIStopDMA)) { wii::os::AiStopDma(); }
PPC_FUNC(GAME_HOOK(AIGetDMABytesLeft)) { ctx.r3.u64 = 0; } // the host plays each buffer at its interrupt
PPC_FUNC(GAME_HOOK(DSPInit)) { wii::os::Skip(ctx, "DSPInit"); }
PPC_FUNC(GAME_HOOK(DSPAddTask)) { wii::os::DspAddTask(ctx, base); }
PPC_FUNC(GAME_HOOK(DSPSendMailToDSP)) { wii::os::DspSendMail(ctx, base); }
PPC_FUNC(GAME_HOOK(DSPCheckMailToDSP)) { ctx.r3.u64 = 0; } // the host takes each mail at once
PPC_FUNC(GAME_HOOK(DSPAssertTask)) { ctx.r3.u64 = 0; } // the host's task never keeps the DSP
PPC_FUNC_IMPL(GAME_IMP(GXSetDrawSync));
PPC_FUNC(GAME_HOOK(GXSetDrawSync))
{
    const uint16_t token = uint16_t(ctx.r3.u32);
    GAME_IMP(GXSetDrawSync)(ctx, base);
    wii::os::DrawSyncReached(base, token);
}
PPC_FUNC(GAME_HOOK(IOS_Open)) { wii::os::IosOpen(ctx, base, false); }
PPC_FUNC(GAME_HOOK(IOS_OpenAsync)) { wii::os::IosOpen(ctx, base, true); }
PPC_FUNC(GAME_HOOK(IOS_Close)) { wii::os::IosClose(ctx, base, false); }
PPC_FUNC(GAME_HOOK(IOS_CloseAsync)) { wii::os::IosClose(ctx, base, true); }
PPC_FUNC(GAME_HOOK(IOS_Read)) { wii::os::IosRead(ctx, base, false); }
PPC_FUNC(GAME_HOOK(IOS_ReadAsync)) { wii::os::IosRead(ctx, base, true); }
PPC_FUNC(GAME_HOOK(IOS_Write)) { wii::os::IosWrite(ctx, base, false); }
PPC_FUNC(GAME_HOOK(IOS_WriteAsync)) { wii::os::IosWrite(ctx, base, true); }
PPC_FUNC(GAME_HOOK(IOS_SeekAsync)) { wii::os::IosSeek(ctx, base, true); }
PPC_FUNC(GAME_HOOK(IOS_Ioctl)) { wii::os::IosIoctl(ctx, base, false); }
PPC_FUNC(GAME_HOOK(IOS_IoctlAsync)) { wii::os::IosIoctl(ctx, base, true); }
PPC_FUNC(GAME_HOOK(IOS_Ioctlv)) { wii::os::IosIoctlv(ctx, base, false); }
PPC_FUNC(GAME_HOOK(IOS_IoctlvAsync)) { wii::os::IosIoctlv(ctx, base, true); }
