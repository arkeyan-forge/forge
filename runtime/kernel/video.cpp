#include "netplay/clock.h"
#include "netplay/delivery.h"
#include "netplay/events.h"
#include "netplay/scheduler.h"
#include "kernel/video.h"
#include "host/pause.h"
#include "d3d/ultrawide.h"
#include "game.h"
#include "kernel/files.h"
#include "kernel/frame_limiter.h"
#include "host/settings.h"
#include "host/settings_fallback.h"
#include "host/toybox.h"
#include "memory.h"
#include "platform/platform.h"
#include "thread.h"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include "../host/env.h"

namespace
{
    constexpr uint32_t VBlankInterrupt = 0;
    constexpr uint32_t VBlankStatusRegister = 0x7FC86544; // D3D's handler only handles a vblank when bit 0 is set
    constexpr auto VBlankPeriod = std::chrono::microseconds(16667);

    std::mutex g_mutex;
    std::condition_variable g_wake;
    std::deque<std::pair<uint32_t, std::function<void()>>> g_pending;
    uint64_t g_graphicsGranted = 0;
    uint32_t g_callback;
    uint32_t g_callbackContext;

    // Vertical blanks since the interrupt thread started, and the one the last frame was shown at.
    std::condition_variable g_vblankSignal;
    bool g_vblanksRunning;
    uint64_t g_vblanks;
    uint64_t
        g_interruptsHandled; // interrupts (blanks and others) whose guest callback has returned (InterruptsHandled)
    uint64_t g_lastFlip;
    uint64_t g_lastFlipNs; // steady clock when the last frame's wait ended (its work starts there)

    uint32_t g_fpsLimit = 30;
    FrameLimiter g_limiter; // above 60 (and unlimited): the host paces the frames, the blanks stay 60 Hz
    constexpr uint64_t SpinNanoseconds = 1'500'000; // a sleep wakes up up to about a millisecond late

    bool FasterThanBlanks(uint32_t fps) { return fps == 0 || fps > 60; }

    uint64_t SteadyNs()
    {
        return uint64_t(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }

    // Engines step by measured time: holding the flip for two blanks gives a steady 30 FPS.
    FrameRateFallback g_halfRate;

    // ARKEYAN_VBLANK_LOG=1: every 600 vertical blanks, how late the interrupt thread delivered them and how long the guest's
    // interrupt callback took (median, p95, max), to tell the emulated blanks' jitter from the game's.
    struct VBlankLog
    {
        std::vector<float> late, callback;
        void Add(std::chrono::steady_clock::duration lateBy, std::chrono::steady_clock::duration took)
        {
            late.push_back(std::chrono::duration<float, std::milli>(lateBy).count());
            callback.push_back(std::chrono::duration<float, std::milli>(took).count());
            if (late.size() < 600)
                return;
            auto stats = [](std::vector<float>& v) {
                std::sort(v.begin(), v.end());
                return std::array<float, 3>{ v[v.size() / 2], v[v.size() * 95 / 100], v.back() };
            };
            auto l = stats(late), c = stats(callback);
            fprintf(stderr,
                "[vblank] late median %.2f p95 %.2f max %.2f ms; callback median %.2f p95 %.2f max %.2f ms\n", l[0],
                l[1], l[2], c[0], c[1], c[2]);
            late.clear();
            callback.clear();
        }
    };

    // One thread delivers every graphics interrupt, in order, like the console's interrupt context.
    void InterruptThread(PPCContext& ctx)
    {
        PlatformSetThreadTimingCritical(uint32_t(VBlankPeriod.count()));
        static const bool logVBlanks = arkeyanenv::Get("ARKEYAN_VBLANK_LOG") != nullptr;
        VBlankLog log;
        auto nextVBlank = std::chrono::steady_clock::now() + VBlankPeriod;
        const bool frameDelivery = netplay::FrameDelivery();
        const bool cooperative = netplay::Cooperative();
        if (frameDelivery && !cooperative)
            netplay::g_vblankDeliveries.Start();
        uint32_t ungranted = 0;
        while (true)
        {
            std::pair<uint32_t, std::function<void()>> interrupt;
            uint32_t callback, callbackContext;
            std::chrono::steady_clock::time_point due{};
            bool granted = false;
            if (cooperative)
            {
                struct Delivery
                {
                    std::pair<uint32_t, std::function<void()>>& interrupt;
                    uint32_t& callback;
                    uint32_t& context;
                    bool& granted;
                } delivery{ interrupt, callback, callbackContext, granted };
                netplay::GuestScheduler().Block([&delivery] {
                    std::lock_guard lock(g_mutex);
                    if (g_graphicsGranted != 0)
                    {
                        --g_graphicsGranted;
                        delivery.interrupt = std::move(g_pending.front());
                        g_pending.pop_front();
                    }
                    else if (netplay::g_vblankDeliveries.TryTake())
                    {
                        delivery.granted = true;
                        ++g_vblanks;
                        delivery.interrupt = { VBlankInterrupt,
                            [] { g_memory.Write<uint32_t>(VBlankStatusRegister, 1); } };
                    }
                    else
                        return false;
                    delivery.callback = g_callback;
                    delivery.context = g_callbackContext;
                    return true;
                });
            }
            else
            {
                std::unique_lock lock(g_mutex);
                if (g_wake.wait_until(lock, nextVBlank, [] { return !g_pending.empty(); }))
                {
                    interrupt = std::move(g_pending.front());
                    g_pending.pop_front();
                }
                else
                {
                    due = nextVBlank;
                    nextVBlank += VBlankPeriod;
                    if (hostpause::Paused())
                        continue;
                    // Netplay: a blank only when a frame granted one, so every frame holds the same blanks.
                    if (frameDelivery)
                    {
                        granted = netplay::g_vblankDeliveries.TryTake();
                        if (!granted && (netplay::g_flipping.load(std::memory_order_acquire) ||
                                            ++ungranted < netplay::VBlankFallbackTicks))
                            continue;
                        if (!granted)
                            netplay::NoteEvent("vblank", "fallback");
                        ungranted = 0;
                    }
                    g_vblanks++;
                    g_vblankSignal.notify_all();
                    interrupt = { VBlankInterrupt, [] { g_memory.Write<uint32_t>(VBlankStatusRegister, 1); } };
                }
                callback = g_callback;
                callbackContext = g_callbackContext;
            }

            if (interrupt.second)
                interrupt.second();
            if (callback == 0)
            {
                if (granted)
                    netplay::g_vblankDeliveries.Done();
                continue;
            }

            netplay::CountEvent(
                interrupt.first == VBlankInterrupt ? netplay::Counter::VBlank : netplay::Counter::GraphicsInterrupt);
            ctx.r3.u64 = interrupt.first;
            ctx.r4.u64 = callbackContext;
            auto called = std::chrono::steady_clock::now();
            CallGuest(ctx, callback);
            if (granted)
                netplay::g_vblankDeliveries.Done();
            {
                std::lock_guard lock(g_mutex);
                g_interruptsHandled++;
            }
            g_vblankSignal.notify_all();
            if (logVBlanks && due != std::chrono::steady_clock::time_point{})
                log.Add(called - due, std::chrono::steady_clock::now() - called);
        }
    }

    void WriteVideoMode(uint32_t mode)
    {
        memset(g_memory.Translate(mode), 0, 0x30);
        g_memory.Write<uint32_t>(mode + 0x00, 1280); // display width
        g_memory.Write<uint32_t>(mode + 0x04, 720); // display height
        g_memory.Write<uint32_t>(mode + 0x08, 0); // interlaced
        g_memory.Write<uint32_t>(mode + 0x0C, 1); // widescreen
        g_memory.Write<uint32_t>(mode + 0x10, 1); // high definition
        g_memory.Write<uint32_t>(mode + 0x14, std::bit_cast<uint32_t>(60.0f));
        g_memory.Write<uint32_t>(mode + 0x18, 1); // NTSC
        g_memory.Write<uint32_t>(mode + 0x1C, 0x8A);
        g_memory.Write<uint32_t>(mode + 0x20, 0x01);
    }
}

// ARKEYAN_CRASH_TEST=fault|abort|hang (test aid, docs/porting/debugging.md): after the 400th flip the guest's render thread
// faults on a null host pointer, aborts as the runtime's own fatal errors do, or stops for good, to check what the log
// says of it ("[crash]", "[stall]").
static void CrashTest()
{
    static const char* mode = arkeyanenv::Get("ARKEYAN_CRASH_TEST");
    static uint32_t flips;
    if (mode == nullptr || ++flips != 400)
        return;
    fprintf(stderr, "[crash-test] %s now\n", mode);
    if (std::string_view(mode) == "abort")
        abort();
    while (std::string_view(mode) == "hang")
        std::this_thread::sleep_for(std::chrono::hours(1));
    *static_cast<volatile int*>(nullptr) = 1;
}

// ARKEYAN_CLOCK_STEP=<guest address>: a float the title keeps its frame step in, in 60ths of a second (Lux's F, sub_827F6628): its
// sum over the flips against the wall time, logged every 5 s, says how many seconds of game pass in a second (1.00 is right).
static void ClockCheck()
{
    static const char* value = arkeyanenv::Get("ARKEYAN_CLOCK_STEP");
    if (value == nullptr)
        return;
    static const uint32_t address = uint32_t(strtoul(value, nullptr, 16));
    static double game = 0;
    static auto start = std::chrono::steady_clock::now();
    game += double(g_memory.Read<float>(address)) / 60.0;
    double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (wall >= 5.0)
    {
        fprintf(stderr, "[clock] %.3f s of game in %.3f s: %.3f s/s\n", game, wall, game / wall);
        game = 0;
        start = std::chrono::steady_clock::now();
    }
}

namespace
{
    // Online, every 10 s (ARKEYAN_PERF_LOG=0 turns it off): where the flip ("vblank wait" in [perf]) goes per frame, to
    // tell the session's frame (the wait for the other player's inputs, the checkpoint hash), the other guest contexts
    // and callbacks run while the frame waits, and the pacing sleep apart.
    struct CooperativeFlipSplit
    {
        enum Part : uint32_t
        {
            Input,
            OtherContexts,
            Pacing,
            Count
        };
        uint64_t ns[Count] = {}, frames = 0, windowStart = 0, last = 0;
        void Start() { last = SteadyNs(); }
        void Lap(Part part)
        {
            const uint64_t now = SteadyNs();
            ns[part] += now - last;
            last = now;
        }
        void Frame()
        {
            static const bool enabled =
                arkeyanenv::Get("ARKEYAN_PERF_LOG") == nullptr || atoi(arkeyanenv::Get("ARKEYAN_PERF_LOG")) != 0;
            frames++;
            if (windowStart == 0)
                windowStart = last;
            if (last - windowStart < 10'000'000'000ull)
                return;
            auto ms = [this](Part part) { return double(ns[part]) / 1e6 / double(frames); };
            if (enabled)
                fprintf(stderr,
                    "[perf] online flip per frame: inputs and checkpoints %.1f ms, other guest threads and callbacks "
                    "%.1f ms, pacing %.1f ms\n",
                    ms(Input), ms(OtherContexts), ms(Pacing));
            *this = {};
            windowStart = last = SteadyNs();
        }
    } g_cooperativeFlip;

    // Netplay: the frame grants its blanks and audio periods and returns once their guest callbacks ran, so every
    // frame of a replay holds the same ones. The blanks keep their wall-clock tick, which paces the frames.
    // The audio periods follow the blanks the frame is shown for (at least one), as the guest's time does (OnFrame).
    void FrameDeliveryFlip(uint32_t vblanks)
    {
        const uint32_t steps = std::max(vblanks, 1u);
        if (netplay::Cooperative())
        {
            std::lock_guard lock(g_mutex);
            g_graphicsGranted = g_vblanksRunning ? g_pending.size() : 0;
        }
        if (netplay::Cooperative())
        {
            netplay::DeliverFrame(steps, netplay::g_clock, netplay::GuestScheduler(), netplay::g_vblankDeliveries,
                netplay::g_audioDeliveries, [] {
                    std::lock_guard lock(g_mutex);
                    return g_graphicsGranted == 0;
                });
            g_cooperativeFlip.Lap(CooperativeFlipSplit::OtherContexts);
            // The frame keeps the baton while it waits: no other guest context runs at a wall-clock moment, so the
            // order stays the replay's.
            if (!FasterThanBlanks(g_fpsLimit))
            {
                static uint64_t due = 0;
                const uint64_t now = SteadyNs();
                due = netplay::FlipDue(due, now, vblanks, uint64_t(std::chrono::nanoseconds(VBlankPeriod).count()));
                FrameLimiter::WaitUntil(due, SpinNanoseconds, SteadyNs,
                    [](uint64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); });
            }
            g_cooperativeFlip.Lap(CooperativeFlipSplit::Pacing);
            g_cooperativeFlip.Frame();
            netplay::g_flipping.store(false, std::memory_order_release);
            std::lock_guard lock(g_mutex);
            g_lastFlip = g_vblanks;
            g_lastFlipNs = SteadyNs();
            return;
        }
        const uint64_t audio = netplay::g_audioDeliveries.GrantSteps(steps);
        const uint64_t blanks = netplay::g_vblankDeliveries.Grant(steps);
        constexpr auto Late = std::chrono::milliseconds(250);
        if (!netplay::g_vblankDeliveries.WaitDone(blanks, Late))
            netplay::NoteEvent("vblank", "late");
        if (!netplay::g_audioDeliveries.WaitDone(audio, Late))
            netplay::NoteEvent("audio", "late");
        netplay::g_flipping.store(false, std::memory_order_release);
        std::lock_guard lock(g_mutex);
        g_lastFlip = g_vblanks;
        g_lastFlipNs = SteadyNs();
    }
}

void WaitForFlip(uint32_t presentInterval)
{
    // Online the GPU interrupts and fences come from the guest's own kick-offs (d3d/null_gpu.cpp), never from the GPU:
    // the flip does not wait for the GPU, which draws this frame while the guest runs the next one, as alone.
    if (netplay::Cooperative())
        g_cooperativeFlip.Start();
    if (netplay::FrameDelivery())
        netplay::g_flipping.store(true, std::memory_order_release);
    // The game steps by the frame time it measures (SSA: sub_827F6628; Giants), so it keeps its speed at either limit.
    uint32_t vblanks = FlipBlanks(presentInterval, g_fpsLimit, game::Current().presentsAtEveryBlank);
    // Online the frame's first blank only: the flip moves the guest's time through the rest (DeliverFrame).
    if (netplay::Enabled())
        netplay::OnFrame(netplay::Cooperative() ? 1 : vblanks);
    if (netplay::Cooperative())
        g_cooperativeFlip.Lap(CooperativeFlipSplit::Input);
    // Test aid: delay real presents before sampling the actual vblank counter, never fabricate misses.
    static const uint32_t lateMs = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_FPS_TEST_LATE_MS");
        return value ? uint32_t(std::clamp(atoi(value), 0, 100)) : 0u;
    }();
    if (lateMs != 0)
    {
        static uint32_t samples = 0;
        if (samples++ % 120 == 0)
            fprintf(stderr, "[video-test] delaying presents %u ms; fps limit %u; auto fallback %s\n", lateMs,
                FrameRateLimit(), FpsAutoFallback() ? "on" : "off");
        std::this_thread::sleep_for(std::chrono::milliseconds(lateMs));
    }
    CrashTest();
    ClockCheck();
    static uint32_t seen[8];
    static uint32_t seenCount;
    if (std::find(seen, seen + seenCount, presentInterval) == seen + seenCount && seenCount < 8)
    {
        seen[seenCount++] = presentInterval;
        fprintf(stderr, "[video] present interval 0x%X seen (fps limit %u)\n", presentInterval, g_fpsLimit);
    }
    if (netplay::FrameDelivery())
    {
        FrameDeliveryFlip(vblanks);
        return;
    }
    std::unique_lock lock(g_mutex);
    if (!g_vblanksRunning)
        return;
    // fps_limit above 60 or 0: no wait for a blank (the guest's stay 60 Hz, in wall time), the frame is shown one period
    // after the previous one (g_limiter). Frames that are late are shown at once.
    if (FasterThanBlanks(g_fpsLimit))
    {
        g_lastFlip = g_vblanks;
        uint64_t due = g_limiter.Due(uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()));
        lock.unlock();
        FrameLimiter::WaitUntil(
            due, SpinNanoseconds, [] { return uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()); },
            [](uint64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); });
        return;
    }
    // fps_limit 60: halve the rate while the game cannot hold 60, unless the player turned it off (g_halfRate).
    if (g_fpsLimit == 60 && vblanks == 1)
    {
        const uint64_t now = SteadyNs();
        // A load: up to 5 s after a file open (Swap Force decodes a figure for ~4 s after opening its files). A movie
        // paces itself. Neither counts, and the rate never switches during them.
        constexpr uint64_t LoadingNs = 5'000'000'000;
        // The margin 60 needs: the frame's work done within 3/4 of a blank. A game that waits for a blank in its own
        // code before it swaps (presentIntervalPacesGame: Swap Force and the later Alchemy games) always arrives just
        // after one, whatever its work: for it a frame fits when it is not late.
        constexpr uint64_t FitsNs = uint64_t(std::chrono::nanoseconds(VBlankPeriod).count()) * 3 / 4;
        const uint64_t opened = LastFileOpenNs();
        const bool paused = (opened != 0 && now - opened < LoadingNs) || ultrawide::MoviePlaying();
        const bool late = g_vblanks > g_lastFlip + 1;
        const bool fits =
            !late && (game::Current().presentIntervalPacesGame || (g_lastFlipNs != 0 && now - g_lastFlipNs < FitsNs));
        const auto change = g_halfRate.Sample(FpsAutoFallback(), late, fits, paused);
        static bool told = false;
        static uint32_t logged = 0;
        if (change == FrameRateFallback::Change::Halved)
        {
            if (!std::exchange(told, true))
                ToyboxNotice("30 FPS: 60 not held", "30 FPS : 60 non tenu");
            if (logged++ < 20)
                fprintf(stderr,
                    "[video] fps limit 60: a quarter of the frames miss their 16.7 ms blank for 5 s: drop to 30 FPS "
                    "until "
                    "they fit again (held %u s at least)\n",
                    g_halfRate.holdFrames / 30);
        }
        else if (change == FrameRateFallback::Change::Restored && logged++ < 20)
            fprintf(
                stderr, "[video] fps limit 60: 90 %% of the frames fit in 3/4 of a blank for 10 s, back to 60 FPS\n");
        if (g_halfRate.active)
            vblanks = 2;
    }
    // A frame that missed its vertical blank is shown at once, where the console would wait for the next one: there is
    // no scan-out to tear here, and a frame a little over 2 blanks (33 ms) would otherwise take 3 (50 ms).
    uint64_t target = vblanks == 0 ? g_vblanks : g_lastFlip + vblanks;
    g_vblankSignal.wait(lock, [&] { return g_vblanks >= target; });
    g_lastFlip = g_vblanks;
    g_lastFlipNs = SteadyNs();
}

uint64_t InterruptsHandled()
{
    std::lock_guard lock(g_mutex);
    return g_interruptsHandled;
}

void WaitForInterruptHandled(uint64_t since)
{
    if (netplay::Cooperative())
    {
        // Online, the interrupts come with the frames (FrameDeliveryFlip), and the wait for a swap's blank comes
        // before the next frame's swap: it would never end. It grants what the flip would, the same way (the
        // interrupts the kick-offs queued so far, which mark the swap pending, then a blank, which shows it), at the
        // same point of the guest's run on both computers.
        bool grant;
        {
            std::lock_guard lock(g_mutex);
            grant = g_vblanksRunning && g_interruptsHandled == since;
            if (grant)
                g_graphicsGranted = g_pending.size();
        }
        if (grant)
            netplay::g_vblankDeliveries.Grant(1);
        netplay::GuestScheduler().Block([since] {
            std::lock_guard lock(g_mutex);
            return !g_vblanksRunning || g_interruptsHandled != since;
        });
        return;
    }
    std::unique_lock lock(g_mutex);
    if (!g_vblanksRunning)
        return;
    g_vblankSignal.wait_for(lock, 2 * VBlankPeriod, [&] { return g_interruptsHandled != since; });
}

void SetFrameRateLimit(uint32_t fps)
{
    std::lock_guard lock(g_mutex);
    g_halfRate = {};
    g_fpsLimit = fps;
    g_limiter.SetRate(fps);
}

uint32_t FrameRateLimit() { return g_fpsLimit; }

float FrameScale()
{
    constexpr uint32_t Fastest = 240; // "unlimited" is scaled as the fastest limit
    uint32_t fps = g_fpsLimit == 0 ? Fastest : std::min(g_fpsLimit, Fastest);
    return fps <= 30 ? 1.0f : 30.0f / float(fps);
}

void QueueGraphicsInterrupt(uint32_t source, std::function<void()> prepare)
{
    {
        std::lock_guard lock(g_mutex);
        g_pending.emplace_back(source, std::move(prepare));
    }
    g_wake.notify_one();
}

PPC_FUNC(__imp__VdSetGraphicsInterruptCallback)
{
    bool start;
    {
        std::lock_guard lock(g_mutex);
        start = g_callback == 0;
        g_vblanksRunning = true;
        g_callback = ctx.r3.u32;
        g_callbackContext = ctx.r4.u32;
    }

    static std::once_flag started;
    if (start)
        std::call_once(started, [] {
            if (netplay::Cooperative())
                netplay::g_vblankDeliveries.Start();
            StartHostDrivenThread(InterruptThread, 0);
        });
}

PPC_FUNC(__imp__VdQueryVideoMode) { WriteVideoMode(ctx.r3.u32); }

PPC_FUNC(__imp__XGetVideoMode) { WriteVideoMode(ctx.r3.u32); }

// Read by the debug screen; the pacing state is owned by the vblank mutex.
bool FrameRateFallbackActive()
{
    std::lock_guard lock(g_mutex);
    return g_fpsLimit == 60 && FpsAutoFallback() && g_halfRate.active;
}
