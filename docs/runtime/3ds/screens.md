# The 3DS's two screens in one window

> **Purpose:** where do the console's two screens go, how is the bottom one touched, and which button is which? · **Status:** current (2026-12-31) · **Tags:** none

Code: [`3ds/screens.h`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/screens.h) (the 3DS's shapes and inputs, no graphics; the views are
[host/second_screen.md](../host/second_screen.md)'s), [`3ds/display.cpp`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/display.cpp)
(the 60 Hz thread, the presentation), [`3ds/main.cpp`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/main.cpp) (the options). Test: `ArkeyanCtrScreensTest`.

## The places
| View | What it shows |
|---|---|
| `inset` (default) | the top screen fills the window, the bottom one in a corner over it |
| `swapped` | the bottom screen fills the window, the top one in the corner: for the menus |
| `top` | the top screen alone |
| `window` | the top screen alone, the bottom one in a window of its own |

The left trigger goes from one to the next (`window` in `inset`'s place once the player has chosen it), and the last one used
is kept for the next start. An inset the game leaves all black is not shown. The settings and the window:
[host/second_screen.md](../host/second_screen.md).

## Wider than the console
The top screen is 5:3. With the aspect on auto its view is as wide as the window, up to 2.4 (a 21:9 monitor): the
renderer draws the 3D scene into a longer picture, and the flat pictures (the texts, the bars) keep their proportions
at the centre. A flat picture that reaches both edges of the console's screen, a backdrop or a fade, reaches the
window's (`HostRenderer::Widen`). The bottom screen keeps its 4:3.

## The inputs
By their places on the pad, not by their letters: the console's A is on the right, B at the bottom.

| Input | 3DS |
|---|---|
| right, bottom, top, left button | A, B, X, Y |
| the shoulders, Start, Back, the D-pad | L and R, Start, Select, the D-pad |
| the left stick | the circle pad |
| the right stick | moves a cursor over the bottom screen, which goes away after 2.5 seconds |
| the right stick pressed, or the right trigger | touches there |
| the mouse, a finger | touches the bottom screen where it is shown, its own window included |

The game's pictures of A, B, X, Y, L and R, and those of Start, Select and the Circle Pad in Racing's fonts, follow the pad
in use, or the keyboard ([Button glyphs](../wii/remotes.md)): each game lists the cells of its font in
`games/*/<id>/glyphs.cpp`. They are 10 to 30 pixels wide on the console, so the page is redrawn four times as large
(`wii::glyphs::RedrawLarger`).

## Not done
Stereoscopic 3D: the left eye's picture is the one shown. The gyroscope and the camera.
