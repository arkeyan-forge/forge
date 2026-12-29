#pragma once

// An SDL gamepad as a host that reads it itself takes it (the Wii and the Android hosts), and as the Toy Box does: in
// the Xbox layout (host/input.h).
#include "host/input.h"
#include <SDL3/SDL_gamepad.h>
#include <algorithm>
#include <cstdlib>

namespace sdlpad
{
    struct Pad
    {
        bool connected = false;
        bool down[SDL_GAMEPAD_BUTTON_COUNT] = {};
        int16_t axis[SDL_GAMEPAD_AXIS_COUNT] = {};
    };

    // Adds what `gamepad` (null: nothing) holds to `pad`: its buttons, and each axis where it is pushed further.
    inline void Add(Pad& pad, SDL_Gamepad* gamepad)
    {
        if (gamepad == nullptr || !SDL_GamepadConnected(gamepad))
            return;
        pad.connected = true;
        for (int button = 0; button < SDL_GAMEPAD_BUTTON_COUNT; button++)
            pad.down[button] = pad.down[button] || SDL_GetGamepadButton(gamepad, SDL_GamepadButton(button));
        for (int axis = 0; axis < SDL_GAMEPAD_AXIS_COUNT; axis++)
        {
            const int16_t value = SDL_GetGamepadAxis(gamepad, SDL_GamepadAxis(axis));
            if (std::abs(int(value)) > std::abs(int(pad.axis[axis])))
                pad.axis[axis] = value;
        }
    }

    struct XboxButton
    {
        SDL_GamepadButton pad;
        uint16_t bit;
    };
    inline constexpr XboxButton XboxButtons[] = {
        { SDL_GAMEPAD_BUTTON_SOUTH, Button::A },
        { SDL_GAMEPAD_BUTTON_EAST, Button::B },
        { SDL_GAMEPAD_BUTTON_WEST, Button::X },
        { SDL_GAMEPAD_BUTTON_NORTH, Button::Y },
        { SDL_GAMEPAD_BUTTON_START, Button::Start },
        { SDL_GAMEPAD_BUTTON_BACK, Button::Back },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, Button::LeftThumb },
        { SDL_GAMEPAD_BUTTON_RIGHT_STICK, Button::RightThumb },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, Button::LeftShoulder },
        { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, Button::RightShoulder },
        { SDL_GAMEPAD_BUTTON_DPAD_UP, Button::DpadUp },
        { SDL_GAMEPAD_BUTTON_DPAD_DOWN, Button::DpadDown },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, Button::DpadLeft },
        { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Button::DpadRight },
        { SDL_GAMEPAD_BUTTON_GUIDE, Button::Home },
    };

    inline int16_t FlipY(int value) { return int16_t(std::clamp(-value, -32767, 32767)); }

    // The sticks' Y up, the triggers 0-255.
    inline GamepadState XboxState(const Pad& pad)
    {
        GamepadState state;
        for (const XboxButton& button : XboxButtons)
            if (pad.down[button.pad])
                state.buttons |= button.bit;
        state.leftTrigger = uint8_t(std::max(0, int(pad.axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER])) >> 7);
        state.rightTrigger = uint8_t(std::max(0, int(pad.axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER])) >> 7);
        state.thumbLX = pad.axis[SDL_GAMEPAD_AXIS_LEFTX];
        state.thumbLY = FlipY(pad.axis[SDL_GAMEPAD_AXIS_LEFTY]);
        state.thumbRX = pad.axis[SDL_GAMEPAD_AXIS_RIGHTX];
        state.thumbRY = FlipY(pad.axis[SDL_GAMEPAD_AXIS_RIGHTY]);
        return state;
    }

    // `pad` as the Toy Box leaves it to the game: `state` is what ToyboxFilterGamepad made of `physical`, the pad's own
    // (a shortcut being pressed is held back, a tap of it given back).
    inline void Apply(Pad& pad, const GamepadState& state, const GamepadState& physical)
    {
        for (const XboxButton& button : XboxButtons)
            pad.down[button.pad] = (state.buttons & button.bit) != 0;
        if (state.leftTrigger != physical.leftTrigger)
            pad.axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] = int16_t(state.leftTrigger * 32767 / 255);
        if (state.rightTrigger != physical.rightTrigger)
            pad.axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = int16_t(state.rightTrigger * 32767 / 255);
        if (state.thumbLX != physical.thumbLX || state.thumbLY != physical.thumbLY)
        {
            pad.axis[SDL_GAMEPAD_AXIS_LEFTX] = state.thumbLX;
            pad.axis[SDL_GAMEPAD_AXIS_LEFTY] = FlipY(state.thumbLY);
        }
        if (state.thumbRX != physical.thumbRX || state.thumbRY != physical.thumbRY)
        {
            pad.axis[SDL_GAMEPAD_AXIS_RIGHTX] = state.thumbRX;
            pad.axis[SDL_GAMEPAD_AXIS_RIGHTY] = FlipY(state.thumbRY);
        }
    }
}
