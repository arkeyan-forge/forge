#include "wii/remote.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace wii::remote
{
    namespace
    {
        void Put32(uint8_t* at, uint32_t value)
        {
            for (int i = 0; i < 4; i++)
                at[i] = uint8_t(value >> (24 - 8 * i));
        }
        void PutFloat(uint8_t* at, float value) { Put32(at, std::bit_cast<uint32_t>(value)); }

        float Stick(int16_t axis, bool invert = false)
        {
            constexpr float DeadZone = 0.2f;
            const float value = float(axis) / (axis < 0 ? 32768.0f : 32767.0f);
            const float magnitude = std::abs(value);
            if (magnitude <= DeadZone)
                return 0.0f;
            const float result = std::copysign((magnitude - DeadZone) / (1.0f - DeadZone), value);
            return invert ? -result : result;
        }

        float Trigger(int16_t axis) { return float(std::max<int16_t>(axis, 0)) / 32767.0f; }

        uint32_t ButtonNamed(char name)
        {
            switch (name)
            {
            case 'A': return button::A;
            case 'B': return button::B;
            case '1': return button::One;
            case '2': return button::Two;
            case '+': return button::Plus;
            case '-': return button::Minus;
            case 'H': return button::Home;
            case 'U': return button::Up;
            case 'D': return button::Down;
            case 'L': return button::Left;
            case 'R': return button::Right;
            default: return 0;
            }
        }

        // KPADStatus's fields the game reads: the buttons held, pressed and released since the last sample, the
        // accelerometer at rest (gravity along -Y, the remote held flat), the device and its error.
        namespace field
        {
            constexpr uint32_t Hold = 0x00, Trigger = 0x04, Release = 0x08, Acceleration = 0x0C,
                               AccelerationValue = 0x18;
            constexpr uint32_t DeviceType = 0x5C, Error = 0x5D;
            constexpr uint32_t ClassicHold = 0x60, ClassicTrigger = 0x64, ClassicRelease = 0x68;
            constexpr uint32_t LeftX = 0x6C, LeftY = 0x70, RightX = 0x74, RightY = 0x78;
            constexpr uint32_t LeftTrigger = 0x7C, RightTrigger = 0x80;
        }
    }

    bool ParseScript(const std::string& text, std::vector<Press>& out, std::string& error)
    {
        out.clear();
        size_t at = 0;
        while (at < text.size())
        {
            const size_t end = std::min(text.find(',', at), text.size());
            const std::string item = text.substr(at, end - at);
            at = end + 1;
            const size_t sign = item.find('@');
            if (sign == std::string::npos || sign == 0)
            {
                error = "no buttons@read in \"" + item + "\"";
                return false;
            }
            Press press;
            for (size_t i = 0; i < sign; i++)
            {
                const uint32_t bit = ButtonNamed(item[i]);
                if (bit == 0)
                {
                    error = std::string("unknown button '") + item[i] + "'";
                    return false;
                }
                press.buttons |= bit;
            }
            char* rest = nullptr;
            const char* number = item.c_str() + sign + 1;
            press.first = uint32_t(strtoul(number, &rest, 10));
            press.count = 1;
            if (rest == number)
            {
                error = "no read number in \"" + item + "\"";
                return false;
            }
            if (*rest == '+')
            {
                const char* count = rest + 1;
                press.count = uint32_t(strtoul(count, &rest, 10));
                if (rest == count || press.count == 0)
                {
                    error = "no count after '+' in \"" + item + "\"";
                    return false;
                }
            }
            if (*rest != '\0')
            {
                error = "unexpected \"" + std::string(rest) + "\" in \"" + item + "\"";
                return false;
            }
            out.push_back(press);
        }
        return true;
    }

    void Remote::SetHostGamepad(const Gamepad& gamepad)
    {
        std::lock_guard lock(m_gamepadMutex);
        m_gamepad = gamepad;
    }

    uint32_t Remote::DeviceType() const
    {
        std::lock_guard lock(m_gamepadMutex);
        return m_gamepad.connected ? 2 : 0;
    }

    void Remote::Sample(uint8_t* status)
    {
        Gamepad gamepad;
        {
            std::lock_guard lock(m_gamepadMutex);
            gamepad = m_gamepad;
        }
        uint32_t buttons = m_host.load(std::memory_order_relaxed);
        for (const Press& press : m_script)
            if (m_reads >= press.first && m_reads - press.first < press.count)
                buttons |= press.buttons;
        m_reads++;
        memset(status, 0, StatusSize);
        Put32(status + field::Hold, buttons);
        Put32(status + field::Trigger, buttons & ~m_held);
        Put32(status + field::Release, m_held & ~buttons);
        m_held = buttons;
        PutFloat(status + field::Acceleration + 4, -1.0f);
        PutFloat(status + field::AccelerationValue, 1.0f);
        status[field::DeviceType] = gamepad.connected ? 2 : 0;
        status[field::Error] = 0;
        uint32_t classicButtons = 0;
        if (gamepad.connected)
        {
            const float leftTrigger = Trigger(gamepad.leftTrigger), rightTrigger = Trigger(gamepad.rightTrigger);
            classicButtons = gamepad.buttons;
            if (leftTrigger > 0.5f)
                classicButtons |= classic::L;
            if (rightTrigger > 0.5f)
                classicButtons |= classic::R;
            Put32(status + field::ClassicHold, classicButtons);
            Put32(status + field::ClassicTrigger, classicButtons & ~m_classicHeld);
            Put32(status + field::ClassicRelease, m_classicHeld & ~classicButtons);
            PutFloat(status + field::LeftX, Stick(gamepad.leftX));
            PutFloat(status + field::LeftY, Stick(gamepad.leftY, true));
            PutFloat(status + field::RightX, Stick(gamepad.rightX));
            PutFloat(status + field::RightY, Stick(gamepad.rightY, true));
            PutFloat(status + field::LeftTrigger, leftTrigger);
            PutFloat(status + field::RightTrigger, rightTrigger);
        }
        m_classicHeld = classicButtons;
    }

    Remote& First()
    {
        static Remote& remote = *new Remote; // read by the guest's threads until the process ends
        return remote;
    }
}
