#include "host/active_device.h"

#include <cstdlib>

namespace activedevice
{
    bool PadHeld(const GamepadState& pad)
    {
        auto past = [](int value) { return std::abs(value) > DeadZone; };
        return pad.buttons != 0 || past(pad.thumbLX) || past(pad.thumbLY) || past(pad.thumbRX) || past(pad.thumbRY) ||
               pad.leftTrigger * 128 > DeadZone || pad.rightTrigger * 128 > DeadZone;
    }

    bool KeyboardKey(int scancode)
    {
        constexpr int A = 0x04, Application = 0x65, LeftCtrl = 0xE0, RightGui = 0xE7;
        return (scancode >= A && scancode <= Application) || (scancode >= LeftCtrl && scancode <= RightGui);
    }

    bool Arbiter::Update(bool keyboardHeld, bool padHeld, uint64_t nowMs)
    {
        const bool activeHeld = m_active == Device::Keyboard ? keyboardHeld : padHeld;
        const bool otherHeld = m_active == Device::Keyboard ? padHeld : keyboardHeld;
        const Device other = m_active == Device::Keyboard ? Device::Gamepad : Device::Keyboard;
        m_activeHeld = activeHeld;
        if (activeHeld)
        {
            m_used = true;
            m_lastHeldMs = nowMs;
            return false;
        }
        // A push read by both devices starts on one a frame before the other: the first keeps the player while held.
        if (otherHeld && MayTake(other, nowMs))
        {
            m_active = other;
            m_used = true;
            m_activeHeld = true;
            m_lastHeldMs = nowMs;
            return true;
        }
        return false;
    }
}
