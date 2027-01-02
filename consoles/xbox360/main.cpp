#include "netplay/clock.h"
#include "netplay/session_runtime.h"
#include "host/active_device.h"
#include "host/audio.h"
#include "host/collection/collection.h"
#include "host/collection/datadir.h"
#include "host/collection/progress.h"
#include "host/collection/presence.h"
#include "host/collection/save_backup.h"
#include "host/display.h"
#include "host/env.h"
#include "host/freeze_watch.h"
#include "host/pad_twin.h"
#include "host/game_options.h"
#include "host/gamemenu.h"
#include "host/glyphs.h"
#include "host/input.h"
#include "host/launcher.h"
#include "host/log.h"
#include "host/mouse_input.h"
#include "host/pad_key.h"
#include "host/pad_map.h"
#include "host/player_devices.h"
#include "host/portable.h"
#include "host/portal.h"
#include "host/recomp_achievements.h"
#include "host/sdl_hints.h"
#include "host/settings.h"
#include "host/shader_wait.h"
#include "host/xex_title.h"
#include "host/texture_pack.h"
#include "host/touch.h"
#include "host/pause.h"
#include "host/shared_collection.h"
#include "host/toybox.h"
#include "host/toybox/look.h"
#include "host/toybox_remote.h"
#include "gpu/gpu.h"
#include "gpu/first_frame.h"
#include "gpu/metal_shaders.h"
#include "gpu/no_gpu.h"
#include "d3d/ultrawide.h"
#include "d3d/upscale.h"
#include "kernel/video.h"
#include "language.h"
#include "kernel/xam_achievements.h"
#include "game.h"
#include "loader.h"
#include "memory.h"
#include "platform/platform.h"
#include "gpu/frame_stats.h"
#include "gpu/fsr/framegen.h"
#include "gpu/fsr/framegen_rules.h"
#include "thread.h"
#include "vfs.h"
#include "write_watch.h"
#include <SDL3/SDL.h>
#include <stb_image.h>
#include <stb_image_write.h>
#include <cstdio>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <cstring>
#include <iterator>
#include <utility>
#include <vector>
#ifdef __APPLE__
#include <objc/message.h>
#include <objc/runtime.h>
#endif
#ifdef __ANDROID__
#include "host/android_device.h"
#include <SDL3/SDL_main.h> // main becomes the SDL_main SDL's activity calls
#endif

// The window went away without a close request (SDL_EVENT_WINDOW_HIDDEN: on macOS an NSWindow closed or ordered out
// without windowShouldClose); SDL sends no SDL_EVENT_QUIT then, and the game ran on with no window. Cmd+H hides the
// window too, so a hidden application is not that case. Minimizing sends SDL_EVENT_WINDOW_MINIMIZED instead.
static bool IsWindowGone()
{
#ifdef __APPLE__
    id application = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(
        objc_getClass("NSApplication"), sel_registerName("sharedApplication"));
    return !reinterpret_cast<BOOL (*)(id, SEL)>(objc_msgSend)(application, sel_registerName("isHidden"));
#else
    return false;
#endif
}

static void OnFault(const char* description, const void* hostAddress)
{
    auto* address = static_cast<const uint8_t*>(hostAddress);
    if (address >= g_memory.base && address < g_memory.base + 0x100000000ull)
        fprintf(stderr, "\nFault (%s) at guest address 0x%08X\n", description, uint32_t(address - g_memory.base));
    else
        fprintf(stderr, "\nFault (%s) at host address %p\n", description, hostAddress);
    PrintGuestLocation();
}

// Keyboard bindings (settings, [input] key_<action>; Escape is also back) and the gamepad.
struct HostInput
{
    bool keyboard = true; // this player reads the keyboard (host/player_devices.h)
    SDL_Scancode keys[std::size(g_keyActions)];
    PadMap padMap;                  // what each pad button does (the keyboard has its own keys)
    std::string rumble[2];          // off, low, normal, strong, per player
    bool raw = false; // the pad as it is, no keyboard and no remapping (the F3 menu's Commands page waits for a button)
    bool pad = true; // this frame: the pad is read (Automatic reads the last device used, host/active_device.h)
};

// Whether a key of the keyboard's bindings, or Escape, is held.
static bool KeyboardHeld(const HostInput& input)
{
    const bool* keys = ToyboxKeyboardState();
    if (keys[SDL_SCANCODE_ESCAPE])
        return true;
    for (SDL_Scancode key : input.keys)
        if (key != SDL_SCANCODE_UNKNOWN && keys[key])
            return true;
    return false;
}

// The pad as it is: no remapping, no keyboard.
static GamepadState ReadPhysicalPad(SDL_Gamepad* gamepad)
{
    static const std::pair<SDL_GamepadButton, uint16_t> buttons[] = {
        { SDL_GAMEPAD_BUTTON_DPAD_UP, Button::DpadUp },
        { SDL_GAMEPAD_BUTTON_DPAD_DOWN, Button::DpadDown },
        { SDL_GAMEPAD_BUTTON_DPAD_LEFT, Button::DpadLeft },
        { SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Button::DpadRight },
        { SDL_GAMEPAD_BUTTON_START, Button::Start },
        { SDL_GAMEPAD_BUTTON_BACK, Button::Back },
        { SDL_GAMEPAD_BUTTON_TOUCHPAD, Button::Back }, // PS4 / PS5: the touchpad's click is BACK too (its glyph)
        { SDL_GAMEPAD_BUTTON_LEFT_STICK, Button::LeftThumb },
        { SDL_GAMEPAD_BUTTON_RIGHT_STICK, Button::RightThumb },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, Button::LeftShoulder },
        { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, Button::RightShoulder },
        { SDL_GAMEPAD_BUTTON_SOUTH, Button::A },
        { SDL_GAMEPAD_BUTTON_EAST, Button::B },
        { SDL_GAMEPAD_BUTTON_WEST, Button::X },
        { SDL_GAMEPAD_BUTTON_NORTH, Button::Y },
        { SDL_GAMEPAD_BUTTON_GUIDE, Button::Home },
    };
    GamepadState pad;
    for (const auto& [sdlButton, button] : buttons)
    {
        if (SDL_GetGamepadButton(gamepad, sdlButton))
            pad.buttons |= button;
    }
    auto axis = [&](SDL_GamepadAxis a) { return SDL_GetGamepadAxis(gamepad, a); };
    pad.thumbLX = axis(SDL_GAMEPAD_AXIS_LEFTX);
    pad.thumbLY = int16_t(-std::max(-32767, int(axis(SDL_GAMEPAD_AXIS_LEFTY))));
    pad.thumbRX = axis(SDL_GAMEPAD_AXIS_RIGHTX);
    pad.thumbRY = int16_t(-std::max(-32767, int(axis(SDL_GAMEPAD_AXIS_RIGHTY))));
    pad.leftTrigger = uint8_t(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) >> 7);
    pad.rightTrigger = uint8_t(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) >> 7);
    return pad;
}

static uint8_t ReadPaddles(SDL_Gamepad* gamepad)
{
    static constexpr SDL_GamepadButton buttons[PadPaddleCount] = { SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1,
        SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2 };
    uint8_t held = 0;
    for (int i = 0; i < PadPaddleCount; i++)
        if (SDL_GetGamepadButton(gamepad, buttons[i]))
            held |= uint8_t(1u << i);
    return held;
}

// The saves' lock (save_backup.h), held from the start to the end: no second copy, restore or import meanwhile.
static savebackup::SavesLock g_savesLock;

// Desktop Windows: D3D12 showed nothing (gpu/first_frame.h). Vulkan for this game from now on, then a new start: the
// launcher starts the game again when it said it would (ARKEYAN_LAUNCHER_RESTARTS=1), else a new copy starts here. Both get
// ARKEYAN_GPU_BACKEND=vulkan, so a settings file that could not be written never brings D3D12 back: no loop. Called from
// the GPU's watch thread while the game's threads may be stuck on the GPU: the exit does not wait for them.
static void SwitchToVulkan(const char* why)
{
    const std::string path = LauncherConfigPath();
    LauncherConfig config = LoadLauncherConfig(path);
    gpu::firstframe::WriteSwitch(config, std::string(ARKEYAN_GAME_ID) + ".video", why);
    if (SaveLauncherConfig(path, config))
        fprintf(stderr, "[gpu] this game starts with Vulkan from now on: gpu_backend = vulkan in [%s.video]\n",
            ARKEYAN_GAME_ID);
    else
        fprintf(stderr, "[gpu] cannot write %s: Vulkan for this start only\n", path.c_str());
    savebackup::SetGameRunning(false); // the new copy must not find this one's marker, nor its lock
    g_savesLock.Release();
    const bool launcher = arkeyanenv::Get("ARKEYAN_LAUNCHER_RESTARTS") != nullptr;
    if (launcher)
        fprintf(stderr, "[gpu] restarting with Vulkan: the launcher starts the game again\n");
    else if (PlatformStartAgain("ARKEYAN_GPU_BACKEND", "vulkan"))
        fprintf(stderr, "[gpu] restarting with Vulkan: a new copy of the game started\n");
    else
        fprintf(stderr, "[gpu] could not start the game again: start it again, it will use Vulkan\n");
    LogEnd(logtext::Reason::Restart);
    PlatformExitProcess(gpu::firstframe::RestartExitCode);
}

static HostInput MakeHostInput(const RuntimeSettings& settings)
{
    HostInput input;
    for (size_t i = 0; i < std::size(g_keyActions); i++)
        input.keys[i] = SDL_GetScancodeFromName(settings.keys[i].c_str());
    input.padMap = settings.padMap;
    input.rumble[0] = settings.rumble[0];
    input.rumble[1] = settings.rumble[1];
    return input;
}

#ifdef __ANDROID__
// The install's movie pass runs the game headless in front of the player: Android freezes an app sent to the
// background, and the pass then times out with movies left black. A plain screen says to leave it open.
static void DrawHeadlessNotice()
{
    static SDL_Renderer* renderer = [] {
        SDL_Window* window =
            SDL_InitSubSystem(SDL_INIT_VIDEO) ? SDL_CreateWindow("", 0, 0, SDL_WINDOW_FULLSCREEN) : nullptr;
        return window != nullptr ? SDL_CreateRenderer(window, nullptr) : nullptr;
    }();
    if (renderer == nullptr)
        return;
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    int width = 0, height = 0;
    SDL_GetRenderOutputSize(renderer, &width, &height);
    const float scale = std::max(1.0f, std::floor(float(height) / 270));
    SDL_SetRenderScale(renderer, scale, scale);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    // The install's count of the shaders found (ARKEYAN_MOVIE_PROGRESS: "<found> <needed>"), read twice a second.
    static std::string count;
    static uint64_t readAt = 0;
    if (const char* path = arkeyanenv::Get("ARKEYAN_MOVIE_PROGRESS"); path != nullptr && SDL_GetTicks() >= readAt)
    {
        readAt = SDL_GetTicks() + 500;
        unsigned found = 0, needed = 0;
        if (FILE* file = fopen(path, "rb"))
        {
            if (fscanf(file, "%u %u", &found, &needed) == 2 && needed != 0)
                count = found >= needed ? "Done: you can close this screen."
                                        : std::to_string(found) + " of " + std::to_string(needed) + " found";
            fclose(file);
        }
    }
    const char* const lines[] = { "Preparing the game's movies.", "Leave this screen open: it closes by itself.",
        count.c_str() };
    for (size_t i = 0; i < std::size(lines); i++)
        SDL_RenderDebugText(renderer,
            (float(width) / scale - float(strlen(lines[i])) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE) / 2,
            float(height) / scale / 2 + float(i) * 2 * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE -
                SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE,
            lines[i]);
    SDL_RenderPresent(renderer);
}
#endif

// The on-screen touch buttons (host/touch.h): the fingers, and the pointer events SDL makes of a touch (sent before the
// finger's), dropped when a control takes the touch. A key or a pad button hides the buttons. True: the event is theirs.
static bool TouchEvent(const SDL_Event& event, SDL_Window* window)
{
    touch::Pad& pad = touch::Current();
    if (!pad.Enabled() || window == nullptr)
        return false;
    static bool pointerTaken = false; // a pointer press on a control, until its release
    int width = 0, height = 0;
    SDL_GetWindowSize(window, &width, &height);
    float x = 0, y = 0;
    auto canvas = [&](float windowX, float windowY) {
        toybox::look::WindowToCanvas(windowX, windowY, width, height, toybox::look::CanvasHeight(), x, y);
    };
    switch (event.type)
    {
    case SDL_EVENT_FINGER_DOWN:
        if (ToyboxOverlayOpen()) // the overlay takes the touch as a pointer
            return false;
        canvas(event.tfinger.x * float(width), event.tfinger.y * float(height));
        pad.Down(event.tfinger.fingerID, x, y);
        return true;
    case SDL_EVENT_FINGER_MOTION:
        canvas(event.tfinger.x * float(width), event.tfinger.y * float(height));
        pad.Move(event.tfinger.fingerID, x, y);
        return true;
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: pad.Up(event.tfinger.fingerID); return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.which != SDL_TOUCH_MOUSEID || ToyboxOverlayOpen())
            return false;
        canvas(event.button.x, event.button.y);
        pointerTaken = pad.Takes(x, y);
        return pointerTaken;
    case SDL_EVENT_MOUSE_MOTION: return event.motion.which == SDL_TOUCH_MOUSEID && pointerTaken;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return event.button.which == SDL_TOUCH_MOUSEID && std::exchange(pointerTaken, false);
    case SDL_EVENT_KEY_DOWN:
        // Android's back and volume keys are the device's, not a keyboard in use.
        if (event.key.scancode != SDL_SCANCODE_AC_BACK && event.key.scancode != SDL_SCANCODE_VOLUMEUP &&
            event.key.scancode != SDL_SCANCODE_VOLUMEDOWN)
            pad.Hide();
        return false;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: pad.Hide(); return false;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (std::abs(event.gaxis.value) > 16000)
            pad.Hide();
        return false;
    default: return false;
    }
}

// `mouse`: the actions the mouse holds (Player 1's, host/mouse_input.h), else nullptr.
static GamepadState ReadHostGamepad(
    const HostInput& input, SDL_Gamepad* gamepad, const bool* mouse = nullptr, GamepadState* physical = nullptr)
{
    GamepadState state;
    if (physical != nullptr)
        *physical = {};
    if ((input.keyboard || mouse != nullptr) && !input.raw)
    {
        const bool* keys = ToyboxKeyboardState();
        auto held = [&](size_t action) {
            return (input.keyboard && keys[input.keys[action]]) || (mouse != nullptr && mouse[action]);
        };
        // g_keyActions order: a b x y start back lb rb lt rt, left stick, right stick, d-pad.
        static const uint16_t buttons[] = { Button::A, Button::B, Button::X, Button::Y, Button::Start, Button::Back,
            Button::LeftShoulder, Button::RightShoulder };
        for (size_t i = 0; i < std::size(buttons); i++)
            if (held(i))
                state.buttons |= buttons[i];
        static const uint16_t dpad[] = { Button::DpadUp, Button::DpadDown, Button::DpadLeft, Button::DpadRight };
        for (size_t i = 0; i < std::size(dpad); i++)
            if (held(18 + i))
                state.buttons |= dpad[i];
        if (input.keyboard && keys[SDL_SCANCODE_ESCAPE])
            state.buttons |= Button::Back;
        state.leftTrigger = held(8) ? 255 : 0;
        state.rightTrigger = held(9) ? 255 : 0;
        state.thumbLY = int16_t((held(10) - held(11)) * 32767);
        state.thumbLX = int16_t((held(13) - held(12)) * 32767);
        state.thumbRY = int16_t((held(14) - held(15)) * 32767);
        state.thumbRX = int16_t((held(17) - held(16)) * 32767);
    }

    if (gamepad != nullptr)
    {
        GamepadState pad = ReadPhysicalPad(gamepad);
        if (physical != nullptr)
            *physical = pad;
        if (!input.pad && !input.raw)
            return state;
        if (!input.raw)
            pad = RemapPad(pad, input.padMap, ReadPaddles(gamepad));
        state.buttons |= pad.buttons;
        if (state.thumbLX == 0)
            state.thumbLX = pad.thumbLX;
        if (state.thumbLY == 0)
            state.thumbLY = pad.thumbLY;
        if (state.thumbRX == 0)
            state.thumbRX = pad.thumbRX;
        if (state.thumbRY == 0)
            state.thumbRY = pad.thumbRY;
        state.leftTrigger = std::max(state.leftTrigger, pad.leftTrigger);
        state.rightTrigger = std::max(state.rightTrigger, pad.rightTrigger);
    }
    return state;
}

// Sends what the title asked for (XamInputSetState) to the user's pad, scaled by the player's rumble setting. SDL stops a
// rumble after its duration, so a running one is sent again every half second.
static void SendRumble(int user, SDL_Gamepad* gamepad, const std::string& strength)
{
    static uint16_t lastLeft[MaxUsers] = {}, lastRight[MaxUsers] = {};
    static uint64_t sentAt[MaxUsers] = {};
    static SDL_Gamepad* lastPad[MaxUsers] = {};
    uint16_t asked[2] = {};
    uint32_t serial = 0;
    GetHostVibration(user, asked[0], asked[1], serial);
    const uint16_t left = gamepad != nullptr ? ScaleRumble(asked[0], strength) : 0;
    const uint16_t right = gamepad != nullptr ? ScaleRumble(asked[1], strength) : 0;
    const uint64_t now = SDL_GetTicks();
    const bool changed = left != lastLeft[user] || right != lastRight[user] || gamepad != lastPad[user];
    if (!changed && ((left | right) == 0 || now - sentAt[user] < 500))
        return;
    if (gamepad != nullptr)
        SDL_RumbleGamepad(gamepad, left, right, (left | right) != 0 ? 1000 : 0);
    if (changed && gamepad != nullptr)
        fprintf(stderr, "[input] rumble player %d: the game asked %u/%u, %s: %u/%u\n", user + 1, unsigned(asked[0]),
            unsigned(asked[1]), strength.c_str(), unsigned(left), unsigned(right));
    lastLeft[user] = left;
    lastRight[user] = right;
    lastPad[user] = gamepad;
    sentAt[user] = now;
}

static std::string GuidText(SDL_JoystickID id)
{
    char text[33] = {};
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), text, sizeof(text));
    return text;
}

// A pad's log text (host/pad_key.h): its name, [input] gamepad= key, GUID, vendor and product.
static std::string GamepadText(SDL_JoystickID id)
{
    std::vector<SDL_JoystickID> ids;
    const std::vector<padkey::Pad> pads = padkey::Connected(&ids);
    const std::vector<std::string> keys = padkey::Keys(pads);
    for (size_t i = 0; i < ids.size(); i++)
        if (ids[i] == id)
            return padkey::Describe(id, pads[i], keys[i]);
    return "(gone)";
}

// The size of the display the window is on (ultrawide::SceneShape: the scene is made for it when the window is
// narrower), 0x0 when SDL does not know it. ARKEYAN_DISPLAY_SIZE=<width>x<height> replaces it (offscreen test runs, whose
// display is 1024x768).
static ultrawide::Shape WindowDisplay(SDL_Window* window)
{
    if (const char* size = arkeyanenv::Get("ARKEYAN_DISPLAY_SIZE"))
    {
        if (int w = 0, h = 0; sscanf(size, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
            return { uint32_t(w), uint32_t(h) };
        return {};
    }
    SDL_Rect bounds;
    if (const SDL_DisplayID display = SDL_GetDisplayForWindow(window);
        display != 0 && SDL_GetDisplayBounds(display, &bounds) && bounds.w > 0 && bounds.h > 0)
        return { uint32_t(bounds.w), uint32_t(bounds.h) };
    return {};
}

// The window's shape for ultrawide (d3d/ultrawide.h), each pass of the main loop: a resize, a fullscreen toggle or a
// minimised window (ignored). ARKEYAN_WINDOW_SCRIPT="<seconds>:<width>x<height>,..." resizes the window at those times, and
// "<seconds>:min" / "<seconds>:restore" minimise and restore it (test runs, offscreen included: the offscreen output
// follows the window).
static void FollowWindowShape(SDL_Window* window)
{
    struct Step
    {
        double at;
        int width, height; // 0x0: minimise, -1x-1: restore
    };
    static std::vector<Step> steps;
    static size_t next = 0;
    static bool loaded = false;
    if (!loaded)
    {
        loaded = true;
        if (const char* script = arkeyanenv::Get("ARKEYAN_WINDOW_SCRIPT"))
            for (std::string text = script; !text.empty();)
            {
                const size_t comma = std::min(text.find(','), text.size());
                const std::string item = text.substr(0, comma);
                Step step{};
                if (sscanf(item.c_str(), "%lf:%dx%d", &step.at, &step.width, &step.height) == 3 && step.width > 0 &&
                    step.height > 0)
                    steps.push_back(step);
                else if (sscanf(item.c_str(), "%lf:", &step.at) == 1 && item.ends_with(":min"))
                    steps.push_back({ step.at, 0, 0 });
                else if (sscanf(item.c_str(), "%lf:", &step.at) == 1 && item.ends_with(":restore"))
                    steps.push_back({ step.at, -1, -1 });
                text.erase(0, std::min(comma + 1, text.size()));
            }
    }
    if (next < steps.size() && SDL_GetTicksNS() / 1e9 >= steps[next].at)
    {
        const Step& step = steps[next++];
        fprintf(stderr, "[ultrawide] test: window %s %dx%d\n",
            step.width > 0 ? "resized to" : (step.width == 0 ? "minimised" : "restored"), step.width, step.height);
        if (step.width > 0)
            SDL_SetWindowSize(window, step.width, step.height);
        else if (step.width == 0)
            SDL_MinimizeWindow(window);
        else
            SDL_RestoreWindow(window);
    }
    int width = 0, height = 0;
    if (SDL_GetWindowSizeInPixels(window, &width, &height))
        ultrawide::WindowSize(uint32_t(std::max(width, 0)), uint32_t(std::max(height, 0)),
            (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0, SDL_GetTicks());
}

// --list-gamepads: gamepads can take a moment to show up after SDL starts.
static void ListGamepads()
{
    SDL_Init(SDL_INIT_GAMEPAD);
    for (uint64_t end = SDL_GetTicks() + 500; SDL_GetTicks() < end;)
    {
        SDL_PumpEvents();
        SDL_Delay(20);
    }
    const std::vector<padkey::Pad> pads = padkey::Connected();
    if (pads.empty())
        printf("No gamepad connected.\n");
    const std::vector<std::string> keys = padkey::Keys(pads), labels = padkey::Labels(pads, "Gamepad");
    for (size_t i = 0; i < pads.size(); i++)
        printf("%s  %s\n", keys[i].c_str(), labels[i].c_str());
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--prepare-shaders") // before any of the player's files is touched
        return gpu::PrepareShaders();
#ifdef __ANDROID__
    androiddevice::UseAppStorage();
#endif
    sdlhints::ApplyStartup();
    datadir::MigrateOnce(); // the older folders into <data root> (datadir.h), before any path is used
    const GameInfo& game = *FindGame(ARKEYAN_GAME_ID); // the game this runtime was built for (-DARKEYAN_GAME)
    // A portable's figures and keys, before the settings are read.
    const std::string firstLaunch = portable::FirstLaunch(game, collection::Folder());
    RuntimeSettings settings;
    std::vector<std::string> warnings;
    std::string error;
    bool parsed =
        ParseSettings(LoadLauncherConfig(LauncherConfigPath()), game.id, getenv, argc, argv, settings, warnings, error);
    if (parsed && settings.portalProbe)
        return PortalProbeMain();
    if (parsed && settings.portalToys)
        return PortalToysMain();
    if (parsed && !settings.help && !settings.version && !settings.listGamepads)
    {
        LogInit();
        LogHeader(settings, { game.name, ARKEYAN_GAME_VERSION, "Xbox 360" });
        if (!firstLaunch.empty())
            fprintf(stderr, "%s\n", firstLaunch.c_str());
    }
    for (const std::string& warning : warnings)
        fprintf(stderr, "[settings] %s\n", warning.c_str());
    if (!parsed)
    {
        fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    if (settings.help)
    {
        printf("%s", SettingsHelp(game.runtime).c_str());
        return 0;
    }
    if (settings.version)
    {
        printf("ArkeyanRuntime %s\n", ARKEYAN_VERSION);
        return 0;
    }
    if (settings.listGamepads)
    {
        ListGamepads();
        return 0;
    }

    // One copy of the game at a time: the installed game and a portable one share the saves, and so the running game's
    // marker and the saves' lock (save_backup.h). The lock also refuses a start while the launcher restores or imports.
    if (savebackup::GameRunning() || !g_savesLock.Acquire())
    {
        const std::string message = std::string(game.name) + " is already running. Close it before starting it again.";
        fprintf(stderr, "%s\n", message.c_str());
        if (arkeyanenv::Get("ARKEYAN_HEADLESS") == nullptr)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, game.name, message.c_str(), nullptr);
        return 1;
    }
    // Taken at once, not once the game is set up seconds later: two starts close together both passed the check and
    // then wrote the same saves. While it is held Arkeyan Launcher also refuses to restore a backup over the saves
    // (Settings > Game data). It holds this process id; a crash leaves it behind, and the launcher sees it is gone.
    savebackup::SetGameRunning(true);

    // What is left of the command line: the disc image.
    std::vector<char*> arguments{ argv[0] };
    for (std::string& argument : settings.arguments)
        arguments.push_back(argument.data());
    std::string discPath = ResolveGameSource(
        int(arguments.size()), arguments.data(), game, arkeyanenv::Get("ARKEYAN_HEADLESS") == nullptr);
    if (discPath.empty())
    {
        savebackup::SetGameRunning(false);
        return 1;
    }

    // ARKEYAN_NO_FPS_CAP=1 (test aid): the game's cap is not applied, to measure above it (docs/porting/debugging.md).
    gameoptions::Apply(::game::Current(), settings, arkeyanenv::Get("ARKEYAN_NO_FPS_CAP") == nullptr);

    PlatformInit();
    PlatformInstallFaultHandler(OnFault, LogCrashed);
    PlatformNameGuestCode(GuestFunctionBefore<PPCFuncMappings>);

    if (!g_disc.Open(discPath.c_str()))
    {
        LogError("disc", "%s is not an Xbox 360 game disc image", discPath.c_str());
        savebackup::SetGameRunning(false);
        return 1;
    }

    g_memory.Reserve();
    writewatch::Init(g_memory.base, 0x100000000ull);
    {
        const std::vector<uint8_t> xex = g_disc.ReadAll("default.xex");
        LogGameFile(XexEdition(xex), datadir::FromText(discPath));
        g_module = LoadXex(xex);
        LoadAchievements(xex);
    }

    if (const char* script = arkeyanenv::Get("ARKEYAN_PRESS"))
        LoadInputScript(script);
    const char* const otherScripts[MaxUsers - 1] = { "ARKEYAN_PRESS2", "ARKEYAN_PRESS3", "ARKEYAN_PRESS4" };
    for (int user = 1; user < MaxUsers; user++) // the same for the other controllers (Players 2 to 4)
        if (const char* script = arkeyanenv::Get(otherScripts[user - 1]))
            LoadInputScript(script, user);

    // The host's main thread owns the window and input (macOS requires it); the title runs on its own threads.
    bool headless = arkeyanenv::Get("ARKEYAN_HEADLESS") != nullptr;
    // The 3D at the frame's size where the game renders it smaller (Swap Force), unless original_resolution or FSR: FSR
    // needs the scene apart from the frame (a smaller target), and upscales the game's own scene to the frame itself.
    const bool fullScene = ::game::Current().fullScene.width != 0 && !settings.originalResolution &&
                           settings.upscaler == upscalemode::Upscaler::Off;
    if (fullScene)
        ultrawide::SetScene16x9(::game::Current().fullScene.width, ::game::Current().fullScene.height, false,
            ::game::Current().maxSceneWidth);
    SDL_Window* window = nullptr;
    if (!headless)
    {
        // Video has its own diagnostics and Linux fallback in CreateDisplayWindow. A failed audio or gamepad
        // subsystem must not prevent the window from being created.
        if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_AUDIO))
            fprintf(stderr, "[display] SDL audio/gamepad init failed: %s\n", SDL_GetError());
        HostAudioInit(settings.speakers, PortalGameHasSpeaker() ? settings.portalSoundDevice : std::string());
        gpu::g_settings = { .resolutionScale = settings.resolutionScale,
            .anisotropy = settings.anisotropy,
            .vsync = settings.vsync,
            .fpsLimit = settings.fpsLimit,
            .fill = settings.aspectFill,
            .edgeSmoothing = settings.edgeSmoothing,
            .backend = settings.gpuBackend };
        gpu::SetFirstFrameFallback(SwitchToVulkan);
        // The game's name and its version (games/*/<id>/game.txt): "Skylanders: Spyro's Adventure 360-0.9.1".
        const std::string title =
            std::string(g_gameInfo.name) + " " + netplay::VersionLabel("360", ARKEYAN_GAME_VERSION, netplay::Online());
        const windowsize::Size size = windowsize::Choose(settings.windowSize, settings.windowLast, {});
        window = CreateDisplayWindow(title.c_str(), size.width, size.height, settings.fullscreen);
        if (!DisplayGpuReady()) // the title would run on behind a black window
        {
            nogpu::Report(title.c_str(), window);
            savebackup::SetGameRunning(false);
            LogEnd(logtext::Reason::Error);
            PlatformExitProcess(1);
        }
        shaderwait::Wait(TextLanguage() == "fr");
#ifndef __APPLE__ // macOS: the bundle's icon (Arkeyan-Builder's BundleIcon)
        if (window !=
            nullptr) // game_icon.png beside the executable (Arkeyan-Builder's GameIcon: the disc's logo); else the icon of default.xex; else the system's
        {
            std::vector<uint8_t> png;
            if (const char* base = SDL_GetBasePath())
                if (std::ifstream file(std::filesystem::path(base) / "game_icon.png", std::ios::binary); file)
                    png.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            if (png.empty())
                png = portable::ReadOwn(portable::IconName);
            if (png.empty())
                png = ReadTitleMetadata(g_disc.ReadAll("default.xex")).iconPng;
            int iconWidth = 0, iconHeight = 0, channels = 0;
            if (unsigned char* rgba =
                    stbi_load_from_memory(png.data(), int(png.size()), &iconWidth, &iconHeight, &channels, 4))
            {
                if (SDL_Surface* icon =
                        SDL_CreateSurfaceFrom(iconWidth, iconHeight, SDL_PIXELFORMAT_RGBA32, rgba, iconWidth * 4))
                {
                    SDL_SetWindowIcon(window, icon);
                    SDL_DestroySurface(icon);
                }
                stbi_image_free(rgba);
            }
        }
#endif
        if (window != nullptr)
        {
            int windowWidth = 0, windowHeight = 0;
            SDL_SyncWindow(window);
            SDL_GetWindowSizeInPixels(window, &windowWidth, &windowHeight);
            if (::game::Current().ultrawide) // else the game keeps its 16:9 (game.h)
            {
                const ultrawide::Shape display = WindowDisplay(window);
                ultrawide::SetFill(settings.aspectFill);
                ultrawide::Configure(
                    settings.aspectAuto, uint32_t(windowWidth), uint32_t(windowHeight), display.width, display.height);
            }
            upscale::Configure(uint32_t(windowHeight), settings.upscaler, settings.fsrQuality, fullScene);
            const ::framegen::Hold hold = ::framegen::HeldBack(gpu::framegen::Preview(),
                ::game::Current().frameGeneration, arkeyanenv::Get("ARKEYAN_FSR_FRAME_GENERATION_ANY_GAME") != nullptr);
            gpu::framegen::SetBlocked(hold != ::framegen::Hold::None);
            const bool frameGeneration = settings.fsrFrameGeneration && gpu::framegen::Available();
            if (settings.fsrFrameGeneration && !frameGeneration)
                fprintf(stderr, "[framegen] asked, but this GPU backend cannot run it: off\n");
            else if (frameGeneration && hold == ::framegen::Hold::Later)
                fprintf(stderr,
                    "[framegen] asked, but it is coming later (ARKEYAN_FSR_FRAME_GENERATION_PREVIEW=1 runs it): off\n");
            else if (frameGeneration && hold == ::framegen::Hold::Game)
                fprintf(stderr, "[framegen] asked, but not available in this game yet: off\n");
            gpu::framegen::SetEnabled(frameGeneration);
            // ARKEYAN_FSR_FG_SNAPSHOT=<prefix>: generated frames and the real ones after them as <prefix>_<gen|real>_<n>.png
            // (offscreen only; ARKEYAN_FSR_FG_SNAPSHOT_EVERY, ARKEYAN_FSR_FG_SNAPSHOT_FROM: gpu/fsr/framegen.cpp).
            if (const char* prefix = arkeyanenv::Get("ARKEYAN_FSR_FG_SNAPSHOT"))
                gpu::framegen::SetSnapshotHook([prefix = std::string(prefix)](const char* kind, uint64_t index,
                                                   const std::vector<uint32_t>& rgba, uint32_t w, uint32_t h) {
                    const std::string path = prefix + "_" + kind + "_" + std::to_string(index) + ".png";
                    stbi_write_png(path.c_str(), int(w), int(h), 4, rgba.data(), int(w * 4));
                });
        }
    }

    if (headless)
        fprintf(stderr, "[gpu] not initialized: ARKEYAN_HEADLESS requested\n");

    SetFrameRateLimit(settings.fpsLimit);
    glyphs::Init(settings);
    // Decoded, an HD texture would take 16 to 32 times the memory of the disc's.
    const bool packs = gpu::SamplesBlockTextures();
    if (!packs)
        fprintf(
            stderr, "[texpack] this GPU has no BC textures: the game's own, decoded, without HD textures or packs\n");
    texpack::ConfigureForGame(game.id, settings.textureDump, packs && settings.texturePacks,
        packs && settings.hdTextures, datadir::FromText(portable::OwnPack()));
    presence::Begin(progress::Folder(game.id));
    PortalSetKeepRealCopies(settings.keepRealCopies);
    sharedcollection::SetEnabled(settings.shareCollection);
    PortalInit();
    gamemenu::Init(settings, window, netplay::VersionLabel("360", ARKEYAN_GAME_VERSION, netplay::Online()).c_str());
    // fps_auto_fallback never set (0.9.5 and earlier: on for everyone): the GPU's default, written to the game's video
    // section once, so the launcher's page and the F3 menu show what runs.
    if (!settings.fpsAutoFallbackSet && window != nullptr)
    {
        const char* why = "";
        const bool on = gpu::DropTo30ByDefault(&why);
        fprintf(stderr, "[video] drop to 30 FPS when needed: %s by default (%s)\n", on ? "on" : "off", why);
        gamemenu::SetFpsAutoFallback(on);
    }
    ToyboxInit(window);
    // If the Toy Box could not start, keep its worker for presence without advertising a link.
    toyboxremote::Start(PortalSessionFolder(), game.id, false);
    ToyboxSetAutoOpen(settings.toyboxAutoOpen);
    progress::BeginSession(game.id); // play time: written every minute and at exit (collection/progress.h)
    auto mainThread = CreateGuestThread(g_module.entryPoint, 0, 0, g_module.stackSize, false, 0);

    HostInput input = MakeHostInput(settings);
    mouseinput::Configure(settings, ::game::Current().mouseDefaults);
    SDL_Gamepad* gamepad = nullptr;
    SDL_Gamepad* secondGamepad = nullptr; // another pad than the first one
    SDL_Gamepad* extraPads[MaxUsers - playerdevices::SeatedUsers] = {}; // the third and fourth gamepads
    const bool separated = playerdevices::Separated(settings.inputDevice, settings.keyboardPlayer, netplay::Enabled());
    playerdevices::Joiner joiner;
    playerdevices::Seats seats = playerdevices::Automatic();
    // The players of the keyboard and mouse and of the first gamepad (the mouse's held actions go with the keyboard).
    int keyboardUser = 0, padUser = 0;
    fprintf(stderr, "[input] %s\n",
        separated ? "separated: each device is the next player on its first press"
                  : "automatic: the keyboard, the mouse and the first gamepad are Player 1, the next gamepads Players "
                    "2 to 4");
    HostInput userInput[MaxUsers];
    auto makeUserInputs = [&] {
        for (int user = 0; user < MaxUsers; user++)
        {
            userInput[user] = input;
            userInput[user].keyboard = seats.user[user].keyboard;
        }
    };
    makeUserInputs();
    // Automatic on one player: the keyboard and the first gamepad take turns (host/active_device.h).
    const bool automatic = !separated;
    float touchHeight = 0; // the canvas height the touch buttons are laid out for
    if (settings.touch.enabled)
        fprintf(stderr, "[input] touch buttons: size %d%%, opacity %d%%, %s stick\n", settings.touch.size,
            settings.touch.opacity, settings.touch.fixedStick ? "fixed" : "floating");
    activedevice::Arbiter arbiter;
    if (automatic)
        glyphs::FollowDevices(&arbiter);
    const auto closeGame = [](logtext::Reason reason, int code) {
        gamemenu::RememberWindowSize();
        savebackup::SetGameRunning(false);
        progress::EndSession();
        texpack::LogUse("at exit"); // _Exit skips atexit handlers
        netplay::Finish();
        recompachievements::Finish();
        PortalShutdown();
        LogEnd(reason, code);
        PlatformExitProcess(code);
    };
    gpu::framestats::RegisterThread(gpu::framestats::Thread::Main, PlatformThreadCpuClock());
    while (true)
    {
        {
            std::lock_guard lock(g_kernelLock);
            if (mainThread->exited)
                break;
        }
        progress::TickSession();

        if (headless)
        {
#ifdef __ANDROID__
            DrawHeadlessNotice();
#endif
            // The install's movie pass is over ("quit" in ARKEYAN_PRESS_FILE): on Android the game is another app, which
            // nothing else ends. ARKEYAN_EXIT_FILE tells the install at once.
            if (PressFileQuit())
            {
                if (const char* exitFile = arkeyanenv::Get("ARKEYAN_EXIT_FILE"); exitFile != nullptr && *exitFile != 0)
                    if (FILE* file = fopen(exitFile, "wb"))
                        fclose(file);
                savebackup::SetGameRunning(false);
                progress::EndSession();
                netplay::Finish();
                recompachievements::Finish();
                LogExit(0);
            }
            SDL_Delay(16);
            continue;
        }

        glyphs::RunTestScript();
        if (gpu::Lost())
        {
            nogpu::ReportLost(g_gameInfo.name, window);
            closeGame(logtext::Reason::Error, 1);
        }
        if (window != nullptr)
            FollowWindowShape(window);
        HostAudioCheckOutput(nullptr);
        SDL_Event event;
        if (PressFileQuit())
        {
            event = {};
            event.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&event);
        }
        while (SDL_PollEvent(&event))
        {
            if (event.type != SDL_EVENT_QUIT && TouchEvent(event, window))
                continue;
            mouseinput::OnEvent(event, window); // first: a quit frees the pointer before anything else
            HostAudioCheckOutput(&event);
            if (gpu::framestats::Enabled() &&
                (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
                    event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
                    event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION))
                gpu::framestats::NoteInputEvent(event.common.timestamp); // the debug screen's pad-to-game latency
            // Closing the window, Cmd+Q, Ctrl+C or SIGTERM, or the window disappearing. The title's threads are still
            // running and use SDL (the audio driver thread feeds the audio stream, the renderer presents to the
            // window), so tearing SDL down first (SDL_Quit) would free objects under them; the system reclaims
            // everything at exit.
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
                (event.type == SDL_EVENT_WINDOW_HIDDEN && IsWindowGone()))
                closeGame(logtext::Reason::Player, 0);
            // A pad SDL lists twice (host/pad_twin.h): its HIDAPI device takes the MFi one's place, and an MFi device
            // whose HIDAPI twin is open is left out.
            if (event.type == SDL_EVENT_GAMEPAD_ADDED)
            {
                const std::string guid = GuidText(event.gdevice.which);
                for (SDL_Gamepad** slot : { &gamepad, &secondGamepad, &extraPads[0], &extraPads[1] })
                {
                    if (*slot == nullptr || !padtwin::Twins(guid, GuidText(SDL_GetGamepadID(*slot))))
                        continue;
                    if (padtwin::IsHidapi(guid))
                    {
                        SDL_CloseGamepad(*slot);
                        *slot = SDL_OpenGamepad(event.gdevice.which);
                        fprintf(stderr, "[input] gamepad %s replaces the same pad seen through another driver\n",
                            GamepadText(event.gdevice.which).c_str());
                    }
                    else
                        fprintf(stderr, "[input] gamepad %s left out: the same pad is open through another driver\n",
                            GamepadText(event.gdevice.which).c_str());
                    event.type = SDL_EVENT_FIRST; // handled: none of the branches below takes it
                    break;
                }
            }
            if (event.type == SDL_EVENT_GAMEPAD_ADDED && gamepad == nullptr)
            {
                gamepad = SDL_OpenGamepad(event.gdevice.which);
                fprintf(stderr, "[input] gamepad %s\n", GamepadText(event.gdevice.which).c_str());
            }
            else if (event.type == SDL_EVENT_GAMEPAD_ADDED && gamepad != nullptr && secondGamepad == nullptr &&
                     SDL_GetGamepadID(gamepad) != event.gdevice.which)
            {
                secondGamepad = SDL_OpenGamepad(event.gdevice.which);
                fprintf(stderr, "[input] second gamepad (%s) %s\n", separated ? "joins on its first press" : "Player 2",
                    GamepadText(event.gdevice.which).c_str());
            }
            else if (event.type == SDL_EVENT_GAMEPAD_ADDED && gamepad != nullptr && secondGamepad != nullptr &&
                     SDL_GetGamepadID(gamepad) != event.gdevice.which &&
                     SDL_GetGamepadID(secondGamepad) != event.gdevice.which)
            {
                for (size_t i = 0; i < std::size(extraPads); i++)
                    if (extraPads[i] == nullptr)
                    {
                        extraPads[i] = SDL_OpenGamepad(event.gdevice.which);
                        fprintf(stderr, "[input] gamepad %zu (%s) %s\n", i + 3,
                            separated ? "joins on its first press"
                            : i == 0  ? "Player 3"
                                      : "Player 4",
                            GamepadText(event.gdevice.which).c_str());
                        break;
                    }
            }
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
                joiner.Remove(event.gdevice.which);
            for (SDL_Gamepad*& pad : extraPads)
                if (event.type == SDL_EVENT_GAMEPAD_REMOVED && pad != nullptr &&
                    SDL_GetGamepadID(pad) == event.gdevice.which)
                {
                    SDL_CloseGamepad(pad);
                    pad = nullptr;
                }
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED && secondGamepad != nullptr &&
                SDL_GetGamepadID(secondGamepad) == event.gdevice.which)
            {
                SDL_CloseGamepad(secondGamepad);
                secondGamepad = nullptr;
            }
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED && gamepad != nullptr &&
                SDL_GetGamepadID(gamepad) == event.gdevice.which)
            {
                SDL_CloseGamepad(gamepad);
                gamepad = std::exchange(secondGamepad, nullptr); // Player 2's pad becomes Player 1's
            }
            ToyboxHandleEvent(event);
            glyphs::OnEvent(event, gamepad);
            // The other players' pads too: a joining player's "Press A" shows their buttons once they touch their pad.
            for (SDL_Gamepad* pad : { secondGamepad, extraPads[0], extraPads[1] })
                if (pad != nullptr)
                    glyphs::OnEvent(event, pad);
        }
        // The F3 menu's Commands page changed a key or a button: in use from this frame.
        if (commands::Take(settings))
        {
            input = MakeHostInput(settings);
            makeUserInputs();
            mouseinput::Configure(settings, ::game::Current().mouseDefaults);
        }
        // The title gets no input from the player driving an overlay, the other one plays on; physical pad shortcuts
        // reserve their remap targets.
        mouseinput::Frame(window, ToyboxKeysDriveOverlay(), ::game::InMenu(), ::game::Current().menuPointer);
        SDL_Gamepad* const pads[MaxUsers] = { gamepad, secondGamepad, extraPads[0], extraPads[1] };
        SDL_Gamepad* userPad[playerdevices::SeatedUsers] = {};
        GamepadState state[playerdevices::SeatedUsers], physical[playerdevices::SeatedUsers];
        if (separated)
        {
            uint32_t ids[MaxUsers] = {};
            for (int pad = 0; pad < MaxUsers; pad++)
                ids[pad] = pads[pad] != nullptr ? SDL_GetGamepadID(pads[pad]) : playerdevices::Joiner::None;
            if (joiner.SeatOf(playerdevices::Joiner::Keyboard) < 0 && KeyboardHeld(input))
                if (const int seat = joiner.Press(playerdevices::Joiner::Keyboard); seat >= 0)
                    fprintf(stderr, "[input] the keyboard and the mouse join as Player %d\n", seat + 1);
            for (int pad = 0; pad < MaxUsers; pad++)
                if (pads[pad] != nullptr && joiner.SeatOf(ids[pad]) < 0 &&
                    activedevice::PadHeld(ReadPhysicalPad(pads[pad])))
                    if (const int seat = joiner.Press(ids[pad]); seat >= 0)
                        fprintf(
                            stderr, "[input] gamepad %s joins as Player %d\n", GamepadText(ids[pad]).c_str(), seat + 1);
            seats = joiner.Assigned(ids);
            keyboardUser = joiner.SeatOrNext(playerdevices::Joiner::Keyboard);
            padUser = joiner.SeatOrNext(ids[0]);
            // The Toy Box, the touch buttons and the mouse know Players 1 and 2 only.
            keyboardUser = keyboardUser < playerdevices::SeatedUsers ? keyboardUser : 0;
            padUser = padUser < playerdevices::SeatedUsers ? padUser : 0;
            for (int user = 0; user < MaxUsers; user++)
                userInput[user].keyboard = seats.user[user].keyboard;
        }
        if (automatic)
        {
            bool padHeld = false;
            if (gamepad != nullptr)
            {
                const uint8_t paddles = ReadPaddles(gamepad);
                padHeld = activedevice::PadHeld(ReadPhysicalPad(gamepad)) ||
                          (paddles != 0 && activedevice::PadHeld(RemapPad({}, input.padMap, paddles)));
            }
            if (arbiter.Update(KeyboardHeld(input), padHeld, SDL_GetTicks()))
                fprintf(stderr, "[input] automatic: %s\n",
                    arbiter.Active() == activedevice::Device::Gamepad ? "the gamepad" : "the keyboard");
            const bool onPad = arbiter.Active() == activedevice::Device::Gamepad;
            userInput[keyboardUser].keyboard = !onPad;
            userInput[keyboardUser].pad = onPad;
            if (arbiter.ActiveHeld())
                glyphs::UseDevice(onPad ? gamepad : nullptr);
        }
        for (int user = 0; user < playerdevices::SeatedUsers; user++)
        {
            const playerdevices::Seat& seat = seats.user[user];
            userPad[user] = seat.pad >= 0 ? pads[seat.pad] : nullptr;
            userInput[user].raw = ToyboxWaitsForPadButton() && ToyboxPadDrivesOverlay(user);
            state[user] = ReadHostGamepad(userInput[user], userPad[user],
                user == keyboardUser ? mouseinput::HeldActions() : nullptr, &physical[user]);
        }
        if (settings.touch.enabled && toybox::look::CanvasHeight() != touchHeight)
        {
            touchHeight = toybox::look::CanvasHeight();
            touch::Current().Configure(settings.touch, ::game::Current().inputRows, touchHeight);
        }
        if (touch::Current().Shown() && !ToyboxOverlayOpen())
        {
            const GamepadState touched = touch::Current().State();
            GamepadState& player = state[keyboardUser];
            player.buttons |= touched.buttons;
            player.leftTrigger = std::max(player.leftTrigger, touched.leftTrigger);
            player.rightTrigger = std::max(player.rightTrigger, touched.rightTrigger);
            if (touched.thumbLX != 0 || touched.thumbLY != 0)
                player.thumbLX = touched.thumbLX, player.thumbLY = touched.thumbLY;
            if (touched.thumbRX != 0 || touched.thumbRY != 0)
                player.thumbRX = touched.thumbRX, player.thumbRY = touched.thumbRY;
        }
        if (touch::Current().TakeToybox())
            ToyboxOpenForKeyboardPlayer();
        // Players 3 and 4, read before the Toy Box, which gives them seats like Player 2's.
        constexpr int ExtraUsers = MaxUsers - playerdevices::SeatedUsers;
        SDL_Gamepad* otherPad[ExtraUsers] = {};
        bool otherIn[ExtraUsers] = {};
        GamepadState otherState[ExtraUsers], otherPhysical[ExtraUsers];
        for (int i = 0; i < ExtraUsers; i++)
        {
            const playerdevices::Seat& seat = seats.user[playerdevices::SeatedUsers + i];
            otherPad[i] = seat.pad >= 0 ? pads[seat.pad] : nullptr;
            otherIn[i] = seat.alwaysConnected || otherPad[i] != nullptr;
            otherState[i] =
                ReadHostGamepad(userInput[playerdevices::SeatedUsers + i], otherPad[i], nullptr, &otherPhysical[i]);
        }
        ToyboxSetPlayers(keyboardUser, padUser, userPad[0] != nullptr, userPad[1] != nullptr, otherPad[0] != nullptr,
            otherPad[1] != nullptr);
        for (int user = 0; user < playerdevices::SeatedUsers; user++)
            ToyboxFilterGamepad(state[user], &physical[user], &settings, user);
        for (int i = 0; i < ExtraUsers; i++)
            ToyboxFilterGamepad(otherState[i], &otherPhysical[i], &settings, playerdevices::SeatedUsers + i);
        // The overlay's button pictures: the pad of Player 2, 3 or 4 while it drives it, else the last device used.
        SDL_Gamepad* menuPad = ToyboxPadDrivesOverlay(1 - padUser) ? userPad[1 - padUser] : nullptr;
        for (int i = 0; i < ExtraUsers; i++)
            if (ToyboxPadDrivesOverlay(playerdevices::SeatedUsers + i))
                menuPad = otherPad[i];
        glyphs::SetMenuPad(menuPad);
        SetHostGamepad(state[0]);
        SetHostGamepad(state[1], 1, seats.user[1].alwaysConnected || userPad[1] != nullptr);
        SendRumble(0, userPad[0], input.rumble[0]);
        SendRumble(1, userPad[1], input.rumble[1]);
        for (int i = 0; i < ExtraUsers; i++)
        {
            const int user = playerdevices::SeatedUsers + i;
            SetHostGamepad(otherState[i], user, otherIn[i]);
            SendRumble(user, otherPad[i], input.rumble[1]); // the settings have Player 1's and Player 2's only
        }
        ToyboxUpdate();
        hostpause::Set(ToyboxPausesGame(), PlatformReadTimeBase());
        // Paused, the game presents no frame, and its presents are what draw the Toy Box: present its last one here.
        if (hostpause::Paused() && IsGameRendering())
            PresentPausedGameFrame(); // paced by vsync
        else
            PresentDisplayFrame(); // paced by vsync
        WatchFreeze(window, hostpause::Paused(), PrintGuestThreads);
    }

    // Not exit(): the title's other threads are still running, and atexit handlers and static destructors would run
    // under them (and could wait on them forever).
    // A window closed during a session is a quit, not a crash: the other game is told, and the launcher reads why.
    if (netplay::Online() && netplay::SessionEndReason() == netplay::EndReason::None)
        netplay::LeaveSession();
    fprintf(stderr, "Main thread exited with 0x%08X\n", mainThread->exitCode);
    gamemenu::RememberWindowSize();
    savebackup::SetGameRunning(false);
    progress::EndSession();
    texpack::LogUse("at exit");
    netplay::Finish();
    recompachievements::Finish();
    PortalShutdown();
    LogExit(0);
}
