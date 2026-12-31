#pragma once

#include "host/pad_map.h"
#include <array>
#include <string>

// Shared physical-pad shortcuts; no window, clock or device dependencies.
namespace toybox::pad
{
    inline constexpr uint64_t HoldForWheel = 250'000'000, TapLength = 120'000'000;
    enum Action
    {
        Wheel,
        Toybox,
        Menu,
        ToyboxAdd,
        ToyboxClear,
        ToyboxTakeOff,
        Screens,
        Count
    };
    inline constexpr const char* Lines[Count] = { "pad_wheel", "pad_toybox", "pad_menu", "pad_toybox_add",
        "pad_toybox_clear", "pad_toybox_takeoff", "pad_screens" };
    // The buttons a shortcut can use: g_padButtons, then "home", which no game reads and no remap moves.
    inline constexpr int HomeButton = PadButtonCount, ButtonCount = PadButtonCount + 1;
    int ButtonIndex(std::string_view name); // -1 when it is none
    bool Held(const GamepadState& physical, int button);
    // second < 0: `first` alone. first < 0: not bound ("none"), never for the wheel.
    struct Binding
    {
        int first = 9, second = -1;
        bool operator==(const Binding&) const = default;
    };
    struct Bindings
    {
        std::array<Binding, Count> buttons = { Binding{ 9, -1 }, Binding{ 9, 3 }, Binding{ 9, 8 }, Binding{ -1, -1 },
            Binding{ -1, -1 }, Binding{ -1, -1 }, Binding{ -1, -1 } };
        bool operator==(const Bindings&) const = default;
    };
    // Add, Clear, Take off and Change screens may be unbound by the player; the others always keep a binding in the menus.
    inline constexpr bool CanUnbind(int action) { return action >= ToyboxAdd; }
    Binding Parse(int action, std::string_view value);
    std::string Format(Binding binding);
    int Line(std::string_view name);
    enum class Context
    {
        Playing,
        Wheel,
        Overlay
    };
    struct Events
    {
        bool wheel = false, toybox = false, menu = false, add = false, clear = false, takeOff = false, screens = false;
        bool confirm = false; // the physical wheel button was released (also clears ownership after leaving the wheel)
        GamepadState hide, tap; // game-side buttons/triggers, after remapping
    };
    struct State
    {
        uint32_t previous = 0, used = 0;
        std::array<uint64_t, ButtonCount> down{}, tapUntil{};
        Events Step(const Bindings& bindings, const GamepadState& physical, const PadMap& map, uint64_t now,
            Context context = Context::Playing);
    };
}
