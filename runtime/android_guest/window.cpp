// The window, EGL, the mouse, the keyboard and the controllers. The game's one EGL context is the window's.
#include "window.h"
#include "guest.h"
#include "host/env.h"
#include "host/local_portal.h"
#include "host/pause.h"
#include "host/sdl_pad.h"
#include "host/toybox.h"
#include "input.h"
#include "ndk.h"
#include "fingers.h"
#include "pad_pointer.h"
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengles2.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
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
    PadPointer g_pad; // the main thread's
    std::atomic<PointerPlace> g_pointer; // g_pad for the thread that draws
    const RuntimeSettings* g_settings; // null without the Toy Box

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
#ifdef __ANDROID__
            // A phone: the whole screen, turned sideways, as the game has it there.
            if (mode->w > 0 && mode->h > 0)
            {
                g_width = std::max(mode->w, mode->h);
                g_height = std::min(mode->w, mode->h);
                return;
            }
#endif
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
    // A point of the window as parts of the picture: 0 to 1 on it, outside on the black bars. False in an empty window.
    bool OnPicture(float& x, float& y)
    {
        int width = 0, height = 0;
        SDL_GetWindowSize(g_window, &width, &height);
        const Area area = Fit(g_width, g_height, width, height);
        if (area.width <= 0 || area.height <= 0)
            return false;
        x = (x - float(area.x)) / float(area.width);
        y = (y - float(area.y)) / float(area.height);
        return true;
    }

    // The wheel's turns since the last pinch, and what is left of that one: a game reads its fingers once a frame.
    std::mutex g_wheelMutex;
    float g_wheel;
    SDL_FPoint g_wheelAt;
    std::deque<InputEvent> g_pinch;
    void TurnWheel(float clicks, float x, float y)
    {
        if (!OnPicture(x, y))
            return;
        std::lock_guard lock(g_wheelMutex);
        g_wheel += clicks;
        g_wheelAt = { std::clamp(x, 0.0f, 1.0f) * float(g_width - 1), std::clamp(y, 0.0f, 1.0f) * float(g_height - 1) };
    }
    void PlayPinch()
    {
        std::lock_guard lock(g_wheelMutex);
        if (g_pinch.empty())
        {
            const auto events = Pinch(g_wheelAt.x, g_wheelAt.y, std::exchange(g_wheel, 0.0f), g_width, g_height);
            g_pinch.assign(events.begin(), events.end());
        }
        if (g_pinch.empty())
            return;
        PushInput(g_pinch.front());
        g_pinch.pop_front();
    }
    bool Pinching()
    {
        std::lock_guard lock(g_wheelMutex);
        return !g_pinch.empty() || g_wheel != 0;
    }

    // The left button is a finger. It starts on the picture, not on the black bars, and never while the pinch has its two.
    bool g_pressed, g_padPressed;
    Fingers g_fingers;
    // A tap shorter than a few of the game's frames is not seen as one: its UP waits until the finger has been down
    // that long (a real finger's tap lasts about 100 ms; adb's and some styluses' last a few).
    constexpr uint64_t ShortestTap = 60; // ms
    std::vector<std::pair<uint64_t, uint64_t>> g_downAt; // finger, SDL_GetTicks
    std::vector<std::pair<uint64_t, InputEvent>> g_upLater; // when, event
    void PushMouse(int32_t action, float x, float y)
    {
        if (!OnPicture(x, y) || g_fingers.Any())
            return;
        g_pad.MouseMoved(x, y);
        if (action == Down)
            g_pressed = x >= 0 && x < 1 && y >= 0 && y < 1 && !g_padPressed && !Pinching();
        if (!g_pressed)
            return;
        if (action == Up)
            g_pressed = false;
        PushTouch(
            action, std::clamp(x, 0.0f, 1.0f) * float(g_width - 1), std::clamp(y, 0.0f, 1.0f) * float(g_height - 1));
    }

    // A touch screen's fingers go to the game as they are, several at once; not while the mouse or a pad holds one.
    void PushFinger(const SDL_TouchFingerEvent& finger)
    {
        int width = 0, height = 0;
        SDL_GetWindowSize(g_window, &width, &height);
        float x = finger.x * float(width), y = finger.y * float(height);
        if (!OnPicture(x, y))
            return;
        const bool on = x >= 0 && x < 1 && y >= 0 && y < 1 && !g_pressed && !g_padPressed && !Pinching();
        x = std::clamp(x, 0.0f, 1.0f) * float(g_width - 1);
        y = std::clamp(y, 0.0f, 1.0f) * float(g_height - 1);
        std::optional<InputEvent> event;
        if (finger.type == SDL_EVENT_FINGER_DOWN)
        {
            event = g_fingers.Down(finger.fingerID, x, y, on);
            if (event)
                g_downAt.emplace_back(finger.fingerID, SDL_GetTicks());
        }
        else if (finger.type == SDL_EVENT_FINGER_MOTION)
            event = g_fingers.Move(finger.fingerID, x, y);
        else
        {
            event = g_fingers.Up(finger.fingerID, x, y);
            const auto down = std::find_if(
                g_downAt.begin(), g_downAt.end(), [&](const auto& entry) { return entry.first == finger.fingerID; });
            const uint64_t since = down != g_downAt.end() ? down->second : 0;
            if (down != g_downAt.end())
                g_downAt.erase(down);
            if (event && (!g_upLater.empty() || SDL_GetTicks() < since + ShortestTap))
            {
                g_upLater.emplace_back(std::max(since + ShortestTap, SDL_GetTicks()), *event);
                return;
            }
        }
        if (event)
            PushInput(*event);
    }

    // Android's Back key. As there, it closes an open keyboard first.
    void PushBack(bool down)
    {
        static bool pushed = false;
        if (down && keyboard::IsOpen())
            return keyboard::Close();
        if (down == pushed)
            return;
        pushed = down;
        InputEvent event;
        event.isKey = true;
        event.action = down ? Down : Up;
        event.keyCode = 4; // AKEYCODE_BACK
        PushInput(event);
    }

    // Every controller moves the one pointer: the left stick or the directions, the lower button (A, cross) as the
    // finger.
    void PlayPads()
    {
        static auto last = std::chrono::steady_clock::now();
        const auto now = std::chrono::steady_clock::now();
        const float seconds = std::min(std::chrono::duration<float>(now - last).count(), 0.1f);
        last = now;
        float x = 0, y = 0;
        bool finger = false;
        sdlpad::Pad pad;
        int count = 0;
        SDL_JoystickID* pads = SDL_GetGamepads(&count);
        for (int i = 0; i < count; i++)
            sdlpad::Add(pad, SDL_GetGamepadFromID(pads[i])); // null until its "added" event has opened it
        SDL_free(pads);
        if (g_settings != nullptr)
        {
            ToyboxSetPlayers(0, 0, pad.connected, false);
            const GamepadState physical = sdlpad::XboxState(pad);
            GamepadState state = physical;
            ToyboxFilterGamepad(state, &physical, g_settings, 0);
            if (ToyboxOverlayOpen())
                pad = {};
            else
                sdlpad::Apply(pad, state, physical);
        }
        x = float(pad.axis[SDL_GAMEPAD_AXIS_LEFTX]) / 32767 + float(pad.down[SDL_GAMEPAD_BUTTON_DPAD_RIGHT]) -
            float(pad.down[SDL_GAMEPAD_BUTTON_DPAD_LEFT]);
        y = float(pad.axis[SDL_GAMEPAD_AXIS_LEFTY]) / 32767 + float(pad.down[SDL_GAMEPAD_BUTTON_DPAD_DOWN]) -
            float(pad.down[SDL_GAMEPAD_BUTTON_DPAD_UP]);
        finger = pad.down[SDL_GAMEPAD_BUTTON_SOUTH];
        static bool back = false;
        if (const bool down = pad.down[SDL_GAMEPAD_BUTTON_EAST]; down != back)
            PushBack(back = down);
        finger = finger && (g_padPressed || (!g_pressed && !Pinching())); // one finger at a time
        g_padPressed = finger;
        const PadPointer::Touch touch = g_pad.Step(x, y, finger, seconds, float(g_width) / float(g_height));
        if (touch != PadPointer::Touch::None)
            PushTouch(touch == PadPointer::Touch::Down ? Down
                      : touch == PadPointer::Touch::Up ? Up
                                                       : Move,
                g_pad.x * float(g_width - 1), g_pad.y * float(g_height - 1));
        g_pointer = g_pad.shown ? PointerPlace{ g_pad.x, g_pad.y } : PointerPlace{};
    }

    // ARKEYAN_TYPE="<frame>:<text> ...": typed into the game's open keyboard, then Enter.
    void PlayTyping(uint64_t frame)
    {
        static const std::string script = [] {
            const char* text = arkeyanenv::Get("ARKEYAN_TYPE");
            return std::string(text != nullptr ? text : "");
        }();
        if (script.empty())
            return;
        std::istringstream words(script);
        for (std::string word; words >> word;)
            if (const size_t colon = word.find(':');
                colon != std::string::npos && strtoull(word.c_str(), nullptr, 10) == frame)
            {
                keyboard::Type(std::string_view(word).substr(colon + 1));
                keyboard::Close();
            }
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
    void PaceFrame(uint32_t framesPerSecond)
    {
        static uint64_t due = 0;
        const uint64_t now = SDL_GetTicksNS();
        due = NextFrame(due, now, SDL_NS_PER_SECOND / framesPerSecond);
        SDL_DelayPrecise(due - now);
    }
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
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
            Log("no controllers: %s", SDL_GetError());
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
        CreateOverlay(g_window, g_context, desktop);
        Log("picture %dx%d, window %dx%d", g_width, g_height, pixelWidth, pixelHeight);
        SDL_GL_MakeCurrent(g_window, nullptr); // the game's threads take it
    }

    void StartToybox(const RuntimeSettings& settings)
    {
        g_settings = &settings;
        ToyboxInit(g_window);
    }

    // True for an event the Toy Box or the portal's keys took: the game must not see it.
    static bool ToyboxTakes(const SDL_Event& event)
    {
        if (g_settings == nullptr)
            return false;
        const bool taken = ToyboxHandleEvent(event) || localportal::HandleEvent(event);
        if (ToyboxOverlayOpen())
        {
            // A finger or the Back key held as it opened is lifted: their own release goes to the Toy Box.
            if (g_pressed)
                PushTouch(Up, g_pad.x * float(g_width - 1), g_pad.y * float(g_height - 1));
            g_pressed = false;
            PushBack(false);
        }
        return taken;
    }

    bool PumpWindow()
    {
        if (const bool open = keyboard::IsOpen(); open != SDL_TextInputActive(g_window))
            open ? SDL_StartTextInput(g_window) : SDL_StopTextInput(g_window);
        while (!g_upLater.empty() && g_upLater.front().first <= SDL_GetTicks())
        {
            PushInput(g_upLater.front().second);
            g_upLater.erase(g_upLater.begin());
        }
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (ToyboxTakes(event))
                continue;
            switch (event.type)
            {
            case SDL_EVENT_QUIT:
                hostpause::Set(false, 0); // the game stops by itself, which takes its frames
                g_settings = nullptr;
                return false;
            case SDL_EVENT_KEY_DOWN:
                if (!event.key.repeat && (event.key.key == SDLK_F11 ||
                                             (event.key.key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT) != 0)))
                    SDL_SetWindowFullscreen(g_window, (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) == 0);
                else if (event.key.key == SDLK_BACKSPACE)
                    keyboard::Erase();
                else if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER)
                    keyboard::Close();
                else if (event.key.key == SDLK_ESCAPE && !event.key.repeat)
                    PushBack(true);
                break;
            case SDL_EVENT_KEY_UP:
                if (event.key.key == SDLK_ESCAPE)
                    PushBack(false);
                break;
            case SDL_EVENT_GAMEPAD_ADDED: SDL_OpenGamepad(event.gdevice.which); break;
            case SDL_EVENT_GAMEPAD_REMOVED: SDL_CloseGamepad(SDL_GetGamepadFromID(event.gdevice.which)); break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED: PushFinger(event.tfinger); break;
            // The mouse SDL makes of a finger: the finger itself went to the game.
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button == SDL_BUTTON_LEFT && event.button.which != SDL_TOUCH_MOUSEID)
                    PushMouse(event.button.down ? Down : Up, event.button.x, event.button.y);
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (event.motion.which != SDL_TOUCH_MOUSEID)
                    PushMouse(Move, event.motion.x, event.motion.y);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (!g_pressed && !g_padPressed)
                    TurnWheel(event.wheel.y, event.wheel.mouse_x, event.wheel.mouse_y);
                break;
            case SDL_EVENT_TEXT_INPUT: keyboard::Type(event.text.text); break;
            default: break;
            }
        }
        PlayPads();
        if (g_settings != nullptr)
        {
            ToyboxUpdate();
            hostpause::Set(ToyboxPausesGame(), 0);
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
    PlayTyping(frame);
    PlayPinch();
    bool shown = false;
    do // once, and again as long as the Toy Box pauses the game
    {
        ShowPicture(g_windowWidth, g_windowHeight, g_pointer);
        DrawOverlay(g_window, g_context, g_windowWidth, g_windowHeight);
        shown = SDL_GL_SwapWindow(g_window);
        if (hostpause::Paused())
            SDL_Delay(8); // a hidden window's swap does not wait
    } while (hostpause::Paused());
    return shown ? 1 : 0;
})
