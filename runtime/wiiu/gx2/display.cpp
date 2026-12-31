#include "gpu/draw.h"
#include "gpu/frame_stats.h"
#include "gpu/pica.h"
#include "gpu/present_rect.h"
#include "host/display.h"
#include "host/pause.h"
#include "host/second_screen.h"
#include "platform/platform.h"
#include "wiiu/guest.h"
#include "wiiu/gx2/flip_queue.h"
#include "wiiu/gx2/gx2.h"
#include "wiiu/gx2/same_picture.h"
#include "wiiu/gx2/state.h"
#include "wiiu/input/input.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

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

        std::atomic<uint32_t> g_windowWidth = 0, g_windowHeight = 0; // WindowSize's
        std::mutex g_padMutex;
        secondscreen::Rect g_padRect{}; // the GamePad's picture beside the television's; no width: it is not there

        void Paste(gpu::Texture* source, gpu::Texture* target, const secondscreen::Rect& rect)
        {
            // [video] aspect=fill: the picture's sides are past the window's.
            const int32_t left = std::max(rect.x, 0), top = std::max(rect.y, 0),
                          right = std::min(rect.x + int32_t(rect.width), int32_t(gpu::Desc(target).width)),
                          bottom = std::min(rect.y + int32_t(rect.height), int32_t(gpu::Desc(target).height));
            const float width = float(std::max(rect.width, 1u)), height = float(std::max(rect.height, 1u));
            gpu::PicaCopy({ .source = source,
                .target = target,
                .area = plume::RenderRect(left, top, right, bottom),
                .corner = { float(left - rect.x) / width, float(top - rect.y) / height },
                .across = { float(right - left) / width, 0 },
                .down = { 0, float(bottom - top) / height },
                .opaque = true });
        }

        // Asked every frame of the corner view: false at once for one target on both screens.
        bool ShowsAnother(gpu::Texture* tv, gpu::Texture* pad)
        {
            if (tv == nullptr || pad == nullptr || tv == pad)
                return false;
            static SamePicture picture;
            static std::vector<uint32_t> pixels;
            static gpu::Texture* pair = gpu::CreateTexture({ .width = SamePicture::Width * 2,
                .height = SamePicture::Height,
                .format = gpu::Format::R8G8B8A8_UNORM,
                .usage = gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled });
            if (gpu::CollectReadback(pixels))
                picture.Read(pixels);
            constexpr uint32_t Side = SamePicture::Width;
            Paste(tv, pair, { 0, 0, Side, SamePicture::Height });
            Paste(pad, pair, { int32_t(Side), 0, Side, SamePicture::Height });
            gpu::RequestReadback(
                pair, 1,
                [](const uint32_t* from, uint32_t width, uint32_t height, std::vector<uint32_t>& out) {
                    out.assign(from, from + size_t(width) * height);
                },
                true);
            return !picture.Same();
        }

        // The game's thread presents at its swaps, the main one while the game is paused: both can for a moment when it
        // resumes. One at a time prepares a picture; g_presenting counts the pictures taken out and not yet presented.
        std::mutex g_screensMutex;
        std::atomic<uint32_t> g_presenting = 0;

        // The two screens in one picture of the window's size.
        gpu::Texture* Compose(gpu::Texture* tv, gpu::Texture* pad, const secondscreen::Options& options)
        {
            static gpu::Texture* image = nullptr;
            static uint32_t width = 0, height = 0;
            // Not while the other thread presents the old one: a later frame does. Once presented it is safe, as
            // DestroyTexture queues behind that present.
            if (image == nullptr || ((width != g_windowWidth || height != g_windowHeight) && g_presenting == 0))
            {
                gpu::DestroyTexture(image);
                width = g_windowWidth;
                height = g_windowHeight;
                image = gpu::CreateTexture({ .width = width,
                    .height = height,
                    .format = gpu::Format::R8G8B8A8_UNORM,
                    .usage = gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled });
            }
            const secondscreen::Placement at =
                secondscreen::Place(width, height, g_aspect, Wide, options, gpu::g_settings.fill);
            static constexpr float Black[4] = { 0, 0, 0, 1 };
            gpu::ClearColor(image, Black);
            const bool swapped = options.view == secondscreen::View::Swapped;
            if (swapped)
                Paste(pad, image, at.second);
            if (tv != nullptr)
                Paste(tv, image, at.first);
            if (!swapped)
                Paste(pad, image, at.second);
            {
                std::lock_guard lock(g_padMutex);
                g_padRect = at.second;
            }
            gpu::g_settings.displayAspect = 0; // the window's shape already
            return image;
        }

        // What both screens show now, as the player wants it (host/second_screen.h), or nullptr. Under g_screensMutex.
        gpu::Texture* PrepareScreens()
        {
            gpu::Texture *image, *pad;
            {
                const auto lock = Lock();
                image = ShownImage();
                pad = g_drcEnabled ? ImageOf(g_drcImage) : nullptr;
            }
            if (gpu::Texture* picture = secondscreen::Picture())
            {
                if (gpu::Texture* shown = pad != nullptr ? pad : image)
                    Paste(shown, picture, secondscreen::Fit(gpu::Desc(picture).width, gpu::Desc(picture).height, Wide));
                secondscreen::Drawn();
            }
            const secondscreen::Options options = secondscreen::Current();
            if ((options.view == secondscreen::View::Inset || options.view == secondscreen::View::Swapped) &&
                g_windowWidth != 0 && ShowsAnother(image, pad))
                return Compose(image, pad, options);
            std::lock_guard lock(g_padMutex);
            g_padRect = {};
            return image;
        }

        // The present is out of every lock: it waits while the GPU is a frame behind. `wait` is false on the main thread:
        // the other one may need it to go on, so it leaves the frame to that one.
        void PresentScreens(bool wait)
        {
            gpu::Texture* image;
            {
                std::unique_lock lock(g_screensMutex, std::defer_lock);
                if (wait)
                    lock.lock();
                else if (!lock.try_lock())
                    return;
                image = PrepareScreens();
                g_presenting++;
            }
            gpu::Present(image);
            g_presenting--;
            SnapshotPresentedFrame();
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
        g_windowWidth = width;
        g_windowHeight = height;
        // Where a touch on the GamePad's screen comes from: its picture, else the television's where a game's menu takes
        // the touches there.
        secondscreen::Rect pad;
        {
            std::lock_guard lock(g_padMutex);
            pad = g_padRect;
        }
        if (pad.width == 0 && (g_drcShown || input::MenuTakesTouches()))
            pad = gpu::presentrect::Fit(854, 480, width, height, false);
        input::SetTouchRect(float(pad.x), float(pad.y), float(pad.width), float(pad.height));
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
    PresentScreens(false);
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
    {
        const auto lock = Lock();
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
    PresentScreens(true);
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
