#include "wiiu/input/samples.h"
#include "memory.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace wiiu::input
{
    namespace
    {
        constexpr int TriggerHeld = 30;  // of 255, as XInput's
        constexpr float DeadZone = 0.24f; // of the stick's travel, an Xbox pad's

        struct Mapping
        {
            uint16_t button;
            uint32_t vpad, pro;
        };
        constexpr Mapping Buttons[] = {
            { Button::A, 0x4000, 0x40 },
            { Button::B, 0x8000, 0x10 },
            { Button::X, 0x1000, 0x20 },
            { Button::Y, 0x2000, 0x8 },
            { Button::DpadLeft, 0x800, 0x2 },
            { Button::DpadRight, 0x400, 0x8000 },
            { Button::DpadUp, 0x200, 0x1 },
            { Button::DpadDown, 0x100, 0x4000 },
            { Button::LeftShoulder, 0x20, 0x2000 },
            { Button::RightShoulder, 0x10, 0x200 },
            { Button::Start, 0x8, 0x400 },
            { Button::Back, 0x4, 0x1000 },
            { Button::RightThumb, 0x20000, 0x10000 },
            { Button::LeftThumb, 0x40000, 0x20000 },
        };
        constexpr Mapping LeftTrigger{ 0, 0x80, 0x80 }, RightTrigger{ 0, 0x40, 0x4 };

        uint32_t Map(const GamepadState& state, uint32_t Mapping::* side)
        {
            uint32_t held = 0;
            for (const Mapping& mapping : Buttons)
                if ((state.buttons & mapping.button) != 0)
                    held |= mapping.*side;
            if (state.leftTrigger > TriggerHeld)
                held |= LeftTrigger.*side;
            if (state.rightTrigger > TriggerHeld)
                held |= RightTrigger.*side;
            return held;
        }

        void WriteButtons(uint32_t address, uint32_t hold, uint32_t& held)
        {
            g_memory.Write<uint32_t>(address, hold);
            g_memory.Write<uint32_t>(address + 4, hold & ~held);
            g_memory.Write<uint32_t>(address + 8, held & ~hold);
            held = hold;
        }

        void WriteSticks(uint32_t address, const GamepadState& state)
        {
            const Stick left = StickOf(state.thumbLX, state.thumbLY), right = StickOf(state.thumbRX, state.thumbRY);
            g_memory.Write<float>(address, left.x);
            g_memory.Write<float>(address + 4, left.y);
            g_memory.Write<float>(address + 8, right.x);
            g_memory.Write<float>(address + 12, right.y);
        }
    }

    uint32_t VpadButtons(const GamepadState& state) { return Map(state, &Mapping::vpad); }
    uint32_t ProButtons(const GamepadState& state) { return Map(state, &Mapping::pro); }

    Stick StickOf(int16_t x, int16_t y)
    {
        const float fx = float(x) / 32767, fy = float(y) / 32767, length = std::hypot(fx, fy);
        if (length <= DeadZone)
            return {};
        const float scale = std::min((length - DeadZone) / (1 - DeadZone), 1.0f) / length;
        return { std::clamp(fx * scale, -1.0f, 1.0f), std::clamp(fy * scale, -1.0f, 1.0f) };
    }

    void WriteVpad(uint32_t status, const GamepadState& state, const Touch& touch, uint32_t& held)
    {
        memset(g_memory.Translate(status), 0, VpadStatusSize);
        WriteButtons(status, VpadButtons(state), held);
        WriteSticks(status + 0x0C, state);
        // The motion sensors at rest, the GamePad held flat: gravity, no turn, the axes in place.
        g_memory.Write<float>(status + 0x20, -1.0f);
        g_memory.Write<float>(status + 0x28, 1.0f);
        for (uint32_t axis = 0; axis < 3; axis++)
            g_memory.Write<float>(status + 0x6C + axis * 16, 1.0f);
        for (uint32_t point : { 0x52u, 0x5Au, 0x62u }) // raw, then the two filtered ones
        {
            g_memory.Write<uint16_t>(status + point, touch.x);
            g_memory.Write<uint16_t>(status + point + 2, touch.y);
            g_memory.Write<uint16_t>(status + point + 4, touch.down ? 1 : 0);
            g_memory.Write<uint16_t>(status + point + 6, 0); // valid
        }
        g_memory.Write<uint8_t>(status + 0xA0, 0xFF); // the volume slider, all the way
        g_memory.Write<uint8_t>(status + 0xA1, 0xC0); // the battery, full
    }

    void WritePro(uint32_t status, const GamepadState& state, uint32_t& held)
    {
        memset(g_memory.Translate(status), 0, KpadStatusSize);
        g_memory.Write<uint8_t>(status + 0x5C, uint8_t(ProController));
        g_memory.Write<uint8_t>(status + 0x5F, 0x16); // the data's format: a Pro Controller's
        WriteButtons(status + 0x60, ProButtons(state), held);
        WriteSticks(status + 0x6C, state);
    }
}
