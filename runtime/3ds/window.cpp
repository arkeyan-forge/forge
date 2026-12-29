// The 3DS host's window (window.h). ARKEYAN_DUMP_FRAME=f<N> (or e<N>, every Nth) saves both screens of that frame as
// <ARKEYAN_DUMP_PREFIX>frame-<N>.bmp. ARKEYAN_3DS_PRESS=<frame>=<what>;... holds a button (A, B, X, Y, L, R, START,
// SELECT, UP, DOWN, LEFT, RIGHT), a finger on the bottom screen (t<x>,<y>) or the circle pad (c<x>,<y>, -156 to 156, up
// positive) for 8 frames from that frame, or changes the emulated portal at that frame (place=<figure>, remove=<slot>,
// remove=all: the 3DS portal reads one toy at a time, so a run swaps them). The Toy Box draws over both screens.
#include "window.h"
#include "gpu/gpu.h"
#include "gpu/present_rect.h"
#include "host/env.h"
#include "host/local_portal.h"
#include "host/portal.h"
#include "host/portal_script.h"
#include "host/sdl_pad.h"
#include "host/settings.h"
#include "host/toybox.h"
#include "kernel.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// The Toy Box hands its picture to the Xbox host's renderer (gpu/gpu.h): these are the few of its functions it calls,
// kept here for the window to draw over the screens. All on the main thread: the Toy Box draws in ToyboxUpdate.
struct gpu::Texture
{
    int width, height;
    std::vector<uint8_t> pixels; // RGBA, straight alpha
};

namespace
{
    const gpu::Texture* g_overlay;
    uint64_t g_overlayVersion; // of what g_overlay holds
    uint64_t g_framesShown;
}

gpu::Texture* gpu::CreateTexture(const TextureDesc& desc)
{
    return new Texture{ int(desc.width), int(desc.height), std::vector<uint8_t>(size_t(desc.width) * desc.height * 4) };
}
void gpu::DestroyTexture(Texture* texture)
{
    if (g_overlay == texture)
        g_overlay = nullptr;
    delete texture;
}
void gpu::UploadTexture(Texture* texture, const void* data, uint32_t rowPitch, uint32_t, uint32_t)
{
    const size_t row = size_t(texture->width) * 4;
    for (int y = 0; y < texture->height; y++)
        memcpy(&texture->pixels[y * row], static_cast<const uint8_t*>(data) + size_t(y) * rowPitch, row);
    g_overlayVersion++;
}
void gpu::SetOverlay(const Texture* overlay)
{
    g_overlayVersion += overlay != g_overlay ? 1 : 0;
    g_overlay = overlay;
}
void gpu::Present(const Texture*) {}
bool gpu::ReadbackOutput(std::vector<uint32_t>&, uint32_t&, uint32_t&) { return false; }
uint64_t gpu::FramesPresented() { return g_framesShown; }
const char* gpu::BackendName() { return "SDL"; }

namespace ctr
{
    namespace
    {
        constexpr int TopWidth = 400, BottomWidth = 320, Height = 240;

        struct Key
        {
            SDL_Scancode key;
            uint32_t button;
        };
        constexpr Key Keys[] = {
            { SDL_SCANCODE_X, ButtonA },
            { SDL_SCANCODE_Z, ButtonB },
            { SDL_SCANCODE_S, ButtonX },
            { SDL_SCANCODE_A, ButtonY },
            { SDL_SCANCODE_Q, ButtonL },
            { SDL_SCANCODE_W, ButtonR },
            { SDL_SCANCODE_RETURN, ButtonStart },
            { SDL_SCANCODE_BACKSPACE, ButtonSelect },
            { SDL_SCANCODE_I, ButtonUp },
            { SDL_SCANCODE_K, ButtonDown },
            { SDL_SCANCODE_J, ButtonLeft },
            { SDL_SCANCODE_L, ButtonRight },
        };

        // The pad in the 3DS's layout: A to the right of the face buttons, B below.
        struct PadButton
        {
            SDL_GamepadButton pad;
            uint32_t button;
        };
        constexpr PadButton PadButtons[] = {
            { SDL_GAMEPAD_BUTTON_EAST, ButtonA },
            { SDL_GAMEPAD_BUTTON_SOUTH, ButtonB },
            { SDL_GAMEPAD_BUTTON_NORTH, ButtonX },
            { SDL_GAMEPAD_BUTTON_WEST, ButtonY },
            { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, ButtonL },
            { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, ButtonR },
            { SDL_GAMEPAD_BUTTON_START, ButtonStart },
            { SDL_GAMEPAD_BUTTON_BACK, ButtonSelect },
            { SDL_GAMEPAD_BUTTON_DPAD_UP, ButtonUp },
            { SDL_GAMEPAD_BUTTON_DPAD_DOWN, ButtonDown },
            { SDL_GAMEPAD_BUTTON_DPAD_LEFT, ButtonLeft },
            { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, ButtonRight },
        };

        // The pads (one player), less what the Toy Box takes: its shortcuts, and everything while one of its overlays
        // is open, the keyboard and the mouse too.
        void ReadInput(Host& host, SDL_Renderer* renderer, const RuntimeSettings& settings)
        {
            sdlpad::Pad pad;
            int count = 0;
            SDL_JoystickID* pads = SDL_GetGamepads(&count);
            for (int i = 0; i < count; i++)
            {
                SDL_Gamepad* gamepad = SDL_GetGamepadFromID(pads[i]);
                sdlpad::Add(pad, gamepad != nullptr ? gamepad : SDL_OpenGamepad(pads[i]));
            }
            SDL_free(pads);
            ToyboxSetPlayers(0, 0, pad.connected, false);
            const GamepadState physical = sdlpad::XboxState(pad);
            GamepadState state = physical;
            ToyboxFilterGamepad(state, &physical, &settings, 0);
            const bool open = ToyboxOverlayOpen();
            if (open)
                pad = {};
            else
                sdlpad::Apply(pad, state, physical);
            static const bool none[SDL_SCANCODE_COUNT] = {};
            const bool* keys = open ? none : ToyboxKeyboardState();
            uint32_t buttons = 0;
            for (const Key& key : Keys)
                if (keys[key.key])
                    buttons |= key.button;
            int x = (keys[SDL_SCANCODE_RIGHT] ? 156 : 0) - (keys[SDL_SCANCODE_LEFT] ? 156 : 0);
            int y = (keys[SDL_SCANCODE_UP] ? 156 : 0) - (keys[SDL_SCANCODE_DOWN] ? 156 : 0);
            for (const PadButton& button : PadButtons)
                if (pad.down[button.pad])
                    buttons |= button.button;
            const int stickX = pad.axis[SDL_GAMEPAD_AXIS_LEFTX] * 156 / 32767;
            const int stickY = -pad.axis[SDL_GAMEPAD_AXIS_LEFTY] * 156 / 32767;
            if (std::abs(stickX) > std::abs(x))
                x = stickX;
            if (std::abs(stickY) > std::abs(y))
                y = stickY;
            host.buttons = buttons;
            host.circleX = std::clamp(x, -156, 156);
            host.circleY = std::clamp(y, -156, 156);

            // The mouse, held on the bottom screen, is a finger on it.
            float mouseX = 0, mouseY = 0;
            const SDL_MouseButtonFlags mouse = SDL_GetMouseState(&mouseX, &mouseY);
            SDL_RenderCoordinatesFromWindow(renderer, mouseX, mouseY, &mouseX, &mouseY);
            const int touchX = int(mouseX) - (TopWidth - BottomWidth) / 2, touchY = int(mouseY) - Height;
            const bool touching = !open && !ToyboxKeysDriveOverlay() && (mouse & SDL_BUTTON_LMASK) != 0 &&
                                  touchX >= 0 && touchX < BottomWidth && touchY >= 0 && touchY < Height;
            if (touching)
            {
                host.touchX = uint32_t(touchX);
                host.touchY = uint32_t(touchY);
            }
            host.touching = touching;
        }

        struct Press
        {
            uint64_t frame = 0;
            uint32_t buttons = 0;
            int touchX = -1, touchY = -1;
            bool circle = false;
            int circleX = 0, circleY = 0;
            portalscript::Item portal;
        };

        std::vector<Press> ScriptedPresses()
        {
            static constexpr std::pair<const char*, uint32_t> Names[] = { { "A", ButtonA }, { "B", ButtonB },
                { "X", ButtonX }, { "Y", ButtonY }, { "L", ButtonL }, { "R", ButtonR }, { "START", ButtonStart },
                { "SELECT", ButtonSelect }, { "UP", ButtonUp }, { "DOWN", ButtonDown }, { "LEFT", ButtonLeft },
                { "RIGHT", ButtonRight } };
            std::vector<Press> presses;
            const char* value = arkeyanenv::Get("ARKEYAN_3DS_PRESS");
            for (const char* at = value; at != nullptr && *at != 0;)
            {
                Press press;
                char* end = nullptr;
                press.frame = strtoull(at, &end, 10);
                if (*end != '=')
                    break;
                const std::string what(end + 1, strcspn(end + 1, ";"));
                if (what.size() > 1 && what[0] == 't')
                    sscanf(what.c_str() + 1, "%d,%d", &press.touchX, &press.touchY);
                press.portal = portalscript::Parse(what);
                if (what.size() > 1 && what[0] == 'c')
                    press.circle = sscanf(what.c_str() + 1, "%d,%d", &press.circleX, &press.circleY) == 2;
                for (const auto& [name, button] : Names)
                    if (what == name)
                        press.buttons = button;
                presses.push_back(press);
                at = end + 1 + what.size();
                at += *at == ';' ? 1 : 0;
            }
            return presses;
        }

        // The Toy Box's picture over the whole window, letterboxed as the Xbox host's renderer draws it (the Toy Box
        // maps the mouse the same way).
        void DrawOverlay(SDL_Renderer* renderer, SDL_Texture*& texture)
        {
            static uint64_t uploaded;
            if (g_overlay == nullptr)
                return;
            float width = 0, height = 0;
            if (texture == nullptr || (SDL_GetTextureSize(texture, &width, &height) &&
                                          (int(width) != g_overlay->width || int(height) != g_overlay->height)))
            {
                SDL_DestroyTexture(texture);
                texture = SDL_CreateTexture(
                    renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, g_overlay->width, g_overlay->height);
                if (texture == nullptr)
                    return;
                SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
                uploaded = 0;
            }
            if (uploaded != g_overlayVersion)
            {
                SDL_UpdateTexture(texture, nullptr, g_overlay->pixels.data(), g_overlay->width * 4);
                uploaded = g_overlayVersion;
            }
            int outputWidth = 0, outputHeight = 0;
            SDL_GetCurrentRenderOutputSize(renderer, &outputWidth, &outputHeight);
            const gpu::presentrect::Rect to = gpu::presentrect::Fit(
                uint32_t(g_overlay->width), uint32_t(g_overlay->height), outputWidth, outputHeight, false);
            SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
            const SDL_FRect rect{ float(to.x), float(to.y), float(to.width), float(to.height) };
            SDL_RenderTexture(renderer, texture, nullptr, &rect);
            SDL_SetRenderLogicalPresentation(renderer, TopWidth, Height * 2, SDL_LOGICAL_PRESENTATION_LETTERBOX);
        }

        // The Toy Box's keys and pad shortcuts every game shares ([input] key_toybox, pad_toybox...), as the Wii host
        // reads them. The pad's buttons are not remapped on the 3DS host.
        const RuntimeSettings& ToyboxSettings()
        {
            static RuntimeSettings settings;
            std::vector<std::string> warnings;
            std::string error;
            char program[] = "ArkeyanCtrRuntime";
            char* arguments[] = { program, nullptr };
            if (!ParseSettings(
                    LoadLauncherConfig(LauncherConfigPath()), ARKEYAN_GAME_ID,
                    [](const char* name) { return arkeyanenv::Get(name); }, 1, arguments, settings, warnings, error))
                warnings.push_back(error);
            for (const std::string& warning : warnings)
                fprintf(stderr, "[settings] %s\n", warning.c_str());
            settings.padMap = {};
            return settings;
        }

        void Dump(uint64_t frame, const std::vector<uint32_t>& top, const std::vector<uint32_t>& bottom)
        {
            static const char* value = arkeyanenv::Get("ARKEYAN_DUMP_FRAME");
            static const uint64_t wanted = value != nullptr && *value != 0 ? strtoull(value + 1, nullptr, 10) : 0;
            if (wanted == 0 || (*value == 'e' ? frame % wanted != 0 : frame != wanted))
                return;
            SDL_Surface* picture = SDL_CreateSurface(TopWidth, Height * 2, SDL_PIXELFORMAT_RGBA32);
            if (picture == nullptr)
                return;
            SDL_FillSurfaceRect(picture, nullptr, 0);
            for (int y = 0; y < Height; y++)
            {
                auto* row = static_cast<uint8_t*>(picture->pixels) + y * picture->pitch;
                memcpy(row, &top[size_t(y) * TopWidth], TopWidth * 4);
                memcpy(static_cast<uint8_t*>(picture->pixels) + (y + Height) * picture->pitch +
                           (TopWidth - BottomWidth) / 2 * 4,
                    &bottom[size_t(y) * BottomWidth], BottomWidth * 4);
            }
            const char* prefix = arkeyanenv::Get("ARKEYAN_DUMP_PREFIX");
            const std::string path =
                std::string(prefix != nullptr ? prefix : "") + "frame-" + std::to_string(frame) + ".bmp";
            SDL_SaveBMP(picture, path.c_str());
            SDL_DestroySurface(picture);
            Kernel::Log("frame %llu saved as %s", static_cast<unsigned long long>(frame), path.c_str());
        }
    }

    PicaEngines::PicaEngines(uint8_t* base)
        : m_gpu([base](uint32_t physical, size_t size) -> uint8_t* {
              const uint32_t address = VirtualOf(physical);
              if (address == 0 || size == 0 || VirtualOf(uint32_t(physical + size - 1)) != address + size - 1)
                  return nullptr;
              return base + address;
          })
    {}

    void PicaEngines::RunCommandList(uint32_t address, uint32_t size, const uint8_t* data)
    {
        std::lock_guard lock(m_lock);
        m_gpu.RunCommandList(address, size, data);
    }

    void PicaEngines::MemoryFill(uint32_t start, uint32_t end, uint32_t value, uint32_t control)
    {
        std::lock_guard lock(m_lock);
        m_gpu.MemoryFill(start, end, value, control);
    }

    void PicaEngines::DisplayTransfer(
        uint32_t input, uint32_t output, uint32_t inputSize, uint32_t outputSize, uint32_t flags)
    {
        std::lock_guard lock(m_lock);
        m_gpu.DisplayTransfer(input, output, inputSize, outputSize, flags);
    }

    void PicaEngines::TextureCopy(
        uint32_t input, uint32_t output, uint32_t size, uint32_t inputLine, uint32_t outputLine, uint32_t flags)
    {
        std::lock_guard lock(m_lock);
        m_gpu.TextureCopy(input, output, size, inputLine, outputLine, flags);
    }

    bool PicaEngines::Picture(const Screen& screen, int width, int height, uint32_t* rgba)
    {
        const uint32_t physical = PhysicalOf(screen.address);
        if (physical == 0)
            return false;
        // Busy drawing: the window keeps the last picture rather than wait (and stop reading the pad) for the GPU.
        std::unique_lock lock(m_lock, std::try_to_lock);
        if (!lock)
            return false;
        return m_gpu.DecodeScreen(physical, screen.format, screen.stride, width, height, rgba);
    }

    bool RunWindow(Host& host, PicaEngines& gpu, std::chrono::steady_clock::time_point end)
    {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
            return false;
        host.portal = localportal::Start(); // after SDL_Init: a real portal is found through SDL's HID
        // The offscreen driver of the scripted runs has no OpenGL: the window takes no graphics context, the
        // renderer draws on the CPU.
        const bool offscreen = SDL_strcmp(SDL_GetCurrentVideoDriver(), "offscreen") == 0;
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, "Arkeyan 3DS");
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, TopWidth * 2);
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, Height * 4);
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, Sint64(SDL_WINDOW_RESIZABLE));
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_EXTERNAL_GRAPHICS_CONTEXT_BOOLEAN, offscreen);
        SDL_Window* window = SDL_CreateWindowWithProperties(properties);
        SDL_DestroyProperties(properties);
        SDL_Renderer* renderer =
            window != nullptr ? SDL_CreateRenderer(window, offscreen ? "software" : nullptr) : nullptr;
        if (renderer == nullptr)
            return false;
        SDL_SetRenderLogicalPresentation(renderer, TopWidth, Height * 2, SDL_LOGICAL_PRESENTATION_LETTERBOX);
        SDL_Texture* topTexture =
            SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, TopWidth, Height);
        SDL_Texture* bottomTexture =
            SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, BottomWidth, Height);
        SDL_SetTextureScaleMode(topTexture, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureScaleMode(bottomTexture, SDL_SCALEMODE_NEAREST);
        std::vector<uint32_t> top(size_t(TopWidth) * Height, 0xFF000000),
            bottom(size_t(BottomWidth) * Height, 0xFF000000);
        SDL_Texture* overlayTexture = nullptr;
        const RuntimeSettings& settings = ToyboxSettings();
        ToyboxSetKeys(settings.toyboxKeys, settings.toyboxTab);
        // Real portal: the seats are read-only. Not the F3 menu, nor opening by itself on the game's prompt (no game
        // adapter).
        ToyboxInit(window);

        const std::vector<Press> presses = ScriptedPresses();
        auto next = std::chrono::steady_clock::now();
        for (uint64_t frame = 1; std::chrono::steady_clock::now() < end; frame++)
        {
            SDL_Event event;
            while (SDL_PollEvent(&event))
            {
                if (event.type == SDL_EVENT_QUIT)
                    return true;
                if (ToyboxHandleEvent(event))
                    continue;
                localportal::HandleEvent(event);
            }
            ReadInput(host, renderer, settings);
            ToyboxUpdate();
            for (const Press& press : presses)
            {
                if (frame == press.frame && press.portal.kind == portalscript::Item::Kind::Place)
                    PortalPlaceFigureAt(press.portal.path, 0); // the 3DS portal has one place
                else if (frame == press.frame && press.portal.kind == portalscript::Item::Kind::Remove)
                    PortalRemoveFigure(press.portal.slot);
                else if (frame == press.frame && press.portal.kind == portalscript::Item::Kind::RemoveAll)
                    PortalRemoveAllFigures();
                if (frame >= press.frame && frame < press.frame + 8)
                {
                    host.buttons |= press.buttons;
                    if (press.touchX >= 0)
                    {
                        host.touchX = uint32_t(press.touchX);
                        host.touchY = uint32_t(press.touchY);
                        host.touching = true;
                    }
                    if (press.circle)
                    {
                        host.circleX = std::clamp(press.circleX, -156, 156);
                        host.circleY = std::clamp(press.circleY, -156, 156);
                    }
                }
            }
            next += std::chrono::microseconds(16715); // the LCDs' 59.83 Hz
            std::this_thread::sleep_until(next);
            host.VBlank();

            Screen topScreen, bottomScreen;
            {
                std::lock_guard lock(host.screensLock);
                topScreen = host.top;
                bottomScreen = host.bottom;
            }
            gpu.Picture(topScreen, TopWidth, Height, top.data());
            gpu.Picture(bottomScreen, BottomWidth, Height, bottom.data());
            Dump(frame, top, bottom);
            SDL_UpdateTexture(topTexture, nullptr, top.data(), TopWidth * 4);
            SDL_UpdateTexture(bottomTexture, nullptr, bottom.data(), BottomWidth * 4);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
            const SDL_FRect topRect{ 0, 0, TopWidth, Height };
            const SDL_FRect bottomRect{ (TopWidth - BottomWidth) / 2.0f, Height, BottomWidth, Height };
            SDL_RenderTexture(renderer, topTexture, nullptr, &topRect);
            SDL_RenderTexture(renderer, bottomTexture, nullptr, &bottomRect);
            DrawOverlay(renderer, overlayTexture);
            SDL_RenderPresent(renderer);
            g_framesShown++;
        }
        return true;
    }
}
