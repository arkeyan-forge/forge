// vpad and padscore: Player 1 (host/input.h's user 0) is the GamePad, users 1 to 3 the Pro Controllers of channels 0
// to 2.
#include "wiiu/input/controllers.h"
#include "gpu/frame_stats.h"
#include "host/portal_backend.h"
#include "host/second_screen.h"
#include "wiiu/guest.h"
#include "wiiu/input/hid.h"
#include "wiiu/input/input.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <utility>

namespace wiiu::input
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        constexpr uint32_t Channels = 4; // padscore's
        constexpr uint16_t MotorLevel = 40000; // the console's motors are on or off
        constexpr uint32_t NoController = uint32_t(-1), VpadNoController = uint32_t(-2);

        std::mutex g_mutex; // what follows
        Touch g_touch;
        uint32_t g_vpadHeld = 0;
        uint32_t g_proHeld[Channels] = {};
        bool g_told[Channels] = {}; // the game was told of this Pro Controller
        uint32_t g_connectCallback[Channels] = {};
        Clock::time_point g_vpadSince{}; // the first read of the GamePad
        Clock::time_point g_rumbleUntil{};

        bool ProConnected(uint32_t channel)
        {
            return channel + 1 < uint32_t(MaxUsers) && GamepadConnected(int(channel) + 1);
        }

        // The game numbers its controllers as they come: the GamePad has to be the first, so the others wait for it.
        bool VpadSettled()
        {
            return g_vpadSince != Clock::time_point{} && Clock::now() - g_vpadSince >= std::chrono::seconds(1);
        }
    }

    void SetTouch(const Touch& touch)
    {
        std::lock_guard lock(g_mutex);
        g_touch = touch;
    }

    void Start(SDL_Window* window)
    {
        // Hidden unless asked for: it mostly shows the television's picture again.
        static constexpr secondscreen::Screen GamePadScreen{ .aspect = 16.0f / 9.0f,
            .usual = secondscreen::View::Hidden,
            .title = "GamePad screen",
            .french = "Écran du GamePad",
            .shortcut = true };
        consoleinput::Start(window,
            { .players = "automatic: the keyboard, the mouse and the first gamepad are Player 1 (the GamePad), the "
                         "next gamepads Players 2 to 4 (Pro Controllers)",
                .createUsbPortal = CreateUsbPortal,
                .portal = hid::SetPortal,
                .touch =
                    [](bool down, float x, float y) {
                        SetTouch({ down, uint16_t(std::min(x * 1280, 1279.0f)), uint16_t(std::min(y * 720, 719.0f)) });
                    },
                .screen = &GamePadScreen });
    }

    void Pump()
    {
        consoleinput::Pump();
        std::lock_guard lock(g_mutex);
        if (g_rumbleUntil != Clock::time_point{} && Clock::now() >= g_rumbleUntil)
        {
            g_rumbleUntil = {};
            SetHostVibration(0, 0, 0);
        }
    }
}

using namespace wiiu::input;

// --- vpad -----------------------------------------------------------------------------------------------------------

WIIU_EXPORT(VPADRead)
{
    const uint32_t channel = wiiu::Arg(ctx, base, 0), status = wiiu::Arg(ctx, base, 1);
    const uint32_t count = wiiu::Arg(ctx, base, 2), error = wiiu::Arg(ctx, base, 3);
    const bool read = channel == 0 && count != 0 && status != 0;
    if (read)
    {
        gpu::framestats::NoteInputRead(); // the debug screen's latency starts at the game's input read
        uint32_t packet = 0;
        const GamepadState state = GetGamepad(packet, 0);
        std::lock_guard lock(g_mutex);
        if (g_vpadSince == Clock::time_point{})
            g_vpadSince = Clock::now();
        WriteVpad(status, state, g_touch, g_vpadHeld);
    }
    if (error != 0)
        g_memory.Write<uint32_t>(error, channel == 0 ? 0 : VpadNoController);
    wiiu::Return(ctx, read ? 1 : 0);
}

// The touches are made in the picture's own coordinates already.
WIIU_EXPORT(VPADGetTPCalibratedPoint)
{
    const uint32_t out = wiiu::Arg(ctx, base, 1), in = wiiu::Arg(ctx, base, 2);
    memmove(g_memory.Translate(out), g_memory.Translate(in), 8);
}

// (channel, pattern, bits): one bit is 1/120 s of the motor, on or off.
WIIU_EXPORT(VPADControlMotor)
{
    const uint32_t channel = wiiu::Arg(ctx, base, 0), pattern = wiiu::Arg(ctx, base, 1);
    const uint32_t bits = std::min(wiiu::Arg(ctx, base, 2) & 0xFF, 120u);
    if (channel == 0)
    {
        uint32_t on = 0;
        for (uint32_t i = 0; pattern != 0 && i < (bits + 7) / 8; i++)
            on += uint32_t(std::popcount(g_memory.Read<uint8_t>(pattern + i)));
        const uint16_t level = bits != 0 ? uint16_t(MotorLevel * std::min(on, bits) / bits) : uint16_t(0);
        std::lock_guard lock(g_mutex);
        g_rumbleUntil = level != 0 ? Clock::now() + std::chrono::milliseconds(bits * 1000 / 120) : Clock::time_point{};
        SetHostVibration(0, level, level);
    }
    wiiu::Return(ctx, 0);
}

WIIU_EXPORT(VPADStopMotor)
{
    if (wiiu::Arg(ctx, base, 0) != 0)
        return;
    std::lock_guard lock(g_mutex);
    g_rumbleUntil = {};
    SetHostVibration(0, 0, 0);
}

WIIU_EXPORT(VPADSetAccParam) {}

// --- padscore -------------------------------------------------------------------------------------------------------

WIIU_EXPORT(KPADInit) {}
WIIU_EXPORT(KPADSetAccParam) {}
WIIU_EXPORT(KPADEnableDPD) {}
WIIU_EXPORT(KPADDisableDPD) {}
WIIU_EXPORT(WPADEnableURCC) { wiiu::Return(ctx, 1); }

// (channel, callback(channel, reason: 0 connected, -1 gone)) -> the callback before.
WIIU_EXPORT(KPADSetConnectCallback)
{
    const uint32_t channel = wiiu::Arg(ctx, base, 0), callback = wiiu::Arg(ctx, base, 1);
    uint32_t before = 0;
    if (channel < Channels)
    {
        std::lock_guard lock(g_mutex);
        before = std::exchange(g_connectCallback[channel], callback);
    }
    wiiu::Return(ctx, before);
}

// (channel, type*) -> 0 with a controller. The game asks on every update, so this is also where it hears of a pad that
// came or went: its callback only queues the news.
WIIU_EXPORT(WPADProbe)
{
    const uint32_t channel = wiiu::Arg(ctx, base, 0), type = wiiu::Arg(ctx, base, 1);
    bool connected = false, news = false;
    uint32_t callback = 0;
    if (channel < Channels)
    {
        connected = ProConnected(channel);
        std::lock_guard lock(g_mutex);
        connected = connected && VpadSettled();
        news = std::exchange(g_told[channel], connected) != connected;
        callback = g_connectCallback[channel];
        if (!connected)
            g_proHeld[channel] = 0;
    }
    if (news)
    {
        fprintf(stderr, "[wiiu] Pro Controller %u %s\n", unsigned(channel), connected ? "connected" : "gone");
        if (callback != 0)
            wiiu::CallGuest(ctx, base, callback, { channel, connected ? 0 : NoController });
    }
    if (connected && type != 0)
        g_memory.Write<uint32_t>(type, ProController);
    wiiu::Return(ctx, connected ? 0 : NoController);
}

WIIU_EXPORT(KPADRead)
{
    const uint32_t channel = wiiu::Arg(ctx, base, 0), status = wiiu::Arg(ctx, base, 1);
    if (channel >= Channels || status == 0 || wiiu::Arg(ctx, base, 2) == 0 || !ProConnected(channel))
        return wiiu::Return(ctx, 0);
    uint32_t packet = 0;
    const GamepadState state = GetGamepad(packet, int(channel) + 1);
    std::lock_guard lock(g_mutex);
    if (!g_told[channel])
        return wiiu::Return(ctx, 0);
    WritePro(status, state, g_proHeld[channel]);
    wiiu::Return(ctx, 1);
}

WIIU_EXPORT(WPADDisconnect) {} // the host's pads stay

WIIU_EXPORT(WPADControlMotor)
{
    const uint32_t channel = wiiu::Arg(ctx, base, 0);
    if (channel + 1 < uint32_t(MaxUsers))
    {
        const uint16_t level = wiiu::Arg(ctx, base, 1) != 0 ? MotorLevel : uint16_t(0);
        SetHostVibration(int(channel) + 1, level, level);
    }
}
