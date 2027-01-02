#include "host/console_input.h"
#include "game.h"
#include "gpu/frame_stats.h"
#include "host/active_device.h"
#include "host/collection/presence.h"
#include "host/collection/progress.h"
#include "host/commands.h"
#include "host/env.h"
#include "host/gamemenu.h"
#include "host/glyphs.h"
#include "host/input.h"
#include "host/launcher.h"
#include "host/local_portal.h"
#include "host/mouse_input.h"
#include "host/pad_key.h"
#include "host/pad_twin.h"
#include "host/pause.h"
#include "host/player_devices.h"
#include "host/portal.h"
#include "host/portal_backend.h"
#include "host/sdl_pad.h"
#include "host/second_screen.h"
#include "host/settings.h"
#include "host/toybox.h"
#include "host/toybox_host.h"
#include "host/toybox_remote.h"
#include "platform/platform.h"
#include "atlas_glyphs.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace consoleinput
{
    namespace
    {
        // What one player reads.
        struct Reads
        {
            bool keyboard = true;
            bool pad = true; // this frame (Automatic reads the last device used, host/active_device.h)
            bool raw = false; // the pad as it is: the F3 menu's Commands page waits for a button
        };

        SDL_Window* g_window = nullptr;
        Console g_console;
        RuntimeSettings g_settings;
        SDL_Scancode g_keys[std::size(g_keyActions)] = {};
        SDL_Gamepad* g_pads[MaxUsers] = {}; // in the order they came
        bool g_separated = false; // [input] device: each device is the next player on its first press
        playerdevices::Joiner g_joiner;
        playerdevices::Seats g_seats = playerdevices::Automatic();
        activedevice::Arbiter g_arbiter;

        std::mutex g_touchMutex; // the picture to touch, set by the renderer
        SDL_FRect g_touchRect{};
        bool g_touchDown = false;
        SDL_FingerID g_finger = 0; // the finger touching that picture; 0: the mouse
        SDL_Window* g_touched = nullptr; // where it went down: the game's window or the second screen's

        bool KeyboardHeld()
        {
            const bool* keys = ToyboxKeyboardState();
            return keys[SDL_SCANCODE_ESCAPE] ||
                   std::any_of(std::begin(g_keys), std::end(g_keys),
                       [&](SDL_Scancode key) { return key != SDL_SCANCODE_UNKNOWN && keys[key]; });
        }

        GamepadState ReadPad(SDL_Gamepad* gamepad)
        {
            sdlpad::Pad pad;
            sdlpad::Add(pad, gamepad);
            GamepadState state = sdlpad::XboxState(pad);
            if (pad.down[SDL_GAMEPAD_BUTTON_TOUCHPAD]) // a PlayStation pad's: its glyph for Back
                state.buttons |= Button::Back;
            return state;
        }

        uint8_t ReadPaddles(SDL_Gamepad* gamepad)
        {
            static constexpr SDL_GamepadButton Paddles[PadPaddleCount] = { SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1,
                SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2 };
            uint8_t held = 0;
            for (int i = 0; i < PadPaddleCount; i++)
                if (SDL_GetGamepadButton(gamepad, Paddles[i]))
                    held |= uint8_t(1u << i);
            return held;
        }

        // The keys and the mouse's buttons (`mouse`: nullptr without it), in g_keyActions' order.
        GamepadState ReadKeyboard(bool keyboard, const bool* mouse)
        {
            const bool* keys = ToyboxKeyboardState();
            auto held = [&](size_t action) {
                return (keyboard && keys[g_keys[action]]) || (mouse != nullptr && mouse[action]);
            };
            static constexpr uint16_t Buttons[] = { Button::A, Button::B, Button::X, Button::Y, Button::Start,
                Button::Back, Button::LeftShoulder, Button::RightShoulder };
            static constexpr uint16_t Dpad[] = { Button::DpadUp, Button::DpadDown, Button::DpadLeft,
                Button::DpadRight };
            GamepadState state;
            for (size_t i = 0; i < std::size(Buttons); i++)
                if (held(i))
                    state.buttons |= Buttons[i];
            for (size_t i = 0; i < std::size(Dpad); i++)
                if (held(18 + i))
                    state.buttons |= Dpad[i];
            if (keyboard && keys[SDL_SCANCODE_ESCAPE])
                state.buttons |= Button::Back;
            state.leftTrigger = held(8) ? 255 : 0;
            state.rightTrigger = held(9) ? 255 : 0;
            state.thumbLY = int16_t((held(10) - held(11)) * 32767);
            state.thumbLX = int16_t((held(13) - held(12)) * 32767);
            state.thumbRY = int16_t((held(14) - held(15)) * 32767);
            state.thumbRX = int16_t((held(17) - held(16)) * 32767);
            return state;
        }

        GamepadState ReadPlayer(const Reads& reads, SDL_Gamepad* gamepad, const bool* mouse, GamepadState& physical)
        {
            physical = gamepad != nullptr ? ReadPad(gamepad) : GamepadState{};
            if (reads.raw)
                return physical;
            GamepadState state = ReadKeyboard(reads.keyboard, mouse);
            if (gamepad == nullptr || !reads.pad)
                return state;
            const GamepadState pad = RemapPad(physical, g_settings.padMap, ReadPaddles(gamepad));
            state.buttons |= pad.buttons;
            state.leftTrigger = std::max(state.leftTrigger, pad.leftTrigger);
            state.rightTrigger = std::max(state.rightTrigger, pad.rightTrigger);
            for (auto axis :
                { &GamepadState::thumbLX, &GamepadState::thumbLY, &GamepadState::thumbRX, &GamepadState::thumbRY })
                if (state.*axis == 0)
                    state.*axis = pad.*axis;
            return state;
        }

        // SDL stops a rumble after its duration: a running one is sent again every half second.
        void SendRumble(int user, SDL_Gamepad* gamepad)
        {
            struct Sent
            {
                uint16_t left = 0, right = 0;
                SDL_Gamepad* pad = nullptr;
                uint64_t at = 0;
            };
            static Sent sent[MaxUsers];
            uint16_t left = 0, right = 0;
            uint32_t serial = 0;
            GetHostVibration(user, left, right, serial);
            const std::string& strength = g_settings.rumble[std::min(user, 1)]; // Player 1's and Player 2's only
            left = ScaleRumble(left, strength);
            right = ScaleRumble(right, strength);
            Sent& last = sent[user];
            const uint64_t now = SDL_GetTicks();
            const bool on = (left | right) != 0;
            if (gamepad == last.pad && left == last.left && right == last.right && (!on || now - last.at < 500))
                return;
            if (gamepad != nullptr)
                SDL_RumbleGamepad(gamepad, left, right, on ? 1000 : 0);
            last = { left, right, gamepad, now };
        }

        void ReadBindings()
        {
            for (size_t i = 0; i < std::size(g_keyActions); i++)
                g_keys[i] = SDL_GetScancodeFromName(g_settings.keys[i].c_str());
            mouseinput::Configure(g_settings, ::game::Current().mouseDefaults);
            // The keycaps: the buttons, the triggers and the left stick, in the same order (host/glyph_draw.h).
            std::array<std::string, 14> labels;
            for (size_t i = 0; i < labels.size(); i++)
                labels[i] =
                    ::glyphs::KeycapLabel(SDL_GetKeyName(SDL_GetKeyFromScancode(g_keys[i], SDL_KMOD_NONE, false)),
                        SDL_GetKeyName(SDL_GetKeyFromScancode(g_keys[i], SDL_KMOD_SHIFT, false)), g_settings.keys[i]);
            wii::glyphs::SetKeycaps(labels);
        }

        std::string PadText(SDL_JoystickID id)
        {
            const padkey::Pad pad = padkey::Read(id);
            return padkey::Describe(id, pad, padkey::BaseKey(pad));
        }

        void AddPad(SDL_JoystickID id)
        {
            const std::string guid = padkey::Read(id).guid;
            for (SDL_Gamepad*& pad : g_pads)
            {
                if (pad == nullptr)
                    continue;
                if (SDL_GetGamepadID(pad) == id)
                    return;
                // One pad SDL lists twice (host/pad_twin.h): its HIDAPI device is the one kept.
                if (!padtwin::Twins(guid, padkey::Read(SDL_GetGamepadID(pad)).guid))
                    continue;
                if (padtwin::IsHidapi(guid))
                {
                    SDL_CloseGamepad(pad);
                    pad = SDL_OpenGamepad(id);
                }
                return;
            }
            for (int i = 0; i < MaxUsers; i++)
                if (g_pads[i] == nullptr)
                {
                    g_pads[i] = SDL_OpenGamepad(id);
                    fprintf(stderr, "[input] gamepad %d %s\n", i + 1, PadText(id).c_str());
                    return;
                }
        }

        void RemovePad(SDL_JoystickID id)
        {
            g_joiner.Remove(id);
            for (SDL_Gamepad*& pad : g_pads)
                if (pad != nullptr && SDL_GetGamepadID(pad) == id)
                {
                    SDL_CloseGamepad(pad);
                    pad = nullptr;
                }
            if (g_pads[0] == nullptr)
                g_pads[0] = std::exchange(g_pads[1], nullptr); // Player 2's pad becomes Player 1's
        }

        bool InMenu()
        {
            const ::game::Adapter& game = ::game::Current();
            return ::game::InMenuLevel() || (game.MenuOpen != nullptr && game.MenuOpen());
        }

        // The console's touch screen: a click or a finger on its picture, `rect` of `window`.
        void TouchEvent(const SDL_Event& event, SDL_Window* window, const SDL_FRect& rect)
        {
            float x = 0, y = 0;
            SDL_FingerID finger = 0;
            if (g_console.touch == nullptr)
                return;
            enum
            {
                Down,
                Move,
                Up
            } what = Move;
            int width = 0, height = 0;
            SDL_GetWindowSizeInPixels(window, &width, &height);
            const float density = SDL_GetWindowPixelDensity(window);
            switch (event.type)
            {
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.button != SDL_BUTTON_LEFT || event.button.which == SDL_TOUCH_MOUSEID)
                    return;
                what = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? Down : Up;
                x = event.button.x * density, y = event.button.y * density;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (event.motion.which == SDL_TOUCH_MOUSEID)
                    return;
                x = event.motion.x * density, y = event.motion.y * density;
                break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                what = event.type == SDL_EVENT_FINGER_DOWN ? Down : event.type == SDL_EVENT_FINGER_MOTION ? Move : Up;
                finger = event.tfinger.fingerID;
                x = event.tfinger.x * float(width), y = event.tfinger.y * float(height);
                break;
            default: return;
            }
            std::lock_guard lock(g_touchMutex);
            const bool inside =
                rect.w > 0 && rect.h > 0 && x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
            if (what == Down)
            {
                if (g_touchDown || !inside || ToyboxOverlayOpen())
                    return;
                g_touchDown = true;
                g_finger = finger;
                g_touched = window;
            }
            else if (!g_touchDown || finger != g_finger || window != g_touched || rect.w <= 0 || rect.h <= 0)
                return;
            else if (what == Up)
            {
                g_touchDown = false;
                g_console.touch(false, 0, 0);
                return;
            }
            // Dragged out of the picture, the touch stays on its edge.
            g_console.touch(
                true, std::clamp((x - rect.x) / rect.w, 0.0f, 1.0f), std::clamp((y - rect.y) / rect.h, 0.0f, 1.0f));
        }

        void Seat()
        {
            if (!g_separated)
                return;
            uint32_t ids[MaxUsers] = {};
            for (int pad = 0; pad < MaxUsers; pad++)
                ids[pad] = g_pads[pad] != nullptr ? SDL_GetGamepadID(g_pads[pad]) : playerdevices::Joiner::None;
            auto join = [](uint32_t device, const char* name) {
                if (const int seat = g_joiner.Press(device); seat >= 0)
                    fprintf(stderr, "[input] %s joins as Player %d\n", name, seat + 1);
            };
            if (g_joiner.SeatOf(playerdevices::Joiner::Keyboard) < 0 && KeyboardHeld())
                join(playerdevices::Joiner::Keyboard, "the keyboard");
            for (int pad = 0; pad < MaxUsers; pad++)
                if (g_pads[pad] != nullptr && g_joiner.SeatOf(ids[pad]) < 0 &&
                    activedevice::PadHeld(ReadPad(g_pads[pad])))
                    join(ids[pad], SDL_GetGamepadName(g_pads[pad]));
            g_seats = g_joiner.Assigned(ids);
        }

        // Automatic: the keyboard and the first gamepad, both Player 1's, take turns.
        void TakeTurns(Reads& player)
        {
            if (g_separated)
                return;
            bool padHeld = false;
            if (g_pads[0] != nullptr)
            {
                const uint8_t paddles = ReadPaddles(g_pads[0]);
                padHeld = activedevice::PadHeld(ReadPad(g_pads[0])) ||
                          (paddles != 0 && activedevice::PadHeld(RemapPad({}, g_settings.padMap, paddles)));
            }
            g_arbiter.Update(KeyboardHeld(), padHeld, SDL_GetTicks());
            player.pad = g_arbiter.Active() == activedevice::Device::Gamepad;
            player.keyboard = !player.pad;
        }
    }

    void Start(SDL_Window* window, const Console& console)
    {
        g_window = g_touched = window;
        g_console = console;
        std::vector<std::string> warnings;
        std::string error;
        char program[] = "";
        char* arguments[] = { program, nullptr };
        if (!ParseSettings(
                LoadLauncherConfig(LauncherConfigPath()), ToyboxGameId(),
                [](const char* name) { return arkeyanenv::Get(name); }, 1, arguments, g_settings, warnings, error))
            fprintf(stderr, "[settings] %s\n", error.c_str());
        // The warnings are the program's to show: it reads the same settings.

        static constexpr const char* Scripts[MaxUsers] = { "ARKEYAN_PRESS", "ARKEYAN_PRESS2", "ARKEYAN_PRESS3",
            "ARKEYAN_PRESS4" };
        for (int user = 0; user < MaxUsers; user++)
            if (const char* script = arkeyanenv::Get(Scripts[user]))
                LoadInputScript(script, user);

        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
            fprintf(stderr, "[input] no gamepads: %s\n", SDL_GetError());
        PortalSetKeepRealCopies(g_settings.keepRealCopies);
        g_console.portal(localportal::Start(g_console.createUsbPortal));
        g_separated = playerdevices::Separated(g_settings.inputDevice, g_settings.keyboardPlayer, false);
        fprintf(stderr, "[input] %s\n",
            g_separated ? "separated: each device is the next player on its first press" : g_console.players);
        wii::glyphs::Configure(g_settings.glyphs);
        ReadBindings();

        const std::string game = ToyboxGameId();
        if (g_console.screen != nullptr)
            secondscreen::Start(window, *g_console.screen, LoadLauncherConfig(LauncherConfigPath()), game.c_str(),
                g_settings.language.starts_with("fr"));
        presence::Begin(progress::Folder(game));
        ToyboxSetKeys(g_settings.toyboxKeys, g_settings.toyboxTab);
        StartGameMenu(g_settings, window);
        ToyboxInit(window);
        toyboxremote::Start(PortalSessionFolder(), game, false); // presence, even where the Toy Box could not start
        ToyboxSetAutoOpen(g_settings.toyboxAutoOpen);
        progress::BeginSession(game);
    }

    bool OnEvent(const SDL_Event& event)
    {
        secondscreen::OnEvent(event);
        if (secondscreen::IsFor(event))
        {
            TouchEvent(event, secondscreen::Window(), secondscreen::PictureArea());
            return true;
        }
        mouseinput::OnEvent(event, g_window); // first: a quit frees the pointer before anything else
        if (event.type == SDL_EVENT_GAMEPAD_ADDED)
            AddPad(event.gdevice.which);
        else if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
            RemovePad(event.gdevice.which);
        const bool used = ToyboxHandleEvent(event) || localportal::HandleEvent(event);
        // Every gamepad event has its pad at the same place.
        const bool fromPad =
            event.type >= SDL_EVENT_GAMEPAD_AXIS_MOTION && event.type <= SDL_EVENT_GAMEPAD_UPDATE_COMPLETE;
        wii::glyphs::OnEvent(event, fromPad ? SDL_GetGamepadFromID(event.gdevice.which) : nullptr);
        SDL_FRect rect;
        {
            std::lock_guard lock(g_touchMutex);
            rect = g_touchRect;
        }
        TouchEvent(event, g_window, rect); // a release goes there even over the overlay
        if (gpu::framestats::Enabled() &&
            (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
                event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
                event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION))
            gpu::framestats::NoteInputEvent(event.common.timestamp); // the debug screen's pad-to-game latency
        return used;
    }

    void Pump()
    {
        progress::TickSession();
        if (g_touched != g_window && secondscreen::Window() == nullptr) // closed under the finger
        {
            std::lock_guard lock(g_touchMutex);
            g_touched = g_window;
            if (std::exchange(g_touchDown, false))
                g_console.touch(false, 0, 0);
        }
        if (commands::Take(g_settings)) // the F3 menu's Commands page changed a key or a button
            ReadBindings();
        mouseinput::Frame(g_window, ToyboxKeysDriveOverlay(), InMenu(), ::game::Current().menuPointer);

        Seat();
        int keyboardUser = 0, padUser = 0;
        if (g_separated)
        {
            // The Toy Box and the mouse know Players 1 and 2 only.
            auto user = [](uint32_t device) {
                const int seat = g_joiner.SeatOrNext(device);
                return seat < playerdevices::SeatedUsers ? seat : 0;
            };
            keyboardUser = user(playerdevices::Joiner::Keyboard);
            padUser = user(g_pads[0] != nullptr ? SDL_GetGamepadID(g_pads[0]) : playerdevices::Joiner::None);
        }
        Reads reads[MaxUsers];
        SDL_Gamepad* pads[MaxUsers] = {};
        for (int user = 0; user < MaxUsers; user++)
        {
            reads[user].keyboard = g_seats.user[user].keyboard;
            pads[user] = g_seats.user[user].pad >= 0 ? g_pads[g_seats.user[user].pad] : nullptr;
        }
        TakeTurns(reads[0]);
        ToyboxSetPlayers(
            keyboardUser, padUser, pads[0] != nullptr, pads[1] != nullptr, pads[2] != nullptr, pads[3] != nullptr);
        for (int user = 0; user < MaxUsers; user++)
        {
            reads[user].raw = ToyboxWaitsForPadButton() && ToyboxPadDrivesOverlay(user);
            GamepadState physical;
            GamepadState state = ReadPlayer(
                reads[user], pads[user], user == keyboardUser ? mouseinput::HeldActions() : nullptr, physical);
            ToyboxFilterGamepad(state, &physical, &g_settings, user);
            SetHostGamepad(state, user, g_seats.user[user].alwaysConnected || pads[user] != nullptr);
            SendRumble(user, pads[user]);
        }
        ToyboxUpdate();
        hostpause::Set(ToyboxPausesGame(), 0); // the game reads the steady clock alone
    }

    void Stop()
    {
        gamemenu::RememberWindowSize();
        secondscreen::Stop();
        progress::EndSession();
        PortalShutdown();
    }

    bool OverlayOpen() { return ToyboxOverlayOpen(); }

    bool MenuTakesTouches() { return ::game::Current().menuPointer && InMenu(); }

    void SetTouchRect(float x, float y, float width, float height)
    {
        std::lock_guard lock(g_touchMutex);
        g_touchRect = { x, y, width, height };
        if (width <= 0 && g_touched == g_window && std::exchange(g_touchDown, false))
            g_console.touch(false, 0, 0);
    }
}

// The overlay's button pictures: the last device used (host/toybox_host/input.cpp's default is replaced whole).
glyphs::Style glyphs::MenuStyle() { return wii::glyphs::Current(); }
