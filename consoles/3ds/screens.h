#pragma once

// Where the console's two screens go in the window, and the pad as the console's inputs (docs/runtime/3ds/screens.md).
#include "host.h"
#include "host/commands.h"
#include "host/input.h"
#include "host/screen_places.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ctr::screens
{
    constexpr float TopAspect = 400.0f / 240.0f, BottomAspect = 320.0f / 240.0f;
    constexpr float WidestAspect = 2.4f; // the 21:9 monitors'; a wider window has bars

    // How much longer than the console's the top screen's view is, to fill a window of this shape.
    inline float Widen(uint32_t width, uint32_t height, bool wide)
    {
        if (!wide || width == 0 || height == 0)
            return 1;
        return std::clamp(float(width) / float(height), TopAspect, WidestAspect) / TopAspect;
    }

    inline secondscreen::Placement Place(
        uint32_t width, uint32_t height, float widen, const secondscreen::Options& options)
    {
        return secondscreen::Place(width, height, TopAspect * widen, BottomAspect, options, false);
    }

    // By their places: the bottom button is the console's B, the right one its A.
    inline uint32_t Buttons(const GamepadState& pad)
    {
        struct Pair
        {
            uint16_t from;
            uint32_t to;
        };
        static constexpr Pair Pairs[] = { { Button::B, ButtonA }, { Button::A, ButtonB }, { Button::Y, ButtonX },
            { Button::X, ButtonY }, { Button::LeftShoulder, ButtonL }, { Button::RightShoulder, ButtonR },
            { Button::Start, ButtonStart }, { Button::Back, ButtonSelect }, { Button::DpadUp, ButtonUp },
            { Button::DpadDown, ButtonDown }, { Button::DpadLeft, ButtonLeft }, { Button::DpadRight, ButtonRight } };
        uint32_t buttons = 0;
        for (const Pair& pair : Pairs)
            if (pad.buttons & pair.from)
                buttons |= pair.to;
        return buttons;
    }
    // The F3 menu's Commands page, for every game: the console's buttons, whose places are the pad's.
    constexpr commands::Row Commands[] = {
        { "left_up", "Move up", "Haut", nullptr },
        { "left_down", "Move down", "Bas", nullptr },
        { "left_left", "Move left", "Gauche", nullptr },
        { "left_right", "Move right", "Droite", nullptr },
        { "b", "A button (right)", "Bouton A (droite)", "b" },
        { "a", "B button (bottom)", "Bouton B (bas)", "a" },
        { "y", "X button (top)", "Bouton X (haut)", "y" },
        { "x", "Y button (left)", "Bouton Y (gauche)", "x" },
        { "lb", "L button", "Bouton L", "lb" },
        { "rb", "R button", "Bouton R", "rb" },
        { "lt", "Change screens", "Changer d'écran", "lt" },
        { "rt", "Touch the bottom screen", "Toucher l'écran du bas", "rt" },
        { "back", "Select", "Select", "back" },
        { "start", "Start", "Start", "start" },
    };

    constexpr int32_t CircleReach = 156;
    inline int32_t Circle(int16_t axis) { return std::clamp(axis * CircleReach / 32000, -CircleReach, CircleReach); }

    // A finger moved by the right stick over the bottom screen, down while the stick or the right trigger is pressed.
    struct Cursor
    {
        float x = 160, y = 120;
        bool down = false;
        float shown = 0; // seconds left on screen

        void Update(const GamepadState& pad, float seconds)
        {
            constexpr float DeadZone = 0.2f, Speed = 260; // pixels a second, the stick all the way
            constexpr float Stays = 2.5f;
            const float h = float(pad.thumbRX) / 32767, v = float(pad.thumbRY) / 32767, reach = std::hypot(h, v);
            down = (pad.buttons & Button::RightThumb) != 0 || pad.rightTrigger > 100;
            shown = std::max(shown - seconds, 0.0f);
            if (reach > DeadZone)
            {
                // Slow near the centre, to aim.
                const float pushed = std::min((reach - DeadZone) / (1 - DeadZone), 1.0f);
                const float step = pushed * pushed * Speed * seconds / reach;
                x = std::clamp(x + h * step, 0.0f, 319.0f);
                y = std::clamp(y - v * step, 0.0f, 239.0f);
            }
            if (reach > DeadZone || down)
                shown = Stays;
        }
    };
}
