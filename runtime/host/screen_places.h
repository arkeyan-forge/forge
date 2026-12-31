#pragma once

// Where a console's two screens go: in the game's window, or the second one in a window of its own
// (docs/runtime/host/second_screen.md). Pure functions, no SDL (second_screen.cpp applies them).
#include "gpu/present_rect.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <span>
#include <string>
#include <string_view>

namespace secondscreen
{
    enum class View : uint32_t
    {
        Inset,   // the second screen in a corner of the first
        Swapped, // the first in a corner of the second
        Hidden,  // the first alone
        Window,  // the second in a window of its own
    };
    constexpr const char* ViewNames[] = { "inset", "swapped", "top", "window" }; // [<game>.video] screens
    constexpr View Named(std::string_view name, View otherwise)
    {
        for (size_t i = 0; i < std::size(ViewNames); i++)
            if (name == ViewNames[i])
                return View(i);
        return otherwise;
    }
    // "Change screens" goes round: beside the first, large, hidden. `beside` is Inset or Window, whichever the player
    // had last: a window never opens for one who did not choose it.
    constexpr View Next(View view, View beside)
    {
        return view == View::Swapped ? View::Hidden : view == View::Hidden ? beside : View::Swapped;
    }

    struct Options
    {
        View view = View::Inset;
        bool left = false, above = false; // the inset's corner: the bottom right one
        uint32_t size = 25;               // its height, a percentage of the window's
    };
    // The launcher's words: "bottom_right", "bottom_left", "top_right", "top_left".
    inline void SetCorner(Options& options, std::string_view corner)
    {
        options.left = corner.ends_with("left");
        options.above = corner.starts_with("top");
    }

    using Rect = gpu::presentrect::Rect;
    inline Rect Fit(uint32_t width, uint32_t height, float aspect, bool fill = false)
    {
        return gpu::presentrect::Fit(uint32_t(std::lround(aspect * 6000)), 6000, width, height, fill);
    }

    struct Placement
    {
        Rect first{}, second{}; // no width: not shown
    };
    // `fill`: the first screen covers a taller window (gpu/present_rect.h).
    inline Placement Place(
        uint32_t width, uint32_t height, float firstAspect, float secondAspect, const Options& options, bool fill)
    {
        const auto inset = [&](float aspect) {
            const uint32_t high = height * std::clamp(options.size, 10u, 50u) / 100,
                           wide = std::min(uint32_t(std::lround(float(high) * aspect)), width);
            const int32_t margin = int32_t(height / 40);
            return Rect{ options.left ? margin : int32_t(width - wide) - margin,
                options.above ? margin : int32_t(height - high) - margin, wide, high };
        };
        if (options.view == View::Swapped)
            return { inset(firstAspect), Fit(width, height, secondAspect) };
        return { Fit(width, height, firstAspect, fill), options.view == View::Inset ? inset(secondAspect) : Rect{} };
    }

    // The second screen's own window, on the desktop: its inside, without the title bar.
    struct Frame
    {
        int x = 0, y = 0, width = 0, height = 0; // no width: none
        bool operator==(const Frame&) const = default;
    };
    constexpr int SmallestHeight = 120;

    // "<x>,<y>,<width>x<height>" ([<game>.video] screens_window).
    inline std::string Format(const Frame& frame)
    {
        return std::to_string(frame.x) + "," + std::to_string(frame.y) + "," + std::to_string(frame.width) + "x" +
               std::to_string(frame.height);
    }
    inline Frame ParseFrame(const std::string& text)
    {
        Frame frame;
        char more = 0;
        constexpr int Far = 1 << 20;
        if (sscanf(text.c_str(), "%d,%d,%dx%d%c", &frame.x, &frame.y, &frame.width, &frame.height, &more) != 4 ||
            frame.width < 1 || frame.height < SmallestHeight || frame.width > Far || frame.height > Far ||
            std::abs(int64_t(frame.x)) > Far || std::abs(int64_t(frame.y)) > Far)
            return {};
        return frame;
    }

    // Where the window opens. `displays`: their usable areas; `game`: the one with the game's window. The saved place
    // while a display still shows it, else a second display's middle, else the game's bottom right corner.
    inline Frame ChooseFrame(const Frame& saved, std::span<const Frame> displays, size_t game, float aspect)
    {
        const auto within = [](const Frame& area, int64_t x, int64_t y) {
            return x >= area.x && y >= area.y && x < int64_t(area.x) + area.width && y < int64_t(area.y) + area.height;
        };
        if (saved.width > 0)
            for (const Frame& display : displays)
                // Its title bar must be in reach, and it fits: a display may have become smaller.
                if (within(display, int64_t(saved.x) + saved.width / 2, saved.y) && saved.width <= display.width &&
                    saved.height <= display.height)
                    return saved;
        if (displays.empty())
            return { 0, 0, int(std::lround(480 * aspect)), 480 };
        game = std::min(game, displays.size() - 1);
        const size_t other = displays.size() > 1 ? (game == 0 ? 1 : 0) : game;
        const Frame& area = displays[other];
        const auto sized = [&](int part) {
            const int height =
                std::max(std::min(area.height * part / 100, int(std::lround(float(area.width) * 0.8f / aspect))), 1);
            return Frame{ 0, 0, std::max(int(std::lround(float(height) * aspect)), 1), height };
        };
        Frame frame = sized(other != game ? 60 : 30);
        const int margin = area.height / 40;
        frame.x = other != game ? area.x + (area.width - frame.width) / 2 : area.x + area.width - frame.width - margin;
        frame.y =
            other != game ? area.y + (area.height - frame.height) / 2 : area.y + area.height - frame.height - margin;
        return frame;
    }

    // The picture drawn for a window's area: its own size, or a whole fraction of it over 1080 lines (the copy to the
    // window goes through the processor).
    inline uint32_t PictureDivisor(uint32_t height) { return std::max((height + 1079) / 1080, 1u); }
}
