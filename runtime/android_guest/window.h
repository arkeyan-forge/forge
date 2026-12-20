#pragma once

#include <cstdint>

namespace android
{
    // The window that stands for the device's screen, and the OpenGL context the game draws with. All on the program's
    // main thread. Exits the process with a message when the machine has no OpenGL that runs ES 2 shaders.
    void OpenWindow(const char* title, int width, int height, bool fullscreen);
    bool PumpWindow(); // false once the player closes it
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

    // gles.cpp: finds the driver's functions, with the context current.
    void LoadGl(bool desktop);
    // gles.cpp: the picture, which is the game's framebuffer 0, and its copy to the window's.
    void CreatePicture(int width, int height);
    struct PointerPlace // a controller's (pad_pointer.h), drawn over the picture
    {
        float x = -1, y = 0; // parts of the picture; x is negative while it is hidden
    };
    void ShowPicture(int windowWidth, int windowHeight, const PointerPlace& pointer);
}
