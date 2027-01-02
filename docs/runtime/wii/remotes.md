# The Wii host's remotes: remote 1 from the host's input

> **Purpose:** how does the game read its remotes on the host, and how does a test press a button? · **Status:** current (2026-11-26) · **Tags:** [V]

## What the game asks
The game reads its remotes through the SDK's two libraries above the Bluetooth stack: **WPAD** (each remote's
connection and reports) and **KPAD** (the samples a game reads each frame: the buttons held, pressed and released, the
accelerometer, the pointer). The game's input manager calls `WPADProbe(remote, &type)` for each remote every frame: a
remote found (0, or busy) of a known type counts as connected, and only then does it call `KPADRead(remote, statuses,
16)` for its samples.

The host serves neither the Bluetooth stack nor the remotes' reports: `WUDInit` is answered as started, and the host
answers `WPADProbe` and `KPADRead` itself ([`consoles/wii/os.cpp`](https://github.com/arkeyan-forge/runtime-wii/blob/main/os.cpp), bound to the game's
addresses in `games/*/<id>/addresses.h`).

## Remote 1
- `WPADProbe`: remote 1 always found with a Classic Controller (type 2), including with no host gamepad or script;
  the others not (`WPAD_ERR_NO_CONTROLLER`, type 253).
- `KPADRead`: one sample for remote 1, none for the others. The sample is a `KPADStatus` (0xF0 bytes in this SDK):
  the buttons held (0x00), pressed since the last sample (0x04) and released (0x08), the accelerometer at rest (gravity
  along -Y, 0x0C-0x14, and its magnitude, 0x18), the device type (0x5C) and no error (0x5D). With a Classic Controller,
  its held, pressed and released buttons occupy 0x60/0x64/0x68, left stick x/y 0x6C/0x70, right stick x/y 0x74/0x78,
  and analog L/R triggers 0x7C/0x80. Words and floats are big-endian; the remaining fields are zero (no pointer).
- The buttons are WPAD's bits: Left 0x0001, Right 0x0002, Down 0x0004, Up 0x0008, + 0x0010, 2 0x0100, 1 0x0200,
  B 0x0400, A 0x0800, - 0x1000, Home 0x8000.

The keyboard and the first host gamepad give remote 1's own buttons, the remote held upright, each time the window's
events are read ([`consoles/wii/video.cpp`](https://github.com/arkeyan-forge/runtime-wii/blob/main/video.cpp)), nothing while the Toy Box is open
([ios.md](ios.md)); they add to the script's:

| Remote | Keyboard | Gamepad |
|---|---|---|
| A | Return | south |
| B | Backspace | east |
| 1 | 1 | west |
| 2 | 2 | north |
| + / - | = / - | start / back |
| Home | H | guide (Racing opens no Home menu) |
| D-pad | arrows | D-pad |

The keyboard and the same gamepad also drive the always-connected Classic Controller (the menus ask for the remote's
buttons, the game's controls take the Classic's). Gamepad face buttons follow position, regardless of their printed
labels. Its buttons have their own held, pressed and released history, independent of the remote's buttons:

| Host gamepad | Keyboard | Classic Controller |
|---|---|---|
| South | Enter | A (0x0010) |
| East | Backspace | B (0x0040) |
| West | Y | Y (0x0020) |
| North | X | X (0x0008) |
| Left / right shoulder | Z / C | ZL (0x0080) / ZR (0x0004) |
| Left / right trigger | Q / E (full travel) | Analog L/R (0..1), L (0x2000) / R (0x0200) when above half |
| Start / Back | = / - | + (0x0400) / - (0x1000) |
| Guide | H | Home (0x0800) |
| D-pad up / left / down / right | Arrows | Up (0x0001) / Left (0x0002) / Down (0x4000) / Right (0x8000) |
| Left stick | Arrows (full travel) | Left stick x/y (-1..1, Y up) |
| Right stick | none | Right stick x/y (-1..1, Y up) |

Each gamepad stick axis has a 0.2 dead zone; values beyond it are rescaled continuously to full travel and replace the
keyboard's value for that axis. Arrows also press the Classic D-pad; opposite arrows cancel on the stick, and diagonals
are normalized to length 1. Keyboard and gamepad buttons are OR'ed. Triggers have no stick dead zone and take the
greater host value, so Q/E always fully depress L/R. Keys 1 and 2 retain their remote-only mapping. Disconnecting a
gamepad clears its input; the Classic stays type 2 and keyboard and scripted input continue. Button transitions reflect
the combined inputs, so a button still held on the keyboard is not released when a gamepad disconnects.

## Pressing a button in a test
`ARKEYAN_WII_PRESS=<presses>` adds scripted presses, counted in remote 1's reads (one per frame in the game's loop):
`A@120+10,B@300` holds A for reads 120 to 129 and B for read 300 alone. A press is one or more buttons (`A B 1 2 + - H
U D L R`), `@`, the first read, and an optional `+count` (1 by default). A script that does not parse is logged
(`[remote] ARKEYAN_WII_PRESS: ...`) and ignored.

## Scripting a Classic Controller in a test
`ARKEYAN_WII_CLASSIC='A@120+10,lx=-0.8@120+60,ly=1@180'` uses the same zero-based `KPADRead` sample count as
`ARKEYAN_WII_PRESS`: comma-separated `<what>@<first>[+<count>]`, with count 1 by default. Buttons can be combined:
`A B X Y L R` (L/R also fully depress the analog triggers), `l r` (ZL/ZR), `+ - H` (Home), and `U D < >`
(D-pad up/down/left/right). An axis item sets `lx`, `ly`, `rx` or `ry` to a float in -1..1, directly in KPAD
coordinates: Y positive is up, with no dead zone applied to scripted values. Buttons add to the keyboard's and host
gamepad's; an active scripted axis replaces only that host axis, returning to the combined host value (or zero)
afterward. For overlapping items on the same axis, the last listed active item wins. The Classic is type 2 from the
first probe and read for the whole run, whether the variable is set or not. Invalid scripts are logged
(`[remote] ARKEYAN_WII_CLASSIC: ...`) and ignored; the Classic remains connected. Quote the value in the shell.

## Code and tests
[`consoles/wii/remote.{h,cpp}`](https://github.com/arkeyan-forge/runtime-wii/blob/main/remote.h): the script's parser and remote 1's samples (the
host's buttons with the script's, pressed and released against the last sample). `ArkeyanWiiRemoteTest` (in `ctest`):
the parser and its errors, a press's sample sequence, the host's buttons, Classic button bytes and transitions,
stick floats and dead zones, analog/digital triggers, connection changes, scripted Classic inputs and host overrides,
keyboard button mappings and normalized arrow input, keyboard/gamepad/script combinations, and unchanged remote samples.
The keyboard conversion is a pure function with no SDL types; `video.cpp` samples the keys and calls it.

## Not yet
The pointer (the sensor bar), the accelerometer's motion, the other extensions (the Nunchuk, the Wii Wheel's sideways hold),
remotes 2 to 4, the speaker and the rumble.

## Button glyphs
The game shows the Classic Controller's buttons (a, b, x, y, L, R, ZL, ZR, +, -) as pictures in cells of its font pages.
[`runtime/host/atlas_glyphs.{h,cpp}`](https://github.com/arkeyan-forge/runtime/blob/main/host/atlas_glyphs.h) redraws those cells for the device in use, with the Xbox
host's drawing ([`host/glyph_draw.{h,cpp}`](https://github.com/arkeyan-forge/runtime/blob/main/host/glyph_draw.h), the embedded Bungee): the pad's buttons
by position (a South, b East, x North, y West, L and R the triggers, ZL and ZR the shoulders, + Start, - Back: the
mapping above), PlayStation shapes, Nintendo letters, or keycaps of the keys above, named on the player's keyboard
layout (the keys are read by position: on AZERTY the L trigger's keycap reads A). The setting is the launcher's
`[<game>.input] glyphs=` (`auto` by default: the keyboard until a pad is opened or used, then the last device used;
`wii`: the game's own pictures). The game registers its pages (`games/*/<id>/glyphs.cpp`: the XXH3 of each page's encoded
bytes, its size and its cells; a page of coverage, I8 beside a colour page of the same layout, gets the pictures' alpha
as its intensity). Both renderers call `Redraw` after decoding a texture of a registered size, and keep a registered
page only for the style generation it was drawn for, so a change of device redraws at once. SuperChargers Racing: two
1024x1024 pages (CMPR colour, I8 coverage), 16 cells each; a cell the page stores on its side (`turned`) is redrawn on
its side; the remote's and the Nunchuk's buttons stay the game's. `ArkeyanWiiGlyphsTest` (in `ctest`): a synthetic page,
only its cells redrawn, the coverage page's intensity, unlisted textures untouched, the game's own pictures, the
generation, the keycaps on an AZERTY keymap.