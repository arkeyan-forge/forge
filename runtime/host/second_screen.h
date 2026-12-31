#pragma once

// A console's second screen, the 3DS's bottom one or the Wii U GamePad's, as the player wants it shown
// (docs/runtime/host/second_screen.md): the view in force, and the window of its own, which the main thread keeps and the
// thread that presents draws for.
#include "gpu/gpu.h"
#include "host/launcher.h"
#include "host/screen_places.h"

union SDL_Event;
struct SDL_Window;
struct SDL_FRect;

namespace secondscreen
{
    struct Screen
    {
        float aspect = 4.0f / 3.0f;
        View usual = View::Inset;              // without a setting
        const char *title = "", *french = "";  // the F3 menu's row and the window's title
        bool shortcut = false; // "Change screens" is a shortcut of its own, not one of the game's buttons
    };

    // Main thread, before the game's first frame. Reads [<game>.video] screens, inset_corner, inset_size, screens_window.
    void Start(SDL_Window* game, const Screen& screen, const LauncherConfig& config, const char* gameId, bool french);
    const Screen* Started(); // nullptr: the console has one screen
    bool WindowOffered(); // false where a second window cannot be: Window then shows the screen in the corner

    // Any thread. The view in force: never Window where it is not offered.
    Options Current();
    View Chosen();
    void Choose(View view);
    void Change(); // the next one round

    // Main thread, once a frame: opens and closes the window, and shows the last picture drawn for it.
    void Update();
    // The event is the window's own: nothing else must read it (keys apart, which stay the game's).
    bool IsFor(const SDL_Event& event);
    void OnEvent(const SDL_Event& event);
    SDL_Window* Window();
    SDL_FRect PictureArea(); // in its pixels, for touches
    bool Save(); // the view and the window's place, for the next time; false when the file was not written
    void Stop(); // before the program ends: Save, with the place the window has now

    // The thread that presents, before each gpu::Present: the picture to draw, all of it, or nullptr when no window
    // shows it; then Drawn.
    gpu::Texture* Picture();
    void Drawn();
}
