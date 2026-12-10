#pragma once

#include "host/input.h"
#include <cstdint>

// [input] device = auto with the keyboard and the first gamepad on one player: the last device used is the only one
// read, so a pad mapped to keys (Steam's Desktop layout, a key mapper) does not move twice (docs/runtime/xbox360/input.md).
namespace activedevice
{
    enum class Device : uint8_t
    {
        Keyboard,
        Gamepad
    };

    // How long the active device keeps the player after its last input before the other may take over.
    constexpr uint64_t HoldMs = 500;
    // A stick or a trigger past this counts as used (the stick's dead zone of an Xbox 360 pad is 7849).
    constexpr int DeadZone = 8000;

    // Whether a pad's physical state has a button held or a stick or trigger past the dead zone.
    bool PadHeld(const GamepadState& pad);

    // Whether a key press (`scancode`: an SDL_Scancode, the USB usage) is a typing keyboard's key: letters to the
    // keypad and the modifiers. A handheld's system or extra buttons (Back, Menu, unmapped: SDL_SCANCODE_UNKNOWN) and
    // media keys come as key presses too, while the player holds the pad.
    bool KeyboardKey(int scancode);

    class Arbiter
    {
    public:
        // `keyboardHeld`, `padHeld`: what each device holds this frame; `nowMs`: a steady clock. Returns true when the
        // active device changed.
        bool Update(bool keyboardHeld, bool padHeld, uint64_t nowMs);
        Device Active() const { return m_active; }
        // Whether the active device held something at the last Update.
        bool ActiveHeld() const { return m_activeHeld; }
        // Whether an input of `device` now (a key tap, a button between frames) may be taken as the device in use.
        bool MayTake(Device device, uint64_t nowMs) const
        {
            return device == m_active || !m_used || nowMs - m_lastHeldMs >= HoldMs;
        }

    private:
        Device m_active = Device::Keyboard;
        bool m_used = false;
        bool m_activeHeld = false;
        uint64_t m_lastHeldMs = 0;
    };
}
