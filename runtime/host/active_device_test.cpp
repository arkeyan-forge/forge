#include "host/active_device.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);                                       \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (false)

    using activedevice::Arbiter;
    using activedevice::Device;
    using activedevice::HoldMs;
}

int main()
{
    // The pad's state: idle, a button, the stick in and past the dead zone, a trigger.
    {
        GamepadState pad;
        CHECK(!activedevice::PadHeld(pad));
        pad.buttons = Button::A;
        CHECK(activedevice::PadHeld(pad));
        pad = {};
        pad.thumbLY = 4000;
        CHECK(!activedevice::PadHeld(pad));
        pad.thumbLY = -30000;
        CHECK(activedevice::PadHeld(pad));
        pad = {};
        pad.rightTrigger = 200;
        CHECK(activedevice::PadHeld(pad));
    }

    // A Steam Desktop push: the arrow key and the stick both held, the stick first for a frame. The pad takes the
    // player and keeps it while the push lasts; the key is never read with it.
    {
        Arbiter arbiter;
        uint64_t now = 1000;
        CHECK(arbiter.Update(false, true, now));
        CHECK(arbiter.Active() == Device::Gamepad);
        for (int frame = 0; frame < 120; frame++)
        {
            now += 16;
            CHECK(!arbiter.Update(true, true, now));
            CHECK(arbiter.Active() == Device::Gamepad);
        }
        // Released, then the next push within the hold: the key alone first does not take over.
        now += 16;
        arbiter.Update(false, false, now);
        now += 100;
        CHECK(!arbiter.Update(true, false, now));
        CHECK(arbiter.Active() == Device::Gamepad);
        now += 16;
        CHECK(!arbiter.Update(true, true, now));
        CHECK(arbiter.Active() == Device::Gamepad);
    }

    // Interleaved frames (key, stick, key, ...): one device stays active.
    {
        Arbiter arbiter;
        uint64_t now = 1000;
        CHECK(!arbiter.Update(true, false, now));
        CHECK(arbiter.Active() == Device::Keyboard);
        for (int frame = 0; frame < 60; frame++)
        {
            now += 16;
            arbiter.Update(frame % 2 == 1, frame % 2 == 0, now);
            CHECK(arbiter.Active() == Device::Keyboard);
        }
    }

    // Both held in the same frame after a pause: the active device stays.
    {
        Arbiter arbiter;
        arbiter.Update(true, false, 1000);
        arbiter.Update(false, false, 1016);
        CHECK(!arbiter.Update(true, true, 1016 + HoldMs + 100));
        CHECK(arbiter.Active() == Device::Keyboard);
    }

    // A real change of device: the other one takes over once the hold has passed, and back.
    {
        Arbiter arbiter;
        CHECK(!arbiter.Update(true, false, 1000));
        CHECK(!arbiter.Update(true, false, 1100));
        arbiter.Update(false, false, 1116);
        CHECK(!arbiter.Update(false, true, 1100 + HoldMs - 50));
        CHECK(arbiter.Active() == Device::Keyboard);
        CHECK(arbiter.Update(false, true, 1100 + HoldMs));
        CHECK(arbiter.Active() == Device::Gamepad);
        arbiter.Update(false, false, 2000);
        CHECK(arbiter.Update(true, false, 2000 + HoldMs));
        CHECK(arbiter.Active() == Device::Keyboard);
    }

    // The first use of the active device is no change, but the active device is held (the pictures follow it).
    {
        Arbiter arbiter;
        CHECK(!arbiter.Update(false, false, 0));
        CHECK(!arbiter.ActiveHeld());
        CHECK(!arbiter.Update(true, false, 10));
        CHECK(arbiter.ActiveHeld() && arbiter.Active() == Device::Keyboard);
    }

    // A tap between frames (a button, a key) may take over only when the active device let go long enough.
    {
        Arbiter arbiter;
        CHECK(arbiter.MayTake(Device::Gamepad, 0));
        arbiter.Update(true, false, 1000);
        CHECK(arbiter.MayTake(Device::Keyboard, 1000));
        CHECK(!arbiter.MayTake(Device::Gamepad, 1000 + HoldMs - 1));
        CHECK(arbiter.MayTake(Device::Gamepad, 1000 + HoldMs));
    }

    // Typing keys select the keyboard; a handheld's system buttons and media keys do not (SDL_Scancode values).
    {
        for (int key : { 0x04 /* A */, 0x29 /* Escape */, 0x2B /* Tab */, 0x3F /* F6 */, 0x52 /* Up */,
                 0x58 /* keypad Enter */, 0xE1 /* left Shift */ })
            CHECK(activedevice::KeyboardKey(key));
        for (int key : { 0 /* unknown: Android's unmapped buttons */, 0x76 /* Menu */, 0x80 /* volume up */,
                 0x66 /* power */, 282 /* AC Back */, 262 /* media play */ })
            CHECK(!activedevice::KeyboardKey(key));
    }

    if (g_failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return EXIT_FAILURE;
    }
    std::puts("active device: all checks passed");
    return EXIT_SUCCESS;
}
