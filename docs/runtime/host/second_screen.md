# A console's second screen

> **Purpose:** where does the 3DS's bottom screen or the Wii U GamePad's go, and how does its own window work? · **Status:** current (2026-12-31) · **Tags:** none

Code: [`host/screen_places.h`](https://github.com/arkeyan-forge/runtime/blob/main/host/screen_places.h) (the places, the settings' words, no SDL),
[`host/second_screen.cpp`](https://github.com/arkeyan-forge/runtime/blob/main/host/second_screen.cpp) (the view in force, the window). Each console draws its own two
screens: [3ds/screens.md](../3ds/screens.md), [wiiu/picture.md](../wiiu/picture.md). Tests: `ArkeyanSecondScreenTest`,
`ArkeyanCtrScreensTest`, `ArkeyanWiiuInputTest` (the window opened, touched and closed on SDL's offscreen driver).

## The settings
In `launcher.ini`, `[<game>.video]`, the same keys on both consoles.

| Key | Values |
|---|---|
| `screens` | `inset` (the second screen in a corner of the first), `swapped` (the other way round), `top` (the first alone), `window` (the second in a window of its own). Absent: `inset` on the 3DS, `top` on the Wii U, whose games are made to be played without the GamePad's screen |
| `inset_corner`, `inset_size` | `bottom_right`, `bottom_left`, `top_right`, `top_left`; 10 to 50 % of the window's height, 25 by default |
| `screens_window` | the window's last place, `x,y,WxH`; written by the game |

The player changes `screens` in the launcher, in F3 > Settings (applied at once) and with **Change screens**: the left trigger on
the 3DS, `[input] key_screens` and `pad_screens` on the Wii U, none by default since its games use every button. Change
screens goes round corner, swapped, alone; the window takes the corner's place for a player who chose it.

## The window
- **It never holds the game.** The thread that presents draws the picture into a texture of the window's size and asks for a
  read-back; the main thread copies it into the window (SDL's window surface) two frames later. A second swap chain
  could wait for its own vertical blank. Past 1080 lines the picture is read at a half or less of the window's size.
- It takes neither the keyboard nor the focus, stays above the game (full screen too). Its close
  button hides the screen (`top`); the game goes on.
- It opens where it was left, else in the middle of a second monitor, else in the game's bottom right corner. A place no
  monitor shows any more counts as none, also when the monitor goes while the game runs.
- A mouse button or a finger in it touches that screen. A touch ends when the window closes under it.
- There is none on Android, on Xbox, in the Steam Deck's Game Mode (gamescope shows one window) and on SDL's offscreen
  driver: `window` is then `inset`, and the F3 menu does not offer it. The same when the system refuses the window.

## In a test
`ARKEYAN_SECOND_SCREEN_SNAPSHOT=<prefix>` allows the window on the offscreen driver and writes what it shows, one picture out of 300,
to `<prefix>_<n>.bmp`.
