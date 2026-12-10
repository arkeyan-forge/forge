#pragma once

// On-screen touch buttons (docs/runtime/xbox360/input.md, "Touch"): Player 1's pad drawn over the game for a phone or a
// tablet with no controller. The controls are the game's own actions (game::Adapter::inputRows), one per distinct action,
// plus the left stick (and the right one when the game has actions on it) and a button that opens the Toy Box. Fingers are
// in Toy Box canvas pixels (toybox/look.h). No SDL, no game data.
#include "host/commands.h"
#include "host/input.h"
#include <cstdint>
#include <span>
#include <vector>

namespace touch
{
    // [input] touch=0|1 (off by default), touch_size=50..150 and touch_opacity=10..100 (percent), touch_stick=floating|fixed.
    struct Settings
    {
        bool enabled = false;
        int size = 100;
        int opacity = 50;
        bool fixedStick = false;
    };

    enum class Kind : uint8_t
    {
        Button,
        LeftStick,
        RightStick,
        Toybox,
    };

    struct Control
    {
        Kind kind = Kind::Button;
        int pad = -1; // Button: its index in g_padButtons (host/pad_map.h)
        float x = 0, y = 0, radius = 0;
    };

    // The controls of a game's actions on a canvas `height` high (1280 wide).
    std::vector<Control> Layout(std::span<const commands::Row> rows, float height, int size);

    // The letters drawn on a Button control ("A", "LT").
    const char* Label(const Control& control);

    class Pad
    {
    public:
        void Configure(const Settings& settings, std::span<const commands::Row> rows, float height);
        bool Enabled() const { return m_settings.enabled; }
        const Settings& Config() const { return m_settings; }

        // A finger down: true when a control takes it (the touch is not a pointer click then). The floating stick takes
        // the left half in menus too: the right half off the buttons points there.
        bool Down(uint64_t finger, float x, float y);
        void Move(uint64_t finger, float x, float y);
        void Up(uint64_t finger);
        // Whether a touch at this point would be taken (for the pointer event SDL makes of it, which comes first).
        bool Takes(float x, float y) const;
        // A pad button or a key was used: the controls hide, and release, until the next touch.
        void Hide();
        bool Shown() const { return m_settings.enabled && m_shown; }

        // The state the controls hold, to merge with Player 1's.
        GamepadState State() const;
        // The Toy Box button was tapped since the last call.
        bool TakeToybox();
        // Something drawn changed since the last call.
        bool TakeChanged();

        const std::vector<Control>& Controls() const { return m_controls; }
        bool Held(size_t control) const;
        // Where a stick's knob is drawn: its centre (the floating stick's where the thumb landed) and offset.
        void Stick(size_t control, float& x, float& y, float& dx, float& dy) const;

    private:
        static constexpr int MaxFingers = 10;
        struct Finger
        {
            uint64_t id = 0;
            int control = -1; // -1: free
            float x0 = 0, y0 = 0, x = 0, y = 0; // where it landed, where it is
        };
        int Hit(float x, float y) const;
        Finger* Find(uint64_t id);

        Settings m_settings;
        std::vector<Control> m_controls;
        Finger m_fingers[MaxFingers];
        bool m_shown = true;
        bool m_toybox = false;
        bool m_changed = true;
    };

    // The game's touch controls (main loop and Toy Box drawing, main thread).
    Pad& Current();
}
