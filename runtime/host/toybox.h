#pragma once

// The Toy Box (docs/runtime/host/toybox_ux.md): the portal's seats, My Skylanders, figure management, and the quick swap wheel
// over the game. Configurable physical pad shortcuts: View held for the wheel (tap reaches the game), View + Y
// for the Toy Box, View + Start for F3 by default; shared [input] pad_wheel/pad_toybox/pad_menu. Keyboard:
// hold Tab for the wheel, tap Tab or F6 for the Toy Box. Either player opens them; the player who opened them drives
// them (host/toybox/owner.h) and the title gets no input from that player, while the other one plays on.
// F3 (View + Start on a pad by default) opens the game menu: volume, FPS counter, the settings a player changes in play, Report a problem
// (host/gamemenu.h); it takes the input as the Toy Box does.
// Drawn with Dear ImGui on the CPU (host/imgui_software.h) into one image that gpu::SetOverlay blends over the game.
#include "host/input.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct RuntimeSettings;
struct SDL_Window;
union SDL_Event; // no SDL header: the UWP host includes this file and SDL's headers refuse its API family

// After PortalInit and the window. With a real portal the seats are read-only (what the title reads from the toys).
void ToyboxInit(SDL_Window* window);

// Main thread, for every event: true when the menu used it (the title must not see it).
bool ToyboxHandleEvent(const SDL_Event& event);

// Main thread, for each player (`user` 0 to 3): physical pad shortcuts reserve their remap targets in the game-side
// state and return unused taps. Everything is hidden while that player drives an overlay. Hosts without separate
// physical/settings values use the defaults.
void ToyboxFilterGamepad(GamepadState& state, const GamepadState* physical = nullptr,
    const RuntimeSettings* settings = nullptr, int user = 0);

// Main thread, once per frame: runs ARKEYAN_TOYBOX_SCRIPT and redraws the menu when it changed.
void ToyboxUpdate();

// The F3 menu's Commands page waits for a pad button: the main loop then gives ToyboxFilterGamepad the pad as it is (no
// remapping, no keyboard), so the button pressed is the physical one.
bool ToyboxWaitsForPadButton();

// The F3 menu, the Toy Box or its wheel is open (including while the Commands page waits for a key or a button).
bool ToyboxOverlayOpen();
// Offline, the Toy Box over the game pauses it, unless the game asks for a figure (its portal sounds go on) or it shows
// the F3 menu's pages (docs/runtime/host/toybox_ux.md, "Pause").
bool ToyboxPausesGame();
// Opens the Toy Box for the keyboard and mouse's player (the touch buttons' Toy Box button); open already: nothing.
void ToyboxOpenForKeyboardPlayer();
// Main thread, every frame before ToyboxFilterGamepad: the player (0 or 1) the keyboard and the mouse are, the first
// gamepad's player (ARKEYAN_TOYBOX_SCRIPT's "pad=" presses go with it, "pad2=" with the other one of Players 1 and 2),
// and which players have a gamepad now (Players 3 and 4: their own). Player 1 has them all by default.
void ToyboxSetPlayers(int keyboardUser, int firstPadUser, bool pad0, bool pad1, bool pad2 = false, bool pad3 = false);
// An overlay is open and this player's pad drives it.
bool ToyboxPadDrivesOverlay(int user);
// An overlay is open and the keyboard and mouse drive it: the game does not hold the pointer and gets no click.
bool ToyboxKeysDriveOverlay();
// The Toy Box's keys (SDL scancode names, RuntimeSettings::toyboxKeys: open it, add the next figure, clear the portal,
// take off the keyboard player's Skylander, change screens) and
// whether Tab opens it too (toyboxTab). Main thread; the Commands page sets them again when it changes them.
void ToyboxSetKeys(const std::string (&keys)[5], bool tab);
// The current wheel hold key, as printed on the player's keyboard (also used by the Toy Box's hints).
std::string ToyboxWheelKeyName(); // empty: no key holds the wheel

// The keyboard as the game's input reads it: SDL_GetKeyboardState, plus the keys ARKEYAN_TOYBOX_SCRIPT holds ("hold=K"),
// without the keys pressed while the overlay is open (toybox::KeyMask: they are its keys until released).
const bool* ToyboxKeyboardState();

// [portal] toybox_auto_open (default on): when the game asks for a figure (its "place a Skylander on the portal" screen),
// the Toy Box opens by itself on that player's seat; it closes again when the prompt goes away. Emulated portal only.
void ToyboxSetAutoOpen(bool enabled);

// Any thread: a short message over the game (the Toy Box's toast, 4 s), in English or French by the game's text language.
// Nothing is shown when the Toy Box is unavailable (no window, or its fonts did not load).
void ToyboxNotice(const char* english, const char* french);

// Any thread: the game's big centred message replaced by ours where the game's is wrong (a screen its art covers for
// Players 1 and 2 only): `lines` in white, then `accent` in yellow, on a dark panel over the game's own, while the Toy
// Box is closed. Both empty: none.
void ToyboxSetCaption(std::string_view lines, std::string_view accent);

// Any thread: an achievement unlocked, as a toast with its picture for 6 s: its name (in the game's text language), its
// points and its picture as the title's PNG (empty: none). Decoded on the main thread, once.
void ToyboxAchievement(const std::string& name, uint32_t points, std::vector<uint8_t> png);

// ARKEYAN_TOYBOX_SCRIPT's "achievement" (test aid) calls `preview`: the achievements' side (kernel/xam_achievements.cpp)
// announces the title's first achievement as if unlocked, without saving it.
void ToyboxSetAchievementPreview(void (*preview)());

// One achievement as the overlay's Achievements page lists it: the title's own texts in its text language.
struct ToyboxAchievementRow
{
    std::string name, description; // the description unlocked, or the one the title shows while locked
    uint32_t points = 0;
    int64_t unlocked = 0; // unix time of the unlock; 0: locked
    bool secret = false; // locked and hidden by the title until unlocked: no name or description is shown
};
// The achievements' side (kernel/xam_achievements.cpp) gives the page the title's list and the player's unlocks;
// main thread, when the page opens (and when the F3 menu shows the count).
void ToyboxSetAchievementList(std::vector<ToyboxAchievementRow> (*list)());
std::vector<ToyboxAchievementRow> ToyboxAchievements(); // empty when there is no list (no source, or none in the title)

// A level started (game.cpp NoteLevel): the figures that ran out of health can play again.
void ToyboxLevelStarted();
// A Skylander out of health was revived (cheats::Revive): with the cheat on, every figure marked so can play again.
void ToyboxRevived();
