#pragma once

// No graphics API started (gpu::Init said no), no window opened, or the graphics card stopped answering during the game
// (gpu::Lost): the game says so and closes, instead of running on behind a black or frozen window. A host calls Report or
// ReportLost, then ends with a non-zero code (docs/runtime/gpu/plume_backends.md).
#include "host/video_driver.h"
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

struct SDL_Window;

namespace nogpu
{
    // The error box's text. `needs`: this system's graphics APIs; `cards`: the graphics cards' names, none when unknown.
    inline std::string Message(bool window, std::string_view needs, const std::vector<std::string>& cards)
    {
        if (!window)
            return "The game cannot start: its window did not open.";
        std::string text = "The game cannot start. It needs a graphics card with " + std::string(needs) + ".\n\n";
        std::vector<std::string> named; // a card with two outputs can be listed twice
        for (const std::string& card : cards)
            if (std::find(named.begin(), named.end(), card) == named.end())
            {
                text += "Graphics card: " + card + "\n";
                named.push_back(card);
            }
        return text + (named.empty() ? "" : "\n") + "If your card supports it, update its driver.";
    }

    inline constexpr const char* LostMessage =
        "The game has to close: the graphics card stopped answering.\n\n"
        "Start the game again. If it happens again, update the graphics card's driver or lower the resolution scale.";

    // A test run has nobody to close a box. `videoDriver`: the SDL video driver asked for, null when none is.
    inline bool ShowsBox(const char* videoDriver)
    {
        return videoDriver == nullptr || !videodriver::Offscreen(videoDriver);
    }

    // On the host's main thread: closes `window` (null: it did not open), logs the graphics cards (Windows) and shows
    // the error box.
    void Report(const char* title, SDL_Window* window);
    // On the host's main thread, gpu::Lost: the box over `window`, which the game's threads still use.
    void ReportLost(const char* title, SDL_Window* window);
}
