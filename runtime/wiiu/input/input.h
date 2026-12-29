#pragma once

// The console's controllers and its portal, played with the host's devices: the GamePad (vpad) is Player 1's, a Pro
// Controller (padscore) each other player's, the Portal of Power a USB device (nsyshid) in front of host/portal.h's
// portals. With them, the overlay: the Toy Box and the F3 menu.
#include <cstddef>
#include <cstdint>

union SDL_Event;
struct SDL_Window;

namespace wiiu::input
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
    };
    void SetMenuHost(const MenuHost& host); // before Start

    // Main thread, after the window and before the game's first thread. Reads launcher.ini and the environment, starts
    // the portal, the pads and the overlay.
    void Start(SDL_Window* window);
    // Every SDL event; true when the overlay or a portal key used it (quitting is the caller's).
    bool OnEvent(const SDL_Event& event);
    // Once per frame, after the events.
    void Pump();
    // Before the program ends.
    void Stop();

    bool OverlayOpen(); // the Toy Box or the F3 menu is open

    // True while one of the game's menus is on screen and answers to the touch screen (Adapter::menuPointer): the TV shows
    // the picture to touch.
    bool MenuTakesTouches();
    // Where the picture to touch is in the window, in pixels (0 wide: none is shown). A click or a finger there is a touch.
    // Any thread.
    void SetDrcRect(float x, float y, float width, float height);
}
