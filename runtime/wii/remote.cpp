#include "wii/remote.h"
#include <algorithm>
#include <bit>
#include <charconv>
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

        uint32_t ClassicButtonNamed(char name)
        {
            switch (name)
            {
            case 'A': return classic::A;
            case 'B': return classic::B;
            case 'X': return classic::X;
            case 'Y': return classic::Y;
            case 'L': return classic::L;
            case 'R': return classic::R;
            case 'l': return classic::ZL;
            case 'r': return classic::ZR;
            case '+': return classic::Plus;
            case '-': return classic::Minus;
            case 'H': return classic::Home;
            case 'U': return classic::Up;
            case 'D': return classic::Down;
            case '<': return classic::Left;
            case '>': return classic::Right;
            default: return 0;
            }
        }

        bool ReadInterval(const std::string& item, size_t sign, uint32_t& first, uint32_t& count, std::string& error)
        {
            const char* end = item.data() + item.size();
            const auto read = std::from_chars(item.data() + sign + 1, end, first);
            if (read.ec != std::errc{})
            {
                error = "invalid read number in \"" + item + "\"";
                return false;
            }
            const char* rest = read.ptr;
            count = 1;
            if (rest != end && *rest == '+')
            {
                const auto duration = std::from_chars(rest + 1, end, count);
                if (duration.ec != std::errc{} || count == 0)
                {
                    error = "invalid count after '+' in \"" + item + "\"";
                    return false;
                }
                rest = duration.ptr;
            }
            if (rest != end)
            {
                error = "unexpected \"" + std::string(rest, end) + "\" in \"" + item + "\"";
                return false;
            }
            return true;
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

    KeyboardClassic KeyboardToClassic(const Keyboard& keys)
    {
        struct Key
        {
            bool Keyboard::* down;
            uint32_t bit;
        };
        static constexpr Key Keys[] = {
            { &Keyboard::up, classic::Up },
            { &Keyboard::down, classic::Down },
            { &Keyboard::left, classic::Left },
            { &Keyboard::right, classic::Right },
            { &Keyboard::enter, classic::A },
            { &Keyboard::backspace, classic::B },
            { &Keyboard::x, classic::X },
            { &Keyboard::y, classic::Y },
            { &Keyboard::q, classic::L },
            { &Keyboard::e, classic::R },
            { &Keyboard::z, classic::ZL },
            { &Keyboard::c, classic::ZR },
            { &Keyboard::equals, classic::Plus },
            { &Keyboard::minus, classic::Minus },
            { &Keyboard::h, classic::Home },
        };
        KeyboardClassic result;
        for (const Key& key : Keys)
            if (keys.*key.down)
                result.buttons |= key.bit;
        result.leftX = float(keys.right) - float(keys.left);
        result.leftY = float(keys.up) - float(keys.down);
        if (result.leftX != 0.0f && result.leftY != 0.0f)
        {
            const float diagonal = 1.0f / std::sqrt(2.0f);
            result.leftX *= diagonal;
            result.leftY *= diagonal;
        }
        result.leftTrigger = keys.q ? 1.0f : 0.0f;
        result.rightTrigger = keys.e ? 1.0f : 0.0f;
        return result;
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

    bool ParseClassicScript(const std::string& text, std::vector<ClassicPress>& out, std::string& error)
    {
        out.clear();
        size_t at = 0;
        while (at < text.size())
        {
            const size_t end = std::min(text.find(',', at), text.size());
            const std::string item = text.substr(at, end - at);
            const size_t sign = item.find('@');
            if (sign == std::string::npos || sign == 0)
            {
                error = "no buttons or axis@read in \"" + item + "\"";
                return false;
            }
            ClassicPress press;
            const std::string what = item.substr(0, sign);
            if (what.find('=') != std::string::npos)
            {
                if (what.starts_with("lx="))
                    press.axis = StickAxis::LeftX;
                else if (what.starts_with("ly="))
                    press.axis = StickAxis::LeftY;
                else if (what.starts_with("rx="))
                    press.axis = StickAxis::RightX;
                else if (what.starts_with("ry="))
                    press.axis = StickAxis::RightY;
                else
                {
                    error = "unknown axis in \"" + item + "\"";
                    return false;
                }
                const std::string value = what.substr(3);
                char* rest = nullptr;
                press.value = strtof(value.c_str(), &rest);
                if (value.empty() || value.find_first_not_of("0123456789.+-eE") != std::string::npos ||
                    rest != value.c_str() + value.size() || !std::isfinite(press.value) || press.value < -1.0f ||
                    press.value > 1.0f)
                {
                    error = "invalid axis value in \"" + item + "\" (expected -1..1)";
                    return false;
                }
            }
            else
            {
                for (const char name : what)
                {
                    const uint32_t bit = ClassicButtonNamed(name);
                    if (bit == 0)
                    {
                        error = std::string("unknown button '") + name + "'";
                        return false;
                    }
                    press.buttons |= bit;
                }
            }
            if (!ReadInterval(item, sign, press.first, press.count, error))
                return false;
            out.push_back(press);
            if (end == text.size())
                break;
            at = end + 1;
            if (at == text.size())
            {
                error = "no item after ','";
                return false;
            }
        }
        return true;
    }

    void Remote::SetHostGamepad(const Gamepad& gamepad)
    {
        std::lock_guard lock(m_inputMutex);
        m_gamepad = gamepad;
    }

    void Remote::SetHostKeyboard(const KeyboardClassic& keyboard)
    {
        std::lock_guard lock(m_inputMutex);
        m_keyboard = keyboard;
    }

    void Remote::SetClassicScript(std::vector<ClassicPress> presses)
    {
        std::lock_guard lock(m_inputMutex);
        m_classicScript = std::move(presses);
    }

    void Remote::Sample(uint8_t* status)
    {
        Gamepad gamepad;
        KeyboardClassic keyboard;
        uint32_t scriptedButtons = 0;
        float leftX = 0.0f, leftY = 0.0f, rightX = 0.0f, rightY = 0.0f;
        {
            std::lock_guard lock(m_inputMutex);
            gamepad = m_gamepad;
            keyboard = m_keyboard;
            leftX = keyboard.leftX;
            leftY = keyboard.leftY;
            if (gamepad.connected)
            {
                const float hostX = Stick(gamepad.leftX), hostY = Stick(gamepad.leftY, true);
                if (hostX != 0.0f)
                    leftX = hostX;
                if (hostY != 0.0f)
                    leftY = hostY;
                rightX = Stick(gamepad.rightX);
                rightY = Stick(gamepad.rightY, true);
            }
            for (const ClassicPress& press : m_classicScript)
            {
                if (m_reads < press.first || m_reads - press.first >= press.count)
                    continue;
                scriptedButtons |= press.buttons;
                switch (press.axis)
                {
                case StickAxis::None: break;
                case StickAxis::LeftX: leftX = press.value; break;
                case StickAxis::LeftY: leftY = press.value; break;
                case StickAxis::RightX: rightX = press.value; break;
                case StickAxis::RightY: rightY = press.value; break;
                }
            }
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
        status[field::DeviceType] = uint8_t(DeviceType());
        status[field::Error] = 0;
        float leftTrigger = std::max(keyboard.leftTrigger, gamepad.connected ? Trigger(gamepad.leftTrigger) : 0.0f);
        float rightTrigger = std::max(keyboard.rightTrigger, gamepad.connected ? Trigger(gamepad.rightTrigger) : 0.0f);
        if ((scriptedButtons & classic::L) != 0)
            leftTrigger = 1.0f;
        if ((scriptedButtons & classic::R) != 0)
            rightTrigger = 1.0f;
        uint32_t classicButtons = keyboard.buttons | scriptedButtons | (gamepad.connected ? gamepad.buttons : 0);
        if (leftTrigger > 0.5f)
            classicButtons |= classic::L;
        if (rightTrigger > 0.5f)
            classicButtons |= classic::R;
        Put32(status + field::ClassicHold, classicButtons);
        Put32(status + field::ClassicTrigger, classicButtons & ~m_classicHeld);
        Put32(status + field::ClassicRelease, m_classicHeld & ~classicButtons);
        PutFloat(status + field::LeftX, leftX);
        PutFloat(status + field::LeftY, leftY);
        PutFloat(status + field::RightX, rightX);
        PutFloat(status + field::RightY, rightY);
        PutFloat(status + field::LeftTrigger, leftTrigger);
        PutFloat(status + field::RightTrigger, rightTrigger);
        m_classicHeld = classicButtons;
    }

    Remote& First()
    {
        static Remote& remote = *new Remote; // read by the guest's threads until the process ends
        return remote;
    }
}
