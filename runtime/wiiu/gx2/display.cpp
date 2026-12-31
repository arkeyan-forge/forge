#include "gpu/frame_stats.h"
#include "gpu/present_rect.h"
#include "host/display.h"
#include "host/pause.h"
#include "platform/platform.h"
#include "wiiu/guest.h"
#include "wiiu/gx2/flip_queue.h"
#include "wiiu/gx2/gx2.h"
#include "wiiu/gx2/state.h"
#include "wiiu/input/input.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>

WIIU_EXPORT(OSSleepTicks);
WIIU_EXPORT(GX2WaitForVsync);

namespace wiiu::gx2
{
    namespace
    {
        std::mutex g_flipMutex;
        FlipQueue g_flips(TimeBaseClock);

        enum : uint32_t
        {
            ScanTv = 1,
            ScanDrc = 4,
        };
        uint32_t g_tvImage = 0, g_drcImage = 0; // TargetView numbers, under Lock()
        bool g_tvEnabled = true, g_drcEnabled = true;
        std::atomic<uint64_t> g_frames = 0;
        std::atomic<bool> g_heldAtSwap = false; // paused with a whole frame drawn
        std::atomic<uint64_t> g_submitted = 0; // the last time stamp: commands run at the call, so it is retired too

        gpu::Texture* ImageOf(uint32_t number)
        {
            HostTarget* target = TargetAtRest(number);
            return target != nullptr && !target->depth ? target->texture : nullptr;
        }

        constexpr float Wide = 16.0f / 9.0f, WidestAspect = 32.0f / 9.0f;
        std::atomic<float> g_aspect = Wide;
        std::atomic<bool> g_drcAlone = false; // PlayOnGamePad
        std::atomic<bool> g_drcShown = false; // the window shows the GamePad's picture

        // The television's picture, or the GamePad's while the game plays on the GamePad alone.
        gpu::Texture* ShownImage()
        {
            g_drcShown = (g_drcAlone || !g_tvEnabled) && g_drcEnabled && g_drcImage != 0;
            const float aspect = g_aspect;
            gpu::g_settings.displayAspect = g_drcShown || aspect == Wide ? 0.0f : aspect;
            return ImageOf(g_drcShown ? g_drcImage : g_tvImage);
        }

        void Submitted() { g_submitted = Now(); }

        // GX2SetEventCallback for the television's vertical blank, the only event the host has.
        constexpr uint32_t EventVsync = 2;
        std::atomic<uint32_t> g_vsyncFunction = 0, g_vsyncContext = 0;

        void TellVsyncs(PPCContext& ctx, uint8_t* base)
        {
            uint64_t told = 0;
            for (;;)
            {
                wiiu_export_GX2WaitForVsync(ctx, base);
                uint64_t blank;
                {
                    std::lock_guard lock(g_flipMutex);
                    blank = g_flips.Blank(Now());
                }
                const uint32_t function = g_vsyncFunction;
                if (function != 0 && std::exchange(told, blank) != blank)
                    CallGuest(ctx, base, function, { EventVsync, g_vsyncContext });
            }
        }
    }

    void ScanOut(uint32_t number, uint32_t target)
    {
        if (target == ScanTv)
            g_tvImage = number;
        else if (target == ScanDrc)
            g_drcImage = number;
    }

    uint64_t FramesSwapped() { return g_frames; }

    size_t HostTextures()
    {
        const auto lock = Lock();
        const surface::CacheStats stats = surface::Stats();
        return stats.textures + stats.targets;
    }

    gpu::Texture* DrcImage()
    {
        const auto lock = Lock();
        return g_drcEnabled ? ImageOf(g_drcImage) : nullptr;
    }

    void PlayOnGamePad(bool alone) { g_drcAlone = alone; }

    float PictureAspect() { return g_drcShown ? Wide : g_aspect.load(); }

    void WindowSize(uint32_t width, uint32_t height, bool wide, uint64_t nowMs)
    {
        if (width == 0 || height == 0) // minimised
            return;
        // A size held for a moment: a drag sends many.
        constexpr uint64_t SettleMs = 300;
        static uint32_t seenWidth = 0, seenHeight = 0;
        static uint64_t since = 0;
        if (width != seenWidth || height != seenHeight)
        {
            since = seenWidth == 0 ? 0 : nowMs; // the first size counts at once
            seenWidth = width;
            seenHeight = height;
        }
        if (nowMs - since >= SettleMs || since == 0)
        {
            // Within 1 % of 16:9 (a window with a title bar) is 16:9.
            const float aspect = float(width) / float(height);
            g_aspect = wide && aspect > Wide * 1.01f ? std::min(aspect, WidestAspect) : Wide;
        }
        // Where a touch on the GamePad's screen comes from.
        const gpu::presentrect::Rect drc = gpu::presentrect::Fit(854, 480, width, height, false);
        const bool shown = g_drcShown || input::MenuTakesTouches();
        input::SetTouchRect(float(drc.x), float(drc.y), shown ? float(drc.width) : 0.0f, float(drc.height));
    }

    void SetFrameRate(uint32_t fps)
    {
        std::lock_guard lock(g_flipMutex);
        g_flips.SetFrameRate(fps);
        gpu::g_settings.fpsLimit = fps; // the window's own pace
    }
}

using namespace wiiu;
using namespace wiiu::gx2;

void PresentPausedGameFrame()
{
    // The game first finishes the frame it draws, or its picture is half made; a tenth of a second at most, as it may be
    // waiting on its clock, which stands still.
    static uint32_t waited = 0;
    if (!g_heldAtSwap && waited < 20)
    {
        waited++;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return;
    }
    if (g_heldAtSwap)
        waited = 0;
    gpu::Texture* image;
    {
        const auto lock = Lock();
        image = ShownImage();
    }
    gpu::Present(image);
    SnapshotPresentedFrame();
}

WIIU_EXPORT(GX2SwapScanBuffers)
{
    // Paused by the host: the main thread shows the last frame again (PresentPausedGameFrame).
    while (hostpause::Paused())
    {
        g_heldAtSwap = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    g_heldAtSwap = false;
    // The debug screen's "game thread": the one that swaps.
    static thread_local bool registered = false;
    if (!std::exchange(registered, true))
        gpu::framestats::RegisterThread(gpu::framestats::Thread::Game, PlatformThreadCpuClock());
    gpu::Texture* image;
    {
        const auto lock = Lock();
        image = ShownImage();
        // The console has no resolves: its targets are memory a texture reads.
        gpu::framestats::GuestFrame(std::exchange(g_frameDraws, 0), 0);
        CaptureFrameDone(g_frames);
        surface::FrameDone();
        TargetsFrameDone();
        g_frames++;
    }
    {
        std::lock_guard lock(g_flipMutex);
        g_flips.Swap(Now());
    }
    SetGameRendering(true);
    // Out of the lock: it waits while the GPU is a frame behind.
    gpu::Present(image);
    SnapshotPresentedFrame();
    Submitted();
}

WIIU_EXPORT(GX2SetSwapInterval)
{
    std::lock_guard lock(g_flipMutex);
    g_flips.SetInterval(ctx.r3.u32);
}

WIIU_EXPORT(GX2GetSwapStatus)
{
    std::lock_guard lock(g_flipMutex);
    const uint64_t now = Now();
    g_flips.Update(now);
    const auto store = [&](uint32_t address, auto value) {
        if (address != 0)
            g_memory.Write(address, value);
    };
    store(ctx.r3.u32, g_flips.Swaps());
    store(ctx.r4.u32, g_flips.Flips());
    store(ctx.r5.u32, g_flips.LastFlipTime());
    store(ctx.r6.u32, g_flips.BlankTime(g_flips.Blank(now)));
}

WIIU_EXPORT(GX2WaitForVsync)
{
    uint64_t ticks;
    {
        std::lock_guard lock(g_flipMutex);
        ticks = g_flips.UntilNextBlank(Now());
    }
    ctx.r3.u64 = uint32_t(ticks >> 32);
    ctx.r4.u64 = uint32_t(ticks);
    wiiu_export_OSSleepTicks(ctx, base);
}

// (event, function(event, context), context)
WIIU_EXPORT(GX2SetEventCallback)
{
    if (ctx.r3.u32 != EventVsync)
    {
        fprintf(stderr, "[wiiu] gx2: no event %u on the host\n", ctx.r3.u32);
        return;
    }
    g_vsyncContext = ctx.r5.u32;
    g_vsyncFunction = ctx.r4.u32;
    static std::once_flag once;
    std::call_once(once, [] { StartGuestThread("vertical blank", CurrentCore(), 0, TellVsyncs); });
}

// --- Time stamps: the commands have run when the call returns. A present waits for the host's GPU instead. -----------

WIIU_EXPORT(GX2Flush) { Submitted(); }
WIIU_EXPORT(GX2DrawDone)
{
    Submitted();
    Return(ctx, 1);
}
WIIU_EXPORT(GX2GetLastSubmittedTimeStamp) { Return64(ctx, g_submitted); }
WIIU_EXPORT(GX2GetRetiredTimeStamp) { Return64(ctx, g_submitted); }
WIIU_EXPORT(GX2WaitTimeStamp) { Return(ctx, 1); }

// --- The outputs ----------------------------------------------------------------------------------------------------

WIIU_EXPORT(GX2GetSystemTVScanMode) { Return(ctx, 4); }    // 720p: the host's resolution scale does the rest
WIIU_EXPORT(GX2GetSystemTVAspectRatio) { Return(ctx, 1); } // 16:9
WIIU_EXPORT(GX2SetTVBuffer) {}
WIIU_EXPORT(GX2SetDRCBuffer) {}
WIIU_EXPORT(GX2SetTVScale) {}
WIIU_EXPORT(GX2SetDRCScale) {}
WIIU_EXPORT(GX2SetTVGamma)
{
    if (ctx.f1.f64 != 1.0)
        fprintf(stderr, "[wiiu] gx2: a television gamma of %g is ignored\n", ctx.f1.f64);
}
WIIU_EXPORT(GX2SetDRCGamma) {}
WIIU_EXPORT(GX2SetTVEnable)
{
    const auto lock = Lock();
    g_tvEnabled = ctx.r3.u32 != 0;
}
WIIU_EXPORT(GX2SetDRCEnable)
{
    const auto lock = Lock();
    g_drcEnabled = ctx.r3.u32 != 0;
}
