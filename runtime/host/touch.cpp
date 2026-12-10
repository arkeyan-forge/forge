#include "host/touch.h"
#include "host/pad_map.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace touch
{
    namespace
    {
        constexpr float Width = 1280, Margin = 40;
        constexpr const char* Labels[PadButtonCount] = { "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "START", "BACK",
            "LS", "RS", "UP", "DOWN", "LEFT", "RIGHT" };
        constexpr int A = 0, B = 1, X = 2, Y = 3, LB = 4, RB = 5, LT = 6, RT = 7, Start = 8, Back = 9;

        // A Button control's reach is a little wider than its circle; a stick's wider still, for a thumb that drifts.
        float Reach(const Control& control) { return control.radius * (control.kind == Kind::Button ? 1.15f : 1.5f); }
    }

    std::vector<Control> Layout(std::span<const commands::Row> rows, float height, int size)
    {
        // The game's pad buttons, one per action: a second button on an action already placed is left out.
        bool used[PadButtonCount] = {};
        bool rightStick = false;
        for (size_t i = 0; i < rows.size(); i++)
        {
            const std::string_view action = rows[i].action;
            rightStick |= action.starts_with("right_");
            const int pad = rows[i].pad != nullptr ? PadButtonIndex(rows[i].pad) : -1;
            const bool repeat = std::any_of(rows.begin(), rows.begin() + ptrdiff_t(i), [&](const commands::Row& row) {
                return row.pad != nullptr && std::string_view(row.label) == rows[i].label;
            });
            if (pad >= 0 && !repeat)
                used[pad] = true;
        }

        const float k = float(std::clamp(size, 50, 150)) / 100;
        const float face = 56 * k, spread = face * 1.5f, shoulder = 42 * k, small = 34 * k, stick = 110 * k;
        const float faceX = Width - Margin - face - spread, faceY = height - Margin - face - spread;
        std::vector<Control> controls;
        controls.push_back({ Kind::LeftStick, -1, Margin + stick + 20, height - Margin - stick, stick });
        if (rightStick)
            controls.push_back(
                { Kind::RightStick, -1, faceX - spread - face - stick - 30, height - Margin - stick, stick });
        for (int pad = 0; pad < PadButtonCount; pad++)
        {
            if (!used[pad])
                continue;
            Control control{ Kind::Button, pad, 0, 0, face };
            switch (pad)
            {
            case A: control.x = faceX, control.y = faceY + spread; break;
            case B: control.x = faceX + spread, control.y = faceY; break;
            case X: control.x = faceX - spread, control.y = faceY; break;
            case Y: control.x = faceX, control.y = faceY - spread; break;
            case LT: control.x = Margin + shoulder, control.y = Margin + shoulder, control.radius = shoulder; break;
            case LB:
                control.x = Margin + shoulder * 3.4f, control.y = Margin + shoulder, control.radius = shoulder;
                break;
            case RT:
                control.x = Width - Margin - shoulder, control.y = Margin + shoulder, control.radius = shoulder;
                break;
            case RB:
                control.x = Width - Margin - shoulder * 3.4f, control.y = Margin + shoulder, control.radius = shoulder;
                break;
            case Back: control.x = Width / 2 - small * 2.6f, control.y = Margin + small, control.radius = small; break;
            case Start: control.x = Width / 2 + small * 2.6f, control.y = Margin + small, control.radius = small; break;
            default: continue; // the sticks' clicks and the d-pad: no game's actions use them
            }
            controls.push_back(control);
        }
        // Row order: the buttons as the game lists them.
        std::stable_sort(controls.begin(), controls.end(), [&](const Control& a, const Control& b) {
            auto rank = [&](const Control& c) {
                if (c.kind != Kind::Button)
                    return -1;
                for (size_t i = 0; i < rows.size(); i++)
                    if (rows[i].pad != nullptr && PadButtonIndex(rows[i].pad) == c.pad)
                        return int(i);
                return int(rows.size());
            };
            return rank(a) < rank(b);
        });
        controls.push_back({ Kind::Toybox, -1, Width / 2, Margin + small, small });
        return controls;
    }

    const char* Label(const Control& control)
    {
        return control.kind == Kind::Button && control.pad >= 0 && control.pad < PadButtonCount ? Labels[control.pad]
                                                                                                : "";
    }

    void Pad::Configure(const Settings& settings, std::span<const commands::Row> rows, float height)
    {
        m_settings = settings;
        m_controls = Layout(rows, height, settings.size);
        for (Finger& finger : m_fingers)
            finger = {};
        m_changed = true;
    }

    int Pad::Hit(float x, float y) const
    {
        int best = -1;
        float bestRatio = 1;
        for (size_t i = 0; i < m_controls.size(); i++)
        {
            const Control& control = m_controls[i];
            if (control.kind == Kind::LeftStick && !m_settings.fixedStick)
                continue;
            const float ratio = std::hypot(x - control.x, y - control.y) / Reach(control);
            if (ratio <= bestRatio)
            {
                best = int(i);
                bestRatio = ratio;
            }
        }
        if (best < 0 && !m_settings.fixedStick && x < Width / 2)
            return 0; // the floating stick: anywhere free on the left half
        return best;
    }

    Pad::Finger* Pad::Find(uint64_t id)
    {
        for (Finger& finger : m_fingers)
            if (finger.control >= 0 && finger.id == id)
                return &finger;
        return nullptr;
    }

    bool Pad::Takes(float x, float y) const { return m_settings.enabled && Hit(x, y) >= 0; }

    bool Pad::Down(uint64_t finger, float x, float y)
    {
        if (!m_settings.enabled)
            return false;
        if (!m_shown)
        {
            m_shown = true;
            m_changed = true;
        }
        const int control = Hit(x, y);
        Finger* slot =
            std::find_if(std::begin(m_fingers), std::end(m_fingers), [](const Finger& f) { return f.control < 0; });
        if (control < 0 || slot == std::end(m_fingers) || Find(finger) != nullptr)
            return control >= 0;
        *slot = { finger, control, x, y, x, y };
        if (m_controls[size_t(control)].kind == Kind::Toybox)
            m_toybox = true;
        m_changed = true;
        return true;
    }

    void Pad::Move(uint64_t finger, float x, float y)
    {
        Finger* held = Find(finger);
        if (held == nullptr)
            return;
        held->x = x;
        held->y = y;
        // shortcut: a moving stick redraws the whole Toy Box canvas each frame; give the controls a texture of their own if
        // that costs frames on a phone.
        m_changed |= m_controls[size_t(held->control)].kind != Kind::Button;
    }

    void Pad::Up(uint64_t finger)
    {
        if (Finger* held = Find(finger))
        {
            *held = {};
            m_changed = true;
        }
    }

    void Pad::Hide()
    {
        if (!m_shown)
            return;
        m_shown = false;
        for (Finger& finger : m_fingers)
            finger = {};
        m_changed = true;
    }

    bool Pad::Held(size_t control) const
    {
        return std::any_of(std::begin(m_fingers), std::end(m_fingers),
            [&](const Finger& finger) { return finger.control == int(control); });
    }

    void Pad::Stick(size_t control, float& x, float& y, float& dx, float& dy) const
    {
        const Control& stick = m_controls[control];
        x = stick.x;
        y = stick.y;
        dx = dy = 0;
        for (const Finger& finger : m_fingers)
        {
            if (finger.control != int(control))
                continue;
            if (stick.kind == Kind::LeftStick && !m_settings.fixedStick)
            {
                x = finger.x0;
                y = finger.y0;
            }
            dx = finger.x - x;
            dy = finger.y - y;
            const float length = std::hypot(dx, dy);
            if (length > stick.radius)
            {
                dx *= stick.radius / length;
                dy *= stick.radius / length;
            }
        }
    }

    GamepadState Pad::State() const
    {
        GamepadState state;
        for (const Finger& finger : m_fingers)
        {
            if (finger.control < 0)
                continue;
            const Control& control = m_controls[size_t(finger.control)];
            if (control.kind == Kind::Button)
            {
                if (control.pad == LT)
                    state.leftTrigger = 255;
                else if (control.pad == RT)
                    state.rightTrigger = 255;
                else
                    state.buttons |= PadButtonMask(control.pad);
            }
            else if (control.kind == Kind::LeftStick || control.kind == Kind::RightStick)
            {
                float x = 0, y = 0, dx = 0, dy = 0;
                Stick(size_t(finger.control), x, y, dx, dy);
                const auto axis = [&](float d) { return int16_t(std::lround(d / control.radius * 32767)); };
                (control.kind == Kind::LeftStick ? state.thumbLX : state.thumbRX) = axis(dx);
                (control.kind == Kind::LeftStick ? state.thumbLY : state.thumbRY) = axis(-dy); // the screen's y is down
            }
        }
        return state;
    }

    bool Pad::TakeToybox() { return std::exchange(m_toybox, false); }

    bool Pad::TakeChanged() { return std::exchange(m_changed, false); }

    Pad& Current()
    {
        static Pad pad;
        return pad;
    }
}
