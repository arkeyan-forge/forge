#pragma once

// The host's devices for a console that is not the Xbox 360 (the Wii U and the 3DS hosts): the pads, the keyboard and
// the mouse as each player's pad (host/input.h's GetGamepad), the portal, a touch screen, and the overlay with them: the
// Toy Box and the F3 menu.
#include <cstddef>
#include <cstdint>
#include <memory>

union SDL_Event;
struct SDL_Window;
struct RuntimeSettings;
class PortalBackend;
namespace secondscreen
{
    struct Screen;
}

namespace consoleinput
{
    // What the F3 menu changes at once. Without one of them its value is saved, for the next start.
    struct MenuHost
    {
        const char* gameVersion = "";
        uint64_t (*framesPresented)() = nullptr;
        void (*setVolume)(uint32_t percent) = nullptr;
        void (*setFrameRate)(uint32_t fps) = nullptr;
        void (*setEdgeSmoothing)(uint32_t mode) = nullptr; // edgesmoothing::Mode
        uint32_t (*edgeSmoothing)() = nullptr;             // the mode in force
        uint32_t (*guestThreads)() = nullptr;              // running now, for the debug screen
        size_t (*textures)() = nullptr;                    // the host's, alive, for the debug screen
        uint32_t sceneWidth = 1024, sceneHeight = 576;     // the console's picture, for the render scale's row
    };
    void SetMenuHost(const MenuHost& host); // before Start

    // The console's side of the devices.
    struct Console
    {
        const char* players = ""; // the log's words on which pad is whose
        std::unique_ptr<PortalBackend> (*createUsbPortal)() = nullptr;
        void (*portal)(PortalBackend* portal) = nullptr;      // once, at the start; null: none is ever attached
        void (*touch)(bool down, float x, float y) = nullptr; // 0 to 1 on the picture to touch. Main thread
        const secondscreen::Screen* screen = nullptr; // the console's second one (host/second_screen.h), kept
    };

    // Main thread, after the window and before the game's first thread. Reads launcher.ini and the environment, starts
    // the portal, the pads and the overlay.
    void Start(SDL_Window* window, const Console& console);
    // Every SDL event; true when the overlay or a portal key used it (quitting is the caller's).
    bool OnEvent(const SDL_Event& event);
    // Once per frame, after the events.
    void Pump();
    // Before the program ends.
    void Stop();

    bool OverlayOpen(); // the Toy Box or the F3 menu is open

    // True while one of the game's menus is on screen and answers to the touch screen (Adapter::menuPointer).
    bool MenuTakesTouches();
    // Where the picture to touch is in the window, in pixels (0 wide: none is shown). A click or a finger there is a touch.
    // Any thread.
    void SetTouchRect(float x, float y, float width, float height);

    // The F3 menu's values (host/gamemenu.h) as the game starts with them (console_menu.cpp).
    void StartGameMenu(const RuntimeSettings& settings, SDL_Window* window);
}
