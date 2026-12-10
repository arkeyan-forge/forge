#pragma once

// The Wii host's window (docs/runtime/wii/gx.md): GX's EFB copies made into the external frame buffers in guest memory,
// and the one the video interface is given each frame shown in the window.
#include <cstdint>

struct RuntimeSettings;
struct SDL_Window;

namespace wii::video
{
    // On the main thread, before the game's: SDL's video, the window, the renderer, the command processor's copies.
    // `wide`: the console's 16:9 setting, which the game draws its 640-wide frames for (anamorphic), shown that wide.
    bool Start(const char* title, uint8_t* base, bool wide);

    // On the main thread: the window's events, the Toy Box's first (host/toybox.h), and the game's input from the
    // keyboard and the first pad, none of it while an overlay is open; false once the window is closed.
    bool Pump();

    // The window Start made (nullptr before), for the Toy Box.
    SDL_Window* Window();

    // The launcher's input settings the Toy Box's pad shortcuts read (pad_toybox...); kept alive by the caller.
    void SetInputSettings(const RuntimeSettings* settings);

    // On the GP worker, from VISetNextFrameBuffer's marker, after the preceding display copies.
    void Show(const uint8_t* base, uint32_t address);
}
