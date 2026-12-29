#pragma once

// No graphics API started (gpu::Init said no) or no window opened: the game says so and closes, instead of running on
// behind a black window. A host calls Report, then ends with a non-zero code (docs/runtime/gpu/plume_backends.md).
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

    // A test run has nobody to close a box. `videoDriver`: the SDL video driver asked for, null when none is.
    inline bool ShowsBox(const char* videoDriver)
    {
        return videoDriver == nullptr || !videodriver::Offscreen(videoDriver);
    }

    // On the host's main thread: closes `window` (null: it did not open), logs the graphics cards (Windows) and shows
    // the error box.
    void Report(const char* title, SDL_Window* window);
}
