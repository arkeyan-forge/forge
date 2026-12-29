#include "wii/video.h"
#include "wii/gx_efb.h"
#include "wii/gx_fifo.h"
#include "wii/gx_raster.h"
#include "wii/gx_gpu.h"
#include "wii/glyphs.h"
#include "wii/memory_map.h"
#include "wii/remote.h"
#include "gpu/gpu.h"
#include "gpu/no_gpu.h"
#include "host/env.h"
#include "host/input.h"
#include "host/local_portal.h"
#include "host/sdl_pad.h"
#include "host/toybox.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace wii::video
{
    namespace
    {
        SDL_Window* g_window = nullptr;
        bool g_ready = false, g_useGpu = false;
        gx::GpuRenderer& TheGpuRenderer()
        {
            static auto* renderer = std::make_unique<gx::GpuRenderer>().release();
            return *renderer;
        }
        uint8_t* g_base = nullptr; // the guest's memory, which the copies write
        gx::Efb& TheEfb()
        {
            static gx::Efb& efb = *new gx::Efb{}; // used by the guest's threads until the process ends
            return efb;
        }

        // The last display copies, by destination: their sizes, which the video interface takes from its own
        // registers on the console.
        constexpr size_t Remembered = 4;
        gx::XfbCopy g_copies[Remembered];
        size_t g_nextCopy = 0;

        gx::Rasterizer& TheRasterizer()
        {
            static gx::Rasterizer& rasterizer = *new gx::Rasterizer;
            return rasterizer;
        }

        gpu::Texture* g_image = nullptr;
        uint32_t g_imageWidth = 0, g_imageHeight = 0;
        std::vector<uint8_t> g_rgba;
        uint32_t g_shown = 0;

        // ARKEYAN_WII_FRAMES=<folder>: frames 1-3 and every 60th written there as PPM pictures, for the tests.
        void Dump(uint32_t width, uint32_t height)
        {
            static const char* folder = arkeyanenv::Get("ARKEYAN_WII_FRAMES");
            if (folder == nullptr || !(g_shown <= 3 || g_shown % 60 == 0))
                return;
            const std::string path = std::string(folder) + "/frame" + std::to_string(g_shown) + ".ppm";
            if (FILE* file = fopen(path.c_str(), "wb"))
            {
                fprintf(file, "P6\n%u %u\n255\n", width, height);
                for (size_t i = 0; i < size_t(width) * height; i++)
                    if (fwrite(&g_rgba[4 * i], 1, 3, file) != 3)
                        break;
                fclose(file);
            }
        }

        SDL_Gamepad* g_gamepad = nullptr;
        const RuntimeSettings* g_settings = nullptr;

        // The first pad as the game reads it this frame: SDL's, less what the Toy Box takes (its shortcuts, its overlay).
        sdlpad::Pad g_pad;

        // Main thread, once per pump: the pad read, then given to the Toy Box (its pad shortcuts, the overlay it drives).
        // The Wii host has one player: the keyboard and the first pad. While an overlay is open the game gets nothing.
        void ReadPad()
        {
            sdlpad::Pad pad;
            sdlpad::Add(pad, g_gamepad);
            ToyboxSetPlayers(0, 0, pad.connected, false);
            const GamepadState physical = sdlpad::XboxState(pad);
            GamepadState state = physical;
            ToyboxFilterGamepad(state, &physical, g_settings, 0);
            if (ToyboxOverlayOpen())
            {
                g_pad = { .connected = pad.connected };
                return;
            }
            sdlpad::Apply(pad, state, physical);
            g_pad = pad;
        }

        // The keyboard as the game reads it: none while an overlay is open, and keys pressed for the overlay stay its
        // own until released (ToyboxKeyboardState).
        const bool* GameKeyboard()
        {
            static const bool none[SDL_SCANCODE_COUNT] = {};
            const bool* keys = ToyboxKeyboardState();
            return ToyboxOverlayOpen() ? none : keys;
        }

        uint32_t HostButtons()
        {
            using namespace remote::button;
            struct Key
            {
                SDL_Scancode key;
                SDL_GamepadButton pad;
                uint32_t bit;
            };
            static constexpr Key Keys[] = {
                { SDL_SCANCODE_RETURN, SDL_GAMEPAD_BUTTON_SOUTH, A },
                { SDL_SCANCODE_BACKSPACE, SDL_GAMEPAD_BUTTON_EAST, B },
                { SDL_SCANCODE_1, SDL_GAMEPAD_BUTTON_WEST, One },
                { SDL_SCANCODE_2, SDL_GAMEPAD_BUTTON_NORTH, Two },
                { SDL_SCANCODE_EQUALS, SDL_GAMEPAD_BUTTON_START, Plus },
                { SDL_SCANCODE_MINUS, SDL_GAMEPAD_BUTTON_BACK, Minus },
                { SDL_SCANCODE_H, SDL_GAMEPAD_BUTTON_GUIDE, Home },
                { SDL_SCANCODE_UP, SDL_GAMEPAD_BUTTON_DPAD_UP, Up },
                { SDL_SCANCODE_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN, Down },
                { SDL_SCANCODE_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT, Left },
                { SDL_SCANCODE_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Right },
            };
            const bool* keys = GameKeyboard();
            uint32_t buttons = 0;
            for (const Key& key : Keys)
                // The pad presses the remote's buttons too: the menus ask for the remote's, the races take the Classic's.
                if (keys[key.key] || g_pad.down[key.pad])
                    buttons |= key.bit;
            return buttons;
        }

        remote::KeyboardClassic HostKeyboard()
        {
            struct Key
            {
                SDL_Scancode code;
                bool remote::Keyboard::* down;
            };
            static constexpr Key Keys[] = {
                { SDL_SCANCODE_UP, &remote::Keyboard::up },
                { SDL_SCANCODE_DOWN, &remote::Keyboard::down },
                { SDL_SCANCODE_LEFT, &remote::Keyboard::left },
                { SDL_SCANCODE_RIGHT, &remote::Keyboard::right },
                { SDL_SCANCODE_RETURN, &remote::Keyboard::enter },
                { SDL_SCANCODE_BACKSPACE, &remote::Keyboard::backspace },
                { SDL_SCANCODE_X, &remote::Keyboard::x },
                { SDL_SCANCODE_Y, &remote::Keyboard::y },
                { SDL_SCANCODE_Q, &remote::Keyboard::q },
                { SDL_SCANCODE_E, &remote::Keyboard::e },
                { SDL_SCANCODE_Z, &remote::Keyboard::z },
                { SDL_SCANCODE_C, &remote::Keyboard::c },
                { SDL_SCANCODE_EQUALS, &remote::Keyboard::equals },
                { SDL_SCANCODE_MINUS, &remote::Keyboard::minus },
                { SDL_SCANCODE_H, &remote::Keyboard::h },
            };
            const bool* down = GameKeyboard();
            remote::Keyboard keys;
            for (const Key& key : Keys)
                keys.*key.down = down[key.code];
            return remote::KeyboardToClassic(keys);
        }

        remote::Gamepad HostGamepad()
        {
            remote::Gamepad gamepad;
            if (!g_pad.connected)
                return gamepad;
            using namespace remote::classic;
            struct Button
            {
                SDL_GamepadButton pad;
                uint32_t bit;
            };
            static constexpr Button Buttons[] = {
                { SDL_GAMEPAD_BUTTON_SOUTH, A },
                { SDL_GAMEPAD_BUTTON_EAST, B },
                { SDL_GAMEPAD_BUTTON_WEST, Y },
                { SDL_GAMEPAD_BUTTON_NORTH, X },
                { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, ZL },
                { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, ZR },
                { SDL_GAMEPAD_BUTTON_START, Plus },
                { SDL_GAMEPAD_BUTTON_BACK, Minus },
                { SDL_GAMEPAD_BUTTON_GUIDE, Home },
                { SDL_GAMEPAD_BUTTON_DPAD_UP, Up },
                { SDL_GAMEPAD_BUTTON_DPAD_DOWN, Down },
                { SDL_GAMEPAD_BUTTON_DPAD_LEFT, Left },
                { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Right },
            };
            gamepad.connected = true;
            for (const Button& button : Buttons)
                if (g_pad.down[button.pad])
                    gamepad.buttons |= button.bit;
            gamepad.leftX = g_pad.axis[SDL_GAMEPAD_AXIS_LEFTX];
            gamepad.leftY = g_pad.axis[SDL_GAMEPAD_AXIS_LEFTY];
            gamepad.rightX = g_pad.axis[SDL_GAMEPAD_AXIS_RIGHTX];
            gamepad.rightY = g_pad.axis[SDL_GAMEPAD_AXIS_RIGHTY];
            gamepad.leftTrigger = g_pad.axis[SDL_GAMEPAD_AXIS_LEFT_TRIGGER];
            gamepad.rightTrigger = g_pad.axis[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER];
            return gamepad;
        }

        void OnCopy(uint32_t bp52)
        {
            gx::XfbCopy done;
            bool copied;
            if (g_useGpu)
                copied = TheGpuRenderer().Copy(gx::Processor(), g_base, done);
            else if ((bp52 & gx::copy::ToXfb) != 0)
                copied = gx::CopyToXfb(TheEfb(), g_base, gx::Processor().BpRegisters(), done);
            else
            {
                copied = gx::CopyToTexture(TheEfb(), g_base, gx::Processor().BpRegisters());
            }
            if (copied && (bp52 & gx::copy::ToXfb) != 0)
            {
                g_copies[g_nextCopy] = done;
                g_nextCopy = (g_nextCopy + 1) % Remembered;
            }
        }
    } // namespace

    bool Start(const char* title, uint8_t* base, bool wide)
    {
        g_base = base;
        gpu::g_settings.displayAspect = wide ? 16.0f / 9.0f : 4.0f / 3.0f;
        const int windowHeight = wide ? 720 : 960;
        gx::CommandProcessor& gp = gx::Processor();
        gp.onCopy = OnCopy;
        gp.onFinish = [] {
            if (g_useGpu)
                gpu::GxFinish();
        };
        gp.onBp = [](uint8_t index, uint32_t value) {
            TheRasterizer().Bp(index, value);
            if (g_useGpu)
                TheGpuRenderer().Bp(index, value);
        };
        gp.onDraw = [](const gx::DrawCall& draw) {
            if (g_useGpu)
                TheGpuRenderer().Draw(gx::Processor(), g_base, draw);
            else
                TheRasterizer().Draw(gx::Processor(), g_base, draw, TheEfb());
        };

        if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        {
            fprintf(stderr, "[video] SDL: %s\n", SDL_GetError());
            nogpu::Report(title, nullptr);
            return false;
        }
        const SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
        g_window = SDL_CreateWindow(title, 1280, windowHeight, flags | gpu::WindowFlags());
        if (g_window == nullptr)
        {
            // SDL's offscreen driver (the tests') has no Metal view: the renderer then draws to an offscreen target,
            // and the window takes no graphics context of SDL's own.
            SDL_PropertiesID properties = SDL_CreateProperties();
            SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
            SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, 1280);
            SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, windowHeight);
            SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, Sint64(flags));
            SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_EXTERNAL_GRAPHICS_CONTEXT_BOOLEAN, true);
            g_window = SDL_CreateWindowWithProperties(properties);
            SDL_DestroyProperties(properties);
        }
#ifndef __APPLE__ // macOS: the bundle's icon
        // game_icon.png beside the executable (Arkeyan-Builder's, from the disc's logo), as an Xbox game's window.
        if (const char* folder = SDL_GetBasePath(); g_window != nullptr && folder != nullptr)
            if (SDL_Surface* icon = SDL_LoadPNG((std::string(folder) + "game_icon.png").c_str()))
            {
                SDL_SetWindowIcon(g_window, icon);
                SDL_DestroySurface(icon);
            }
#endif
        g_ready = g_window != nullptr && gpu::Init(g_window);
        g_useGpu = gx::UseGpuRenderer(g_ready, arkeyanenv::Get("ARKEYAN_WII_RENDERER")) && TheGpuRenderer().Start();
        fprintf(stderr, "[gx] renderer %s\n", g_useGpu ? "gpu" : "cpu");
        if (!g_ready)
        {
            fprintf(stderr, "[video] no window or renderer: %s\n", SDL_GetError());
            nogpu::Report(title, std::exchange(g_window, nullptr));
            return false;
        }
        fprintf(stderr, "[video] %s\n", gpu::BackendName());
        return true;
    }

    bool Pump()
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                return false;
            if (event.type == SDL_EVENT_GAMEPAD_ADDED && g_gamepad == nullptr)
                g_gamepad = SDL_OpenGamepad(event.gdevice.which);
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED && g_gamepad != nullptr &&
                SDL_GetGamepadID(g_gamepad) == event.gdevice.which)
            {
                SDL_CloseGamepad(g_gamepad);
                g_gamepad = nullptr;
            }
            // The Toy Box first (docs/runtime/wii/ios.md): an event it used is not the game's.
            if (ToyboxHandleEvent(event))
                continue;
            glyphs::OnEvent(event, g_gamepad);
            localportal::HandleEvent(event);
        }
        ReadPad();
        remote::First().SetHostButtons(HostButtons());
        remote::First().SetHostKeyboard(HostKeyboard());
        remote::First().SetHostGamepad(HostGamepad());
        ToyboxUpdate();
        return true;
    }

    SDL_Window* Window() { return g_window; }

    void SetInputSettings(const RuntimeSettings* settings) { g_settings = settings; }

    void Show(const uint8_t* base, uint32_t address)
    {
        if (!g_ready)
            return;
        const uint32_t physical = address & 0x1FFFFFFF;
        gx::XfbCopy shown{ physical, 640, 528, 1280 }; // a frame buffer no copy made: the SDK's usual size
        for (const gx::XfbCopy& copy : g_copies)
            if (copy.address == physical && copy.width != 0)
                shown = copy;
        const uint32_t cached = 0x80000000u | physical;
        if (!InMemory(cached, shown.stride * shown.height))
            return;
        if (g_useGpu && arkeyanenv::Get("ARKEYAN_WII_FRAMES") == nullptr)
            if (auto* image = TheGpuRenderer().Display(base, address))
            {
                ++g_shown;
                gpu::Present(image);
                return;
            }
        if (g_image == nullptr || g_imageWidth != shown.width || g_imageHeight != shown.height)
        {
            if (g_image != nullptr)
                gpu::DestroyTexture(g_image);
            gpu::TextureDesc desc;
            desc.width = shown.width;
            desc.height = shown.height;
            desc.format = gpu::Format::R8G8B8A8_UNORM;
            g_image = gpu::CreateTexture(desc);
            g_imageWidth = shown.width;
            g_imageHeight = shown.height;
            g_rgba.resize(size_t(shown.width) * shown.height * 4);
        }
        gx::XfbToRgba(base + cached, shown.width, shown.height, shown.stride, g_rgba.data());
        g_shown++;
        Dump(shown.width, shown.height);
        gpu::UploadTexture(g_image, g_rgba.data(), shown.width * 4);
        gpu::Present(g_image);
    }
}
