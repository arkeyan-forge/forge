#include "host/toybox/pad_bindings.h"

namespace toybox::pad
{
    namespace
    {
        const char* ButtonName(int button) { return button == HomeButton ? "home" : g_padButtons[button]; }
        uint16_t ButtonMask(int button) { return button == HomeButton ? Button::Home : PadButtonMask(button); }
    }

    int ButtonIndex(std::string_view name)
    {
        return name == ButtonName(HomeButton) ? HomeButton : PadButtonIndex(name);
    }

    bool Held(const GamepadState& physical, int button)
    {
        constexpr uint8_t TriggerPressed = 30;
        return button == 6   ? physical.leftTrigger > TriggerPressed
               : button == 7 ? physical.rightTrigger > TriggerPressed
                             : (physical.buttons & ButtonMask(button)) != 0;
    }

    Binding Parse(int action, std::string_view value)
    {
        const Binding fallback = Bindings{}.buttons[size_t(action)];
        if (action != Wheel && value == "none")
            return Binding{ -1, -1 };
        const size_t plus = action == Wheel ? std::string_view::npos : value.find('+');
        const int first = ButtonIndex(value.substr(0, plus));
        if (first < 0 || plus == std::string_view::npos)
            return first < 0 ? fallback : Binding{ first, -1 };
        const int second = ButtonIndex(value.substr(plus + 1));
        return second < 0 || first == second ? fallback : Binding{ first, second };
    }

    std::string Format(Binding binding)
    {
        if (binding.first < 0)
            return "none";
        std::string text = ButtonName(binding.first);
        if (binding.second >= 0)
            text += std::string("+") + ButtonName(binding.second);
        return text;
    }

    int Line(std::string_view name)
    {
        for (int action = 0; action < Count; ++action)
            if (name == Lines[action])
                return action;
        return -1;
    }

    namespace
    {
        uint32_t Bit(int button) { return 1u << button; }
        void Add(GamepadState& state, int button)
        {
            if (button == 6)
                state.leftTrigger = 255;
            else if (button == 7)
                state.rightTrigger = 255;
            else
                state.buttons |= ButtonMask(button);
        }

        // The button the game gets for a physical one, -1 when it is turned off.
        int Target(const PadMap& map, int button) { return button == HomeButton ? button : map.target[button]; }

        // The Toy Box's screens read these buttons themselves, after remapping (host/toybox.cpp).
        bool OverlayReads(const PadMap& map, int button)
        {
            constexpr uint16_t Read = Button::A | Button::B | Button::X | Button::Y | Button::Start |
                                      Button::LeftShoulder | Button::RightShoulder | Button::DpadUp | Button::DpadDown |
                                      Button::DpadLeft | Button::DpadRight;
            return (ButtonMask(Target(map, button)) & Read) != 0;
        }
    }

    Events State::Step(
        const Bindings& bindings, const GamepadState& physical, const PadMap& map, uint64_t now, Context context)
    {
        Events event;
        // `starts`: the buttons that also start something else while held (the wheel, a combination).
        uint32_t held = 0, reserved = 0, hidden = 0, starts = Bit(bindings.buttons[Wheel].first);
        for (int button = 0; button < ButtonCount; ++button)
            if (Held(physical, button))
                held |= Bit(button);
        const uint32_t pressed = held & ~previous, released = previous & ~held;
        for (const Binding& binding : bindings.buttons)
        {
            if (binding.first < 0)
                continue;
            reserved |= Bit(binding.first);
            if (binding.second >= 0)
                starts |= Bit(binding.first);
            if (held & Bit(binding.first))
                hidden |= Bit(binding.second < 0 ? binding.first : binding.second);
        }
        hidden |= reserved & held;
        for (int button = 0; button < ButtonCount; ++button)
            if (pressed & Bit(button))
            {
                down[size_t(button)] = now;
                used &= ~Bit(button);
            }

        const bool playing = context == Context::Playing;
        const auto fires = [&](const Binding& binding) {
            const uint32_t first = Bit(binding.first);
            // Once used, a first button cannot open again until released, but the close chord can still be used inside
            // an overlay.
            if (binding.second >= 0)
                return (held & first) && (pressed & Bit(binding.second)) && (!playing || !(used & first));
            if (!playing)
                return (pressed & first) && !OverlayReads(map, binding.first);
            // A lone button that also starts something else waits for its release: nothing else took it.
            return (starts & first) ? (released & first) && !(used & first) : (pressed & first) != 0;
        };
        // Chords win over a lone button, and both over a wheel hold sampled on the same frame.
        // Add, Clear, Take off and Change screens act on the game: only while it plays.
        int fired = -1;
        for (const bool chords : { true, false })
            for (int action = Toybox; action < Count && fired < 0; ++action)
            {
                const Binding& binding = bindings.buttons[size_t(action)];
                if (binding.first >= 0 && (binding.second >= 0) == chords && (playing || !CanUnbind(action)) &&
                    fires(binding))
                    fired = action;
            }
        event.toybox = fired == Toybox;
        event.menu = fired == Menu;
        event.add = fired == ToyboxAdd;
        event.clear = fired == ToyboxClear;
        event.takeOff = fired == ToyboxTakeOff;
        event.screens = fired == Screens;
        if (fired >= 0)
            used |= held & reserved;
        const int wheel = bindings.buttons[Wheel].first;
        if (playing && fired < 0 && (held & Bit(wheel)) && !(used & Bit(wheel)) &&
            now - down[size_t(wheel)] >= HoldForWheel)
        {
            event.wheel = true;
            used |= held & reserved;
        }
        event.confirm = (released & Bit(wheel)) != 0;
        for (int button = 0; button < ButtonCount; ++button)
        {
            const uint32_t bit = Bit(button);
            if ((released & reserved & bit) && !(used & bit) && playing)
                tapUntil[size_t(button)] = now + TapLength;
            if (!playing || event.wheel || fired >= 0)
                tapUntil[size_t(button)] = 0;
            const int target = Target(map, button);
            if (target < 0) // turned off: no job to hide or give back
                continue;
            if (hidden & bit)
                Add(event.hide, target);
            if (now < tapUntil[size_t(button)])
                Add(event.tap, target);
        }
        if (!playing)
            used |= held & reserved;
        previous = held;
        return event;
    }
}
