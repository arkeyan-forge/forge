// Remote 1's samples and the test script's presses (docs/runtime/wii/remotes.md). No game data.
#include "wii/remote.h"
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int checks = 0, failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    using namespace wii::remote;

    uint32_t Get32(const uint8_t* at)
    {
        return uint32_t(at[0]) << 24 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 8 | at[3];
    }

    using Status = std::array<uint8_t, StatusSize>;

    Status ReadStatus(Remote& remote)
    {
        Status status;
        status.fill(0xCD);
        remote.Sample(status.data());
        return status;
    }

    float GetFloat(const Status& status, size_t offset) { return std::bit_cast<float>(Get32(status.data() + offset)); }

    struct Sample
    {
        uint32_t hold, trigger, release;
        float accelerationY;
    };
    Sample Read(Remote& remote)
    {
        const Status status = ReadStatus(remote);
        return { Get32(status.data()), Get32(status.data() + 4), Get32(status.data() + 8), GetFloat(status, 0x10) };
    }

    void Script()
    {
        std::vector<Press> presses;
        std::string error;
        EXPECT(ParseScript("A@120+10,B2@300", presses, error));
        EXPECT(presses.size() == 2);
        EXPECT(presses[0].buttons == button::A && presses[0].first == 120 && presses[0].count == 10);
        EXPECT(presses[1].buttons == (button::B | button::Two) && presses[1].first == 300 && presses[1].count == 1);
        EXPECT(ParseScript("", presses, error) && presses.empty());
        for (const char* bad : { "A", "@5", "X@5", "A@", "A@5+", "A@5+0", "A@5x" })
        {
            error.clear();
            EXPECT(!ParseScript(bad, presses, error) && !error.empty());
        }
    }

    void Samples()
    {
        Remote remote;
        std::vector<Press> presses;
        std::string error;
        EXPECT(ParseScript("A@1+2", presses, error));
        remote.SetScript(presses);
        Sample s = Read(remote); // read 0: nothing held
        EXPECT(s.hold == 0 && s.trigger == 0 && s.release == 0);
        EXPECT(s.accelerationY == -1.0f); // at rest: gravity along -Y
        s = Read(remote); // read 1: A pressed
        EXPECT(s.hold == button::A && s.trigger == button::A && s.release == 0);
        s = Read(remote); // read 2: still held, no new press
        EXPECT(s.hold == button::A && s.trigger == 0 && s.release == 0);
        s = Read(remote); // read 3: released
        EXPECT(s.hold == 0 && s.trigger == 0 && s.release == button::A);
        EXPECT(remote.Reads() == 4);

        // The host's buttons add to the script's.
        remote.SetHostButtons(button::Two | button::Up);
        s = Read(remote);
        EXPECT(s.hold == (button::Two | button::Up) && s.trigger == (button::Two | button::Up));
        remote.SetHostButtons(button::Up);
        s = Read(remote);
        EXPECT(s.hold == button::Up && s.release == button::Two && s.trigger == 0);
    }

    void ClassicScript()
    {
        std::vector<ClassicPress> presses;
        std::string error;
        struct Button
        {
            const char* text;
            uint32_t bit;
        };
        for (const Button button : { Button{ "A", classic::A }, { "B", classic::B }, { "X", classic::X },
                 { "Y", classic::Y }, { "L", classic::L }, { "R", classic::R }, { "l", classic::ZL },
                 { "r", classic::ZR }, { "+", classic::Plus }, { "-", classic::Minus }, { "H", classic::Home },
                 { "U", classic::Up }, { "D", classic::Down }, { "<", classic::Left }, { ">", classic::Right } })
        {
            EXPECT(ParseClassicScript(std::string(button.text) + "@0+2", presses, error));
            EXPECT(presses.size() == 1);
            EXPECT(presses[0].buttons == button.bit && presses[0].first == 0 && presses[0].count == 2);
            EXPECT(presses[0].axis == StickAxis::None);
        }
        EXPECT(ParseClassicScript("AB@120+10,lx=-0.8@0,ly=1@1+2,rx=0.25@3,ry=-1@4", presses, error));
        EXPECT(presses.size() == 5);
        EXPECT(presses[0].buttons == (classic::A | classic::B));
        EXPECT(presses[0].first == 120 && presses[0].count == 10);
        EXPECT(presses[1].axis == StickAxis::LeftX && presses[1].value == -0.8f && presses[1].count == 1);
        EXPECT(presses[2].axis == StickAxis::LeftY && presses[2].value == 1.0f && presses[2].count == 2);
        EXPECT(presses[3].axis == StickAxis::RightX && presses[3].value == 0.25f);
        EXPECT(presses[4].axis == StickAxis::RightY && presses[4].value == -1.0f);
        EXPECT(ParseClassicScript("lx=0@4294967295+4294967295", presses, error));
        EXPECT(presses[0].first == UINT32_MAX && presses[0].count == UINT32_MAX);
        EXPECT(ParseClassicScript("", presses, error) && presses.empty());
        for (const char* bad : { "A", "@5", "Q@5", "1@0", "A@", "A@5+", "A@5+0", "A@5x", "A@-1", "A@+1", "A@1+-2",
                 "A@4294967296", "A@0+4294967296", "lx@0", "x=0@0", "LX=0@0", "lx=@0", "lx=1.1@0", "ly=-1.1@0",
                 "rx=nan@0", "ry=inf@0", "lx=1e99@0", "lx=0.5x@0", "lx=0x1@0", "lx= 0@0", "lx=.@0", "lx=0=1@0",
                 "lx=0@0+0", "A@0,", ",A@0", "A@0,,B@1" })
        {
            error.clear();
            EXPECT(!ParseClassicScript(bad, presses, error) && !error.empty());
        }
    }

    void ClassicScriptSamples()
    {
        Remote remote;
        std::vector<ClassicPress> presses;
        std::string error;
        EXPECT(ParseClassicScript("ALRlr@1+2,lx=-0.8@1+2,ly=1@1,rx=0.25@2,ry=-1@2", presses, error));
        remote.SetClassicScript(presses);
        remote.SetScript({ { button::B, 1, 2 } });
        EXPECT(remote.DeviceType() == 2 && remote.Reads() == 0);
        Status status = ReadStatus(remote); // read 0: connected before the first scripted input
        EXPECT(status[0x5C] == 2 && status[0x5D] == 0);
        for (size_t i = 0x60; i < StatusSize; i++)
            EXPECT(status[i] == 0);
        constexpr uint32_t Held = classic::A | classic::L | classic::R | classic::ZL | classic::ZR;
        status = ReadStatus(remote); // read 1: buttons pressed, both triggers fully down
        EXPECT(Get32(status.data() + 0x60) == Held && Get32(status.data() + 0x64) == Held);
        EXPECT(Get32(status.data() + 0x68) == 0);
        EXPECT(GetFloat(status, 0x7C) == 1.0f && GetFloat(status, 0x80) == 1.0f);
        EXPECT(GetFloat(status, 0x6C) == -0.8f && GetFloat(status, 0x70) == 1.0f);
        EXPECT(Get32(status.data() + 0x6C) == 0xBF4CCCCD && Get32(status.data() + 0x70) == 0x3F800000);
        EXPECT(Get32(status.data()) == button::B && Get32(status.data() + 4) == button::B);
        status = ReadStatus(remote); // read 2: held, Y returns to neutral, right stick active
        EXPECT(Get32(status.data() + 0x60) == Held && Get32(status.data() + 0x64) == 0);
        EXPECT(Get32(status.data() + 0x68) == 0);
        EXPECT(GetFloat(status, 0x6C) == -0.8f && GetFloat(status, 0x70) == 0.0f);
        EXPECT(GetFloat(status, 0x74) == 0.25f && GetFloat(status, 0x78) == -1.0f);
        status = ReadStatus(remote); // read 3: released, still connected
        EXPECT(status[0x5C] == 2 && remote.DeviceType() == 2);
        EXPECT(Get32(status.data() + 0x60) == 0 && Get32(status.data() + 0x64) == 0);
        EXPECT(Get32(status.data() + 0x68) == Held && Get32(status.data() + 8) == button::B);
        for (size_t i = 0x6C; i < StatusSize; i++)
            EXPECT(status[i] == 0);
        status = ReadStatus(remote);
        EXPECT(Get32(status.data() + 0x68) == 0 && status[0x5C] == 2 && remote.Reads() == 5);

        Remote empty;
        empty.SetClassicScript({});
        EXPECT(empty.DeviceType() == 2 && ReadStatus(empty)[0x5C] == 2);
    }

    void ClassicScriptGamepad()
    {
        Remote remote;
        std::vector<ClassicPress> presses;
        std::string error;
        EXPECT(ParseClassicScript("A@1+2,lx=0.5@0+3,lx=-0.8@1,lx=0@2,ly=1@1,rx=-1@1,ry=0@1,L@1", presses, error));
        remote.SetClassicScript(presses);
        Gamepad gamepad;
        gamepad.connected = true;
        gamepad.buttons = classic::B;
        gamepad.leftX = gamepad.leftY = gamepad.rightX = gamepad.rightY = 32767;
        gamepad.leftTrigger = 16383;
        gamepad.rightTrigger = 32767;
        remote.SetHostGamepad(gamepad);
        const Status host = ReadStatus(remote);
        EXPECT(GetFloat(host, 0x6C) == 0.5f);
        Status status = ReadStatus(remote);
        EXPECT(Get32(status.data() + 0x60) == (classic::A | classic::B | classic::L | classic::R));
        EXPECT(Get32(status.data() + 0x64) == (classic::A | classic::L) && Get32(status.data() + 0x68) == 0);
        EXPECT(GetFloat(status, 0x6C) == -0.8f && GetFloat(status, 0x70) == 1.0f);
        EXPECT(GetFloat(status, 0x74) == -1.0f && GetFloat(status, 0x78) == 0.0f);
        EXPECT(GetFloat(status, 0x7C) == 1.0f && GetFloat(status, 0x80) == 1.0f);
        status = ReadStatus(remote);
        EXPECT(GetFloat(status, 0x6C) == 0.0f && GetFloat(status, 0x70) == -1.0f);
        EXPECT(GetFloat(status, 0x74) == 1.0f && GetFloat(status, 0x78) == -1.0f);
        EXPECT(GetFloat(status, 0x7C) == GetFloat(host, 0x7C));
        EXPECT(Get32(status.data() + 0x68) == classic::L);
        status = ReadStatus(remote);
        EXPECT(GetFloat(status, 0x6C) == 1.0f);
        EXPECT(Get32(status.data() + 0x60) == (classic::B | classic::R));
        EXPECT(Get32(status.data() + 0x68) == classic::A);
        gamepad.connected = false; // stale host values must not leak into a scripted Classic
        remote.SetHostGamepad(gamepad);
        status = ReadStatus(remote);
        EXPECT(remote.DeviceType() == 2 && status[0x5C] == 2);
        EXPECT(Get32(status.data() + 0x60) == 0);
        EXPECT(Get32(status.data() + 0x68) == (classic::B | classic::R));
        EXPECT(GetFloat(status, 0x6C) == 0.0f && GetFloat(status, 0x7C) == 0.0f);
    }

    void ClassicButtons()
    {
        Remote remote;
        Gamepad gamepad;
        gamepad.connected = true;
        remote.SetHostGamepad(gamepad);
        EXPECT(remote.DeviceType() == 2);
        const Status neutral = ReadStatus(remote);
        EXPECT(neutral[0x5C] == 2 && neutral[0x5D] == 0);
        for (size_t i = 0x60; i < StatusSize; i++)
            EXPECT(neutral[i] == 0);

        struct Button
        {
            uint32_t bit, expected;
        };
        constexpr Button Buttons[] = {
            { classic::Up, 0x0001 },
            { classic::Left, 0x0002 },
            { classic::ZR, 0x0004 },
            { classic::X, 0x0008 },
            { classic::A, 0x0010 },
            { classic::Y, 0x0020 },
            { classic::B, 0x0040 },
            { classic::ZL, 0x0080 },
            { classic::R, 0x0200 },
            { classic::Plus, 0x0400 },
            { classic::Home, 0x0800 },
            { classic::Minus, 0x1000 },
            { classic::L, 0x2000 },
            { classic::Down, 0x4000 },
            { classic::Right, 0x8000 },
        };
        for (const Button& button : Buttons)
        {
            EXPECT(button.bit == button.expected);
            gamepad.buttons = button.bit;
            remote.SetHostGamepad(gamepad);
            Status status = ReadStatus(remote);
            EXPECT(Get32(status.data() + 0x60) == button.expected);
            EXPECT(Get32(status.data() + 0x64) == button.expected);
            EXPECT(Get32(status.data() + 0x68) == 0);
            EXPECT(status[0x60] == 0 && status[0x61] == 0);
            EXPECT(status[0x62] == uint8_t(button.expected >> 8));
            EXPECT(status[0x63] == uint8_t(button.expected));
            status = ReadStatus(remote);
            EXPECT(Get32(status.data() + 0x60) == button.expected);
            EXPECT(Get32(status.data() + 0x64) == 0 && Get32(status.data() + 0x68) == 0);
            gamepad.buttons = 0;
            remote.SetHostGamepad(gamepad);
            status = ReadStatus(remote);
            EXPECT(Get32(status.data() + 0x60) == 0 && Get32(status.data() + 0x64) == 0);
            EXPECT(Get32(status.data() + 0x68) == button.expected);
        }
        gamepad.buttons = classic::A | classic::B;
        remote.SetHostGamepad(gamepad);
        ReadStatus(remote);
        gamepad.buttons = classic::B | classic::X;
        remote.SetHostGamepad(gamepad);
        const Status changed = ReadStatus(remote);
        EXPECT(Get32(changed.data() + 0x60) == (classic::B | classic::X));
        EXPECT(Get32(changed.data() + 0x64) == classic::X);
        EXPECT(Get32(changed.data() + 0x68) == classic::A);
        EXPECT(Get32(changed.data()) == 0);
    }

    void ClassicAxes()
    {
        Remote remote;
        Gamepad gamepad;
        gamepad.connected = true;
        gamepad.leftX = -32768;
        gamepad.leftY = -32768;
        gamepad.rightX = 32767;
        gamepad.rightY = 32767;
        remote.SetHostGamepad(gamepad);
        Status status = ReadStatus(remote);
        EXPECT(Get32(status.data() + 0x6C) == 0xBF800000);
        EXPECT(Get32(status.data() + 0x70) == 0x3F800000);
        EXPECT(Get32(status.data() + 0x74) == 0x3F800000);
        EXPECT(Get32(status.data() + 0x78) == 0xBF800000);
        EXPECT(GetFloat(status, 0x6C) == -1.0f && GetFloat(status, 0x70) == 1.0f);
        EXPECT(GetFloat(status, 0x74) == 1.0f && GetFloat(status, 0x78) == -1.0f);
        for (const int16_t axis : { -6553, 0, 6553 })
        {
            gamepad.leftX = gamepad.leftY = gamepad.rightX = gamepad.rightY = axis;
            remote.SetHostGamepad(gamepad);
            status = ReadStatus(remote);
            for (const size_t offset : { 0x6C, 0x70, 0x74, 0x78 })
                EXPECT(Get32(status.data() + offset) == 0);
        }
        for (const int16_t axis : { -32768, -19660, -6554, 6554, 19660, 32767 })
        {
            gamepad.leftX = gamepad.leftY = gamepad.rightX = gamepad.rightY = axis;
            remote.SetHostGamepad(gamepad);
            status = ReadStatus(remote);
            const float x = GetFloat(status, 0x6C), y = GetFloat(status, 0x70);
            EXPECT(x >= -1.0f && x <= 1.0f && x != 0.0f);
            EXPECT((x < 0.0f) == (axis < 0));
            EXPECT(y == -x);
            EXPECT(GetFloat(status, 0x74) == x && GetFloat(status, 0x78) == y);
            if (axis == 19660 || axis == -19660)
                EXPECT(std::abs(std::abs(x) - 0.5f) < 0.0001f);
        }
    }

    void ClassicTriggers()
    {
        Remote remote;
        Gamepad gamepad;
        gamepad.connected = true;
        uint32_t previous = 0;
        for (const int16_t axis : { -32768, 0, 16383, 16384, 32767, 16383, 0 })
        {
            gamepad.leftTrigger = axis;
            gamepad.rightTrigger = axis;
            remote.SetHostGamepad(gamepad);
            const Status status = ReadStatus(remote);
            const float expected = axis < 0 ? 0.0f : float(axis) / 32767.0f;
            EXPECT(GetFloat(status, 0x7C) == expected && GetFloat(status, 0x80) == expected);
            EXPECT(Get32(status.data() + 0x7C) == std::bit_cast<uint32_t>(expected));
            EXPECT(Get32(status.data() + 0x80) == std::bit_cast<uint32_t>(expected));
            const uint32_t held = axis >= 16384 ? classic::L | classic::R : 0;
            EXPECT(Get32(status.data() + 0x60) == held);
            EXPECT(Get32(status.data() + 0x64) == (held & ~previous));
            EXPECT(Get32(status.data() + 0x68) == (previous & ~held));
            previous = held;
        }
        gamepad.leftTrigger = 32767;
        remote.SetHostGamepad(gamepad);
        Status status = ReadStatus(remote);
        EXPECT(Get32(status.data() + 0x60) == classic::L);
        EXPECT(GetFloat(status, 0x7C) == 1.0f && GetFloat(status, 0x80) == 0.0f);
        gamepad.leftTrigger = 0;
        gamepad.rightTrigger = 32767;
        remote.SetHostGamepad(gamepad);
        status = ReadStatus(remote);
        EXPECT(Get32(status.data() + 0x60) == classic::R);
        EXPECT(Get32(status.data() + 0x64) == classic::R && Get32(status.data() + 0x68) == classic::L);
        EXPECT(GetFloat(status, 0x7C) == 0.0f && GetFloat(status, 0x80) == 1.0f);
    }

    void ClassicConnection()
    {
        Remote remote, reference;
        remote.SetScript({ { button::A, 1, 4 } });
        reference.SetScript({ { button::A, 1, 4 } });
        EXPECT(remote.DeviceType() == 2);
        Status status = ReadStatus(remote);
        EXPECT(status == ReadStatus(reference));
        Status bare{};
        bare[0x10] = 0xBF;
        bare[0x11] = 0x80;
        bare[0x18] = 0x3F;
        bare[0x19] = 0x80;
        bare[0x5C] = 2;
        EXPECT(status == bare);
        EXPECT(status[0x5C] == 2 && status[0x5D] == 0);
        Gamepad gamepad;
        gamepad.buttons = classic::Y;
        gamepad.leftX = 32767;
        gamepad.rightTrigger = 32767;
        uint32_t previous = 0;
        for (const bool connected : { true, true, false, false, true, false })
        {
            remote.SetHostButtons(button::Up);
            reference.SetHostButtons(button::Up);
            gamepad.connected = connected;
            remote.SetHostGamepad(gamepad);
            EXPECT(remote.DeviceType() == 2);
            status = ReadStatus(remote);
            Status expected = ReadStatus(reference);
            const uint32_t held = connected ? classic::Y | classic::R : 0;
            EXPECT(status[0x5C] == 2);
            EXPECT(Get32(status.data() + 0x60) == held);
            EXPECT(Get32(status.data() + 0x64) == (held & ~previous));
            EXPECT(Get32(status.data() + 0x68) == (previous & ~held));
            EXPECT(GetFloat(status, 0x6C) == (connected ? 1.0f : 0.0f));
            EXPECT(GetFloat(status, 0x80) == (connected ? 1.0f : 0.0f));
            previous = held;
            for (size_t i = 0x60; i < 0x84; i++)
                expected[i] = status[i];
            EXPECT(status == expected);
        }
    }

    void KeyboardButtons()
    {
        Remote remote;
        EXPECT(remote.DeviceType() == 2);
        const Status neutral = ReadStatus(remote); // no host input or script
        EXPECT(neutral[0x5C] == 2 && neutral[0x5D] == 0);
        for (size_t i = 0x60; i < StatusSize; i++)
            EXPECT(neutral[i] == 0);

        struct Key
        {
            bool Keyboard::* down;
            uint32_t bit;
        };
        constexpr Key Keys[] = {
            { &Keyboard::up, 0x0001 },
            { &Keyboard::down, 0x4000 },
            { &Keyboard::left, 0x0002 },
            { &Keyboard::right, 0x8000 },
            { &Keyboard::enter, 0x0010 },
            { &Keyboard::backspace, 0x0040 },
            { &Keyboard::x, 0x0008 },
            { &Keyboard::y, 0x0020 },
            { &Keyboard::q, 0x2000 },
            { &Keyboard::e, 0x0200 },
            { &Keyboard::z, 0x0080 },
            { &Keyboard::c, 0x0004 },
            { &Keyboard::equals, 0x0400 },
            { &Keyboard::minus, 0x1000 },
            { &Keyboard::h, 0x0800 },
        };
        for (const Key& key : Keys)
        {
            Keyboard keys;
            keys.*key.down = true;
            const KeyboardClassic input = KeyboardToClassic(keys);
            EXPECT(input.buttons == key.bit);
            EXPECT(input.leftTrigger == (keys.q ? 1.0f : 0.0f));
            EXPECT(input.rightTrigger == (keys.e ? 1.0f : 0.0f));
            remote.SetHostKeyboard(input);
            Status status = ReadStatus(remote);
            EXPECT(Get32(status.data() + 0x60) == key.bit);
            EXPECT(Get32(status.data() + 0x64) == key.bit && Get32(status.data() + 0x68) == 0);
            EXPECT(GetFloat(status, 0x7C) == input.leftTrigger && GetFloat(status, 0x80) == input.rightTrigger);
            EXPECT(Get32(status.data()) == 0); // Classic input does not change the remote's buttons
            status = ReadStatus(remote);
            EXPECT(Get32(status.data() + 0x60) == key.bit && Get32(status.data() + 0x64) == 0);
            remote.SetHostKeyboard(KeyboardToClassic({}));
            status = ReadStatus(remote);
            EXPECT(Get32(status.data() + 0x60) == 0 && Get32(status.data() + 0x68) == key.bit);
            EXPECT(GetFloat(status, 0x7C) == 0.0f && GetFloat(status, 0x80) == 0.0f);
        }
    }

    void KeyboardStick()
    {
        Remote remote;
        for (unsigned mask = 0; mask < 16; mask++)
        {
            Keyboard keys;
            keys.up = (mask & 1) != 0;
            keys.down = (mask & 2) != 0;
            keys.left = (mask & 4) != 0;
            keys.right = (mask & 8) != 0;
            const KeyboardClassic input = KeyboardToClassic(keys);
            const float x = float(keys.right) - float(keys.left), y = float(keys.up) - float(keys.down);
            const float length = std::hypot(input.leftX, input.leftY);
            const bool diagonal = x != 0.0f && y != 0.0f;
            EXPECT(length <= 1.0f);
            EXPECT(std::abs(length - (x == 0.0f && y == 0.0f ? 0.0f : 1.0f)) < 0.000001f);
            EXPECT(std::abs(input.leftX - x * (diagonal ? std::sqrt(0.5f) : 1.0f)) < 0.000001f);
            EXPECT(std::abs(input.leftY - y * (diagonal ? std::sqrt(0.5f) : 1.0f)) < 0.000001f);
            const uint32_t buttons = (keys.up ? classic::Up : 0) | (keys.down ? classic::Down : 0) |
                                     (keys.left ? classic::Left : 0) | (keys.right ? classic::Right : 0);
            EXPECT(input.buttons == buttons);
            remote.SetHostKeyboard(input);
            const Status status = ReadStatus(remote);
            EXPECT(Get32(status.data() + 0x60) == buttons);
            EXPECT(GetFloat(status, 0x6C) == input.leftX && GetFloat(status, 0x70) == input.leftY);
            EXPECT(GetFloat(status, 0x74) == 0.0f && GetFloat(status, 0x78) == 0.0f);
        }
    }

    void KeyboardGamepadScript()
    {
        Remote remote;
        Keyboard keys;
        keys.right = keys.up = keys.enter = keys.q = true;
        const KeyboardClassic input = KeyboardToClassic(keys);
        remote.SetHostKeyboard(input);
        remote.SetHostButtons(button::A | button::Up);
        Gamepad gamepad;
        gamepad.connected = true;
        gamepad.buttons = classic::A | classic::B;
        gamepad.rightX = 32767;
        gamepad.rightY = -32768;
        gamepad.leftTrigger = 16383;
        remote.SetHostGamepad(gamepad);
        Status status = ReadStatus(remote);
        const uint32_t held = input.buttons | classic::B;
        EXPECT(Get32(status.data() + 0x60) == held);
        EXPECT(Get32(status.data() + 0x64) == held);
        EXPECT(Get32(status.data()) == (button::A | button::Up));
        EXPECT(GetFloat(status, 0x7C) == 1.0f);
        EXPECT(GetFloat(status, 0x74) == 1.0f && GetFloat(status, 0x78) == 1.0f);
        for (const int16_t axis : { -6553, 0, 6553, -6554, 6554, -19660, 19660, -32768, 32767 })
        {
            gamepad.leftX = axis;
            gamepad.leftY = 6553; // Y stays on the keyboard while X leaves its dead zone
            remote.SetHostGamepad(gamepad);
            status = ReadStatus(remote);
            const float raw = float(axis) / (axis < 0 ? 32768.0f : 32767.0f);
            const float expected =
                std::abs(raw) <= 0.2f ? input.leftX : std::copysign((std::abs(raw) - 0.2f) / 0.8f, raw);
            EXPECT(GetFloat(status, 0x6C) == expected);
            EXPECT(GetFloat(status, 0x70) == input.leftY);
            EXPECT(Get32(status.data() + 0x60) == held && Get32(status.data() + 0x64) == 0);
        }
        gamepad.leftX = 0;
        gamepad.leftY = 32767;
        remote.SetHostGamepad(gamepad);
        status = ReadStatus(remote);
        EXPECT(GetFloat(status, 0x6C) == input.leftX && GetFloat(status, 0x70) == -1.0f);

        std::vector<ClassicPress> presses;
        std::string error;
        const uint32_t first = remote.Reads();
        EXPECT(
            ParseClassicScript("AXR@" + std::to_string(first) + ",lx=-0.25@" + std::to_string(first), presses, error));
        remote.SetClassicScript(presses);
        status = ReadStatus(remote);
        EXPECT(Get32(status.data() + 0x60) == (held | classic::X | classic::R));
        EXPECT(Get32(status.data() + 0x64) == (classic::X | classic::R));
        EXPECT(GetFloat(status, 0x6C) == -0.25f && GetFloat(status, 0x70) == -1.0f);
        EXPECT(GetFloat(status, 0x7C) == 1.0f && GetFloat(status, 0x80) == 1.0f);
        status = ReadStatus(remote);
        EXPECT(Get32(status.data() + 0x60) == held);
        EXPECT(Get32(status.data() + 0x68) == (classic::X | classic::R));
        EXPECT(GetFloat(status, 0x6C) == input.leftX);

        gamepad.connected = false; // ignore stale pad buttons and axes, keep the keyboard
        remote.SetHostGamepad(gamepad);
        status = ReadStatus(remote);
        EXPECT(remote.DeviceType() == 2 && status[0x5C] == 2);
        EXPECT(Get32(status.data() + 0x60) == input.buttons);
        EXPECT(Get32(status.data() + 0x68) == classic::B);
        EXPECT(GetFloat(status, 0x6C) == input.leftX && GetFloat(status, 0x70) == input.leftY);
        EXPECT(GetFloat(status, 0x74) == 0.0f && GetFloat(status, 0x78) == 0.0f);
        EXPECT(GetFloat(status, 0x7C) == 1.0f && GetFloat(status, 0x80) == 0.0f);
    }
}

int main()
{
    Script();
    Samples();
    ClassicScript();
    ClassicScriptSamples();
    ClassicScriptGamepad();
    ClassicButtons();
    ClassicAxes();
    ClassicTriggers();
    ClassicConnection();
    KeyboardButtons();
    KeyboardStick();
    KeyboardGamepadScript();
    printf("remote test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
