#pragma once

#include <cstdint>

struct RuntimeSettings;
struct SDL_Window;
typedef struct SDL_GLContextState* SDL_GLContext;

namespace android
{
    // The window that stands for the device's screen, and the OpenGL context the game draws with. All on the program's
    // main thread. Exits the process with a message when the machine has no OpenGL that runs ES 2 shaders.
    void OpenWindow(const char* title, int width, int height, bool fullscreen);
    bool PumpWindow(); // false once the player closes it
    // The Toy Box over the game, after the portal is started. `settings` holds its pad shortcuts; kept.
    void StartToybox(const RuntimeSettings& settings);
    // The picture the game draws. The game asks for its size once: the window shows it scaled, whatever its own size.
    void WindowSize(int& width, int& height);

    struct Area
    {
        int x, y, width, height;
    };
    // The largest area of the proportions width:height in the middle of outerWidth x outerHeight.
    inline Area Fit(int width, int height, int outerWidth, int outerHeight)
    {
        Area area{ 0, 0, outerWidth, outerHeight };
        if (int64_t(outerWidth) * height > int64_t(outerHeight) * width)
            area.width = int(int64_t(outerHeight) * width / height);
        else
            area.height = int(int64_t(outerWidth) * height / width);
        area.x = (outerWidth - area.width) / 2;
        area.y = (outerHeight - area.height) / 2;
        return area;
    }

    uint64_t FrameCount(); // eglSwapBuffers' calls

    // When the frame after the one due at `due` is: a step later, or now for a late one, which is not caught up.
    constexpr uint64_t NextFrame(uint64_t due, uint64_t now, uint64_t step)
    {
        return due + step > now ? due + step : now;
    }
    // Waits for the next frame's time. For a game's loop in place of its own limit, on the one thread that runs it.
    void PaceFrame(uint32_t framesPerSecond);

    // gles.cpp: finds the driver's functions, with the context current.
    void LoadGl(bool desktop);
    // gles.cpp: the picture, which is the game's framebuffer 0, and its copy to the window's.
    void CreatePicture(int width, int height);
    struct PointerPlace // a controller's (pad_pointer.h), drawn over the picture
    {
        float x = -1, y = 0; // parts of the picture; x is negative while it is hidden
    };
    void ShowPicture(int windowWidth, int windowHeight, const PointerPlace& pointer);
    // overlay.cpp: the Toy Box's image over the picture, both with `game`, the game's context, current.
    void CreateOverlay(SDL_Window* window, SDL_GLContext game, bool desktop);
    void DrawOverlay(SDL_Window* window, SDL_GLContext game, int windowWidth, int windowHeight);
}
