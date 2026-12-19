#pragma once

#include <cstdint>

namespace android
{
    // The window that stands for the device's screen, and the OpenGL context the game draws with. All on the program's
    // main thread. Exits the process with a message when the machine has no OpenGL that runs ES 2 shaders.
    void OpenWindow(const char* title, int width, int height);
    bool PumpWindow(); // false once the player closes it
    void WindowSize(int& width, int& height);

    uint64_t FrameCount(); // eglSwapBuffers' calls

    // gles.cpp: finds the driver's functions, with the context current.
    void LoadGl(bool desktop);
}
