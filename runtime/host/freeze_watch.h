// A game that hangs writes nothing by itself: once it has shown no new picture for 15 s, the log says so and what each
// of the game's threads waits for. For the main loop of a game whose own thread presents its pictures.
#pragma once

#include "d3d/stall_watch.h"
#include "gpu/gpu.h"
#include "platform/clock.h"
#include <SDL3/SDL_video.h>
#include <cstdio>

// `resting`: no picture is due (the host pauses the game).
inline void WatchFreeze(SDL_Window* window, bool resting, void (*printThreads)(const char* tag))
{
    static d3d::StallWatch watch(15'000'000'000ull);
    static uint64_t seen = 0;
    const bool unseen =
        (SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED)) != 0;
    const uint64_t pictures = gpu::FramesPresented(), now = PlatformNowNs();
    const d3d::StallWatch::Event event = watch.Swap(now, uint32_t(pictures - seen), resting || unseen);
    seen = pictures;
    if (event == d3d::StallWatch::Event::Resumed)
        fprintf(stderr, "[stall] the game shows pictures again, after %.0f s\n", double(watch.QuietNs(now)) / 1e9);
    if (event != d3d::StallWatch::Event::Stalled)
        return;
    fprintf(stderr, "[stall] no new picture from the game for %.0f s\n", double(watch.QuietNs(now)) / 1e9);
    printThreads("[stall]");
}
