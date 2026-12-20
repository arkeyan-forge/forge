// The window, EGL and the mouse. The game's one EGL context is the window's.
#include "window.h"
#include "guest.h"
#include "host/env.h"
#include "ndk.h"
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengles2.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

using namespace android;

namespace
{
    SDL_Window* g_window;
    SDL_GLContext g_context;
    int g_width, g_height; // the picture the game draws
    int g_openWidth, g_openHeight; // the window's first size, the unit of ARKEYAN_TOUCHES
    std::atomic<int> g_windowWidth, g_windowHeight; // in pixels, now
    std::atomic<uint64_t> g_frames;

    // Saves the picture of frame N (ARKEYAN_DUMP_FRAME=f<N>) or of every Nth (e<N>), before it is shown, as
    // <ARKEYAN_DUMP_PREFIX>frame-<frame>.bmp.
    void DumpFrame(uint64_t frame)
    {
        static const char* value = arkeyanenv::Get("ARKEYAN_DUMP_FRAME");
        static const uint64_t wanted = value != nullptr && *value != 0 ? strtoull(value + 1, nullptr, 10) : 0;
        if (wanted == 0 || (*value == 'e' ? frame % wanted != 0 : frame != wanted))
            return;
        const auto readPixels = reinterpret_cast<decltype(&::glReadPixels)>(SDL_GL_GetProcAddress("glReadPixels"));
        SDL_Surface* picture = SDL_CreateSurface(g_width, g_height, SDL_PIXELFORMAT_RGBA32);
        if (picture == nullptr || readPixels == nullptr)
            return;
        readPixels(0, 0, g_width, g_height, GL_RGBA, GL_UNSIGNED_BYTE, picture->pixels);
        SDL_FlipSurface(picture, SDL_FLIP_VERTICAL);
        const char* prefix = arkeyanenv::Get("ARKEYAN_DUMP_PREFIX");
        const std::string path =
            std::string(prefix != nullptr ? prefix : "") + "frame-" + std::to_string(frame) + ".bmp";
        Log("frame %llu %s %s", static_cast<unsigned long long>(frame),
            SDL_SaveBMP(picture, path.c_str()) ? "saved to" : "not saved to", path.c_str());
        SDL_DestroySurface(picture);
    }

    // SDL's event loop waits while the player drags a border on Windows; a watch is still called.
    bool SDLCALL WatchSize(void*, SDL_Event* event)
    {
        if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
        {
            g_windowWidth = event->window.data1;
            g_windowHeight = event->window.data2;
        }
        return true;
    }

    // ARKEYAN_PICTURE=<width>x<height>, else as large as the display: the picture stays sharp in a maximised window.
    void ChoosePictureSize(int width, int height)
    {
        g_width = width;
        g_height = height;
        const char* wanted = arkeyanenv::Get("ARKEYAN_PICTURE");
        int w = 0, h = 0;
        if (wanted != nullptr && sscanf(wanted, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
        {
            g_width = w;
            g_height = h;
        }
        else if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay()); mode != nullptr)
        {
            const Area area = Fit(
                width, height, int(float(mode->w) * mode->pixel_density), int(float(mode->h) * mode->pixel_density));
            if (area.width > 0 && area.height > 0)
            {
                g_width = area.width;
                g_height = area.height;
            }
        }
    }

    // In the picture's pixels. The actions are AMOTION_EVENT_ACTION_*.
    constexpr int32_t Down = 0, Up = 1, Move = 2;
    void PushTouch(int32_t action, float x, float y)
    {
        InputEvent event;
        event.action = action;
        event.pointerCount = 1;
        event.pointers[0] = { 0, x, y };
        PushInput(event);
    }
    // The left button is a finger. It starts on the picture, not on the black bars.
    void PushMouse(int32_t action, float x, float y)
    {
        static bool pressed = false;
        int width = 0, height = 0;
        SDL_GetWindowSize(g_window, &width, &height);
        const Area area = Fit(g_width, g_height, width, height);
        if (area.width <= 0 || area.height <= 0)
            return;
        x = (x - float(area.x)) / float(area.width);
        y = (y - float(area.y)) / float(area.height);
        if (action == Down)
            pressed = x >= 0 && x < 1 && y >= 0 && y < 1;
        if (!pressed)
            return;
        if (action == Up)
            pressed = false;
        PushTouch(
            action, std::clamp(x, 0.0f, 1.0f) * float(g_width - 1), std::clamp(y, 0.0f, 1.0f) * float(g_height - 1));
    }

    // ARKEYAN_TOUCHES="<frame>:<x>,<y>[-<x>,<y>] ...": a tap of six frames there, or a slide to the second point.
    void PlayTouches(uint64_t frame)
    {
        struct Touch
        {
            uint64_t frame;
            float x, y, toX, toY;
        };
        static const std::vector<Touch> touches = [] {
            std::vector<Touch> all;
            const char* text = arkeyanenv::Get("ARKEYAN_TOUCHES");
            std::istringstream words(text != nullptr ? text : "");
            for (std::string word; words >> word;)
            {
                unsigned long long at = 0;
                Touch touch{};
                const int read =
                    sscanf(word.c_str(), "%llu:%f,%f-%f,%f", &at, &touch.x, &touch.y, &touch.toX, &touch.toY);
                if (read < 3)
                    continue;
                touch.frame = at;
                if (read < 5)
                {
                    touch.toX = touch.x;
                    touch.toY = touch.y;
                }
                all.push_back(touch);
            }
            return all;
        }();
        constexpr uint64_t Length = 6;
        for (const Touch& touch : touches)
            if (frame >= touch.frame && frame <= touch.frame + Length)
            {
                const float part = float(frame - touch.frame) / float(Length);
                PushTouch(frame == touch.frame            ? Down
                          : frame == touch.frame + Length ? Up
                                                          : Move,
                    (touch.x + (touch.toX - touch.x) * part) * float(g_width) / float(g_openWidth),
                    (touch.y + (touch.toY - touch.y) * part) * float(g_height) / float(g_openHeight));
            }
    }
}

namespace android
{
    uint64_t FrameCount() { return g_frames; }
    void WindowSize(int& width, int& height)
    {
        width = g_width;
        height = g_height;
    }

    void OpenWindow(const char* title, int width, int height, bool fullscreen)
    {
        SDL_SetMainReady();
        if (!SDL_Init(SDL_INIT_VIDEO))
        {
            fprintf(stderr, "no video: %s\n", SDL_GetError());
            std::_Exit(1);
        }
        // For a run nobody watches where SDL's offscreen driver has no OpenGL (Windows).
        const SDL_WindowFlags state = arkeyanenv::Get("ARKEYAN_HIDDEN_WINDOW") != nullptr ? SDL_WINDOW_HIDDEN
                                      : fullscreen                                        ? SDL_WINDOW_FULLSCREEN
                                                                                          : 0;
        bool desktop = false;
        for (const bool core : { false, true })
        {
            SDL_GL_ResetAttributes();
            SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
            SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
            // ES 3, which runs ES 2 and copies a framebuffer scaled, else (macOS) OpenGL 4.1, the first desktop
            // version that takes ES 2 shaders.
            SDL_GL_SetAttribute(
                SDL_GL_CONTEXT_PROFILE_MASK, core ? SDL_GL_CONTEXT_PROFILE_CORE : SDL_GL_CONTEXT_PROFILE_ES);
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, core ? 4 : 3);
            SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, core ? 1 : 0);
            g_window = SDL_CreateWindow(
                title, width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | state);
            g_context = g_window != nullptr ? SDL_GL_CreateContext(g_window) : nullptr;
            desktop = core;
            if (g_context != nullptr)
                break;
            Log("no OpenGL %s: %s", core ? "4.1" : "ES 3", SDL_GetError());
            SDL_DestroyWindow(g_window);
        }
        if (g_context == nullptr)
            std::_Exit(1);
        SDL_SetWindowMinimumSize(g_window, width / 4, height / 4);
        SDL_AddEventWatch(WatchSize, nullptr);
        int pixelWidth = 0, pixelHeight = 0;
        SDL_GetWindowSizeInPixels(g_window, &pixelWidth, &pixelHeight);
        g_windowWidth = pixelWidth;
        g_windowHeight = pixelHeight;
        g_openWidth = width;
        g_openHeight = height;
        ChoosePictureSize(width, height);
        SDL_GL_SetSwapInterval(1);
        LoadGl(desktop);
        CreatePicture(g_width, g_height);
        Log("picture %dx%d, window %dx%d", g_width, g_height, pixelWidth, pixelHeight);
        SDL_GL_MakeCurrent(g_window, nullptr); // the game's threads take it
    }

    bool PumpWindow()
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            switch (event.type)
            {
            case SDL_EVENT_QUIT: return false;
            case SDL_EVENT_KEY_DOWN:
                if (!event.key.repeat && (event.key.key == SDLK_F11 ||
                                             (event.key.key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT) != 0)))
                    SDL_SetWindowFullscreen(g_window, (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) == 0);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button == SDL_BUTTON_LEFT)
                    PushMouse(event.button.down ? Down : Up, event.button.x, event.button.y);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if ((event.motion.state & SDL_BUTTON_LMASK) != 0)
                    PushMouse(Move, event.motion.x, event.motion.y);
                break;
            default: break;
            }
        return true;
    }
}

// ---- EGL: one display, one configuration, one surface, one context
ANDROID_IMPORT(eglGetDisplay, []() { return 1; })
ANDROID_IMPORT(eglInitialize, [](uint32_t, int32_t* major, int32_t* minor) {
    if (major != nullptr)
        *major = 1;
    if (minor != nullptr)
        *minor = 4;
    return 1;
})
ANDROID_IMPORT(eglChooseConfig, [](uint32_t, uint32_t, uint32_t* configurations, int32_t size, int32_t* count) {
    if (configurations != nullptr && size > 0)
        configurations[0] = 1;
    *count = 1;
    return 1;
})
ANDROID_IMPORT(eglGetConfigAttrib, [](uint32_t, uint32_t, uint32_t attribute, int32_t* value) {
    switch (attribute)
    {
    case 0x3020: *value = 32; break; // EGL_BUFFER_SIZE
    case 0x3021: // alpha, blue, green and red sizes
    case 0x3022:
    case 0x3023:
    case 0x3024: *value = 8; break;
    case 0x3025: *value = 24; break; // depth
    case 0x3026: *value = 8; break; // stencil
    case 0x302E: *value = 1; break; // EGL_NATIVE_VISUAL_ID: RGBA_8888
    default: *value = 0; break;
    }
    return 1;
})
ANDROID_IMPORT(eglCreateContext, []() { return 1; })
ANDROID_IMPORT(eglCreateWindowSurface, []() { return 1; })
ANDROID_IMPORT(eglDestroyContext, []() { return 1; })
ANDROID_IMPORT(eglDestroySurface, []() { return 1; })
ANDROID_IMPORT(eglTerminate, []() { return 1; })
ANDROID_IMPORT(eglQueryContext, [](uint32_t, uint32_t, uint32_t attribute, int32_t* value) {
    *value = attribute == 0x3098 ? 2 : 0; // EGL_CONTEXT_CLIENT_VERSION
    return 1;
})
ANDROID_IMPORT(eglMakeCurrent, [](uint32_t, uint32_t, uint32_t, uint32_t context) {
    const bool done = SDL_GL_MakeCurrent(g_window, context != 0 ? g_context : nullptr);
    if (!done)
        Log("eglMakeCurrent: %s", SDL_GetError());
    return done ? 1 : 0;
})
ANDROID_IMPORT(eglSwapBuffers, []() {
    const uint64_t frame = ++g_frames;
    if (frame == 1)
        Log("the first frame");
    DumpFrame(frame);
    PlayTouches(frame);
    ShowPicture(g_windowWidth, g_windowHeight);
    return SDL_GL_SwapWindow(g_window) ? 1 : 0;
})
