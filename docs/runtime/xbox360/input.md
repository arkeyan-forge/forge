# Input

> **Purpose:** how does pad and keyboard input reach the title (XAM input, key map, scripted presses, glyphs)? · **Status:** current (2026-10-26) · **Tags:** [Xbox] [Lux] [Alchemy]

Code: [`kernel/input.cpp`](https://github.com/arkeyan-forge/runtime-xbox360/blob/main/kernel/input.cpp) (XAM), [`host/input.{h,cpp}`](https://github.com/arkeyan-forge/runtime/blob/main/host/input.cpp)
(state + scripted presses), [`main.cpp`](https://github.com/arkeyan-forge/runtime-xbox360/blob/main/main.cpp) (SDL reading), [`host/glyphs.cpp`](https://github.com/arkeyan-forge/runtime-xbox360/blob/main/host/glyphs.cpp),
[`host/uwp/main.cpp`](https://github.com/arkeyan-forge/runtime-xbox360/blob/main/host/uwp/main.cpp) (Windows.Gaming.Input). Class **[Xbox]** (XInput model); glyphs **[Lux]** and **[Alchemy]**.

## XAM side

- **Users 0 to 3 can have a device** (`host/input.cpp` keeps a state, a packet counter and a script per user). User 0 is the
  keyboard and the first pad; **user 1 (Player 2) exists only while it has a device**: a second SDL gamepad (any pad but
  the first; `main.cpp`: when the first pad goes away the second becomes user 0), or a `ARKEYAN_PRESS2` script. **Users 2
  and 3 (Players 3 and 4)** are the third and fourth SDL gamepads (in the order they connect, never the keyboard; rumble
  at Player 2's setting; with the keyboard a player, the second and third) or `ARKEYAN_PRESS3`, `ARKEYAN_PRESS4` and a press file's `3 ...` and `4 ...` lines. Online play
  carries users 0 and 1 only (`netplay::NetUsers`).
  `XamInputGetCapabilities(user, flags, X_INPUT_CAPABILITIES*)` / `XamInputGetState(user, flags, X_INPUT_STATE*)` return
  `ERROR_DEVICE_NOT_CONNECTED` (0x48F) for any other user, and for users 1 to 3 without a device. [V] with `ARKEYAN_PRESS2` on Giants (a Player 2 joins, a second figure is placed and both play); a real second
  pad is untried (no second pad here). Not done: Windows.Gaming.Input on Xbox UWP (`host/uwp/main.cpp` feeds user 0 only),
  the keyboard for Player 2.
- Capabilities (0x14 bytes): `+0` type 1 (gamepad), `+1` subtype 1, `+4` a gamepad block with every input present
  (buttons `0xF3FF`, triggers 0xFF, sticks -1), `+0x10`/`+0x12` vibration 0xFFFF.
- `X_INPUT_STATE`: `+0` packet number, `+4` `XINPUT_GAMEPAD`: u16 buttons, u8 left/right trigger, s16 thumbLX/LY/RX/RY.
  Button masks: DpadUp 1, Down 2, Left 4, Right 8, Start 0x10, Back 0x20, LeftThumb 0x40, RightThumb 0x80, LB 0x100, RB 0x200,
  A 0x1000, B 0x2000, X 0x4000, Y 0x8000.
- **Packet number** = the host's counter that changes whenever the state does; scripted presses add `0x10000` so they differ from host-only states.
- `XamInputSetState` (vibration, `user`, `flags`, `X_INPUT_VIBRATION*`: two u16 motors) returns success and keeps the request (`SetHostVibration`); the host's main loop sends it to that user's pad, scaled by the player's rumble setting, below.
- The portal uses ordinals 0x4A1/0x4A2 of the same module ([lux/portal_title_side.md](../../engines/lux/portal_title_side.md)).

## Host side

- `main.cpp` reads the keyboard and the SDL gamepad each loop: keyboard actions in `g_keyActions` order `a b x y start back lb rb lt rt`,
  left stick (4 keys), right stick (4 keys), d-pad (4 keys). Defaults: **a Space, b X, x C, y V, start Return, back Backspace, lb Q, rb E,
  lt 1, rt 3, left stick W S A D, right stick I K J L, d-pad arrows**; Escape is always Back as well. Gamepad: SDL south/east/west/north =
  A/B/X/Y; sticks and triggers (`axis >> 7`); the keyboard's stick keys win over the pad's when non-zero.
- **Automatic reads the last device used** (`device = auto` with the keyboard and the first gamepad on one player,
  `host/active_device.h`, `ArkeyanActiveDeviceTest`): each frame only one of the two is read. A device takes over when
  it holds an input (a bound key or Escape; a pad button, a stick or trigger past 8000) and the other one has held
  nothing for 0.5 s; while the device in use holds anything it keeps the player. A pad mapped to keys (Steam's Desktop
  layout, a key mapper) sends one push as both a key and a stick: before, both were read and menus moved twice. The
  mouse's held actions are always read; the Toy Box's pad shortcuts read the pad either way. The log says
  `[input] automatic: the gamepad` (or `the keyboard`) at each change.
- Settings: `[input] device = auto|keyboard|gamepad`, `gamepad = <key>` (`host/pad_key.h`: GUID, vendor, product and rank, so Steam's
  virtual pads differ; replaces another pad when plugged in later), `key_<action>`; `--list-gamepads` prints `key  name`.
- **The Toy Box filter**: `ToyboxFilterGamepad(state, physical, settings, user)` runs for each player. While a player drives the
  Toy Box or its wheel (the one who opened it: [toybox_ux.md](../host/toybox_ux.md), "Two players") it removes what they use from
  that player's pad state, the other player's going to the title, and gives a *tap* of View back to the title when released within
  0.25 s. After closing, input stays off until buttons
  are released **and sticks/triggers are within a dead zone** (sticks past 8000 and triggers past 30 count as held): SDL and
  Windows.Gaming.Input apply no dead zone, so waiting for exactly 0 kept the title deaf forever (fixed).
- **Toy Box keys**: `gamemenu::Init` applies the parsed `[input] key_toybox`, `key_toybox_add`, `key_toybox_clear`,
  `key_toybox_takeoff` through `ToyboxSetKeys`; F3 > Commands applies them again on each change. Defaults are
  F6/F7/F8/F9, with Tab as a second open key:
  tap for the Toy Box, hold 0.25 s for the wheel, release to choose. An explicit `key_toybox` transfers Tab's tap/hold
  behaviour to that key. Open/close, repeat suppression and release all use the same scancode; the portal event watch
  reads the configured add/clear scancodes. `ArkeyanCommandsTest` checks defaults, saved keys, Tab, reset and hit testing.
  Swap notices identify right-stick directions in English and French even when the page abbreviates their action as “Same”.

The menu mouse script uses canvas coordinates (1280×720): `ARKEYAN_TOYBOX_SCRIPT="F3:30,move=640/172:31,click=640/172:32"`.
`move=x/y` hovers without changing keyboard focus; `click=x/y` and `rclick=x/y` click; `wheel=up|down` scrolls. Each logs
the selected row/card and `hover menu=<row>`, `hover commands=<row>/<column>`, `hover card=<index>` or `hover none` from the
actual topmost drawn hit. Hover and click share hit testing; a dialog backdrop blocks the content beneath it.
[`tools/regress/f3mouse.sh`](../../../tools/regress/f3mouse.sh) `<SSA disc>` automatically wraps the whole run in
`../gamelock.sh`, uses scratch settings/figures/saves, and ends with PASS or FAIL. The game and its timer close fd 3;
the timer signals only the captured game PID, escalates to KILL and is reaped on exit. No process-name search is used.
A real run must show an outline over the FPS row and the fourth Toy Box card without moving their keyboard selection,
then select them by click; enable the mouse and rebind B's mouse cell on Commands; save and apply the bindings, scroll
the cards, write all nine screenshots and leave no game process. Also check a saved custom open key by tapping it and
holding it for the wheel, use the saved add/clear keys, restart to confirm persistence, then Reset to restore Tab/F6/F7/F8.
Rebind a right-stick key to an occupied key and check the toast names the other action; an unused or unchanged key has no swap toast.
Run the host startup/pointer unit checks with `python3 -I tools/regress/f3mouse_unit.py` and timer checks with
`bash tools/regress/pid_timer_test.sh`; both also run in `tools/test_all.sh --quick`, without starting a game.

## Two players [Xbox] (2026-12-15)

Users 0 to 3 are Players 1 to 4 (`host/input.h`). `[input] device` says which device each reads
(`host/player_devices.h`, `ArkeyanPlayerDevicesTest`):

| `device` | Player 1 | Players 2 to 4 |
|---|---|---|
| `auto` (default) | the keyboard, the mouse and the first gamepad | the second, third and fourth gamepads, once there |
| `separated` | the first device pressed | the next devices pressed, in order |

- Separated: the keyboard (with the mouse) and each gamepad are controllers of their own. A device takes the first free
  player on its first press (a bound key or Escape; a pad button, stick or trigger), as a console's "press start" does,
  and frees it when unplugged. Player 1 is always connected; the others once a device took them. The mouse alone does
  not join.
- Older values: `keyboard` and `gamepad` (before 0.10.0) read as `auto`; `auto` with `keyboard_player` `player1` or
  `player2` (the 0.10.0 betas' two-player entries) as `separated`. `[input] gamepad` (the pad to use) is no longer read.
- Online play sends one local player: `auto`.
- One pad listed twice (macOS): a pad connected while the game runs can come through SDL's MFi driver and its HIDAPI
  driver both (a PS4 pad was then Players 2 and 3, #599). The HIDAPI device takes the MFi one's place, an MFi twin of an
  open pad is left out (`host/pad_twin.h`, `ArkeyanPadTwinTest`; `[input] gamepad ... replaces the same pad`).
- The Toy Box, the touch buttons and the mouse know Players 1 and 2: the Toy Box's pad shortcuts and pad navigation
  follow the first gamepad's player, its keys the keyboard's (Player 1 when the keyboard is Player 3 or 4, or before
  it joins, where it would join); while it is open the other player gets no input. With four players in Spyro's
  Adventure (`[ssa] four_players`), Players 3 and 4 get Toy Box seats like Player 2's, driven by their own pads.
- Rumble follows each player's pad (`rumble_p1`, `rumble_p2`; Players 3 and 4 Player 2's). The menu pointer presses
  for Player 1 (`PressButtons`).
- The button glyphs stay one style per session: auto follows the last device used, by any player (Players 3 and 4's
  pads included, so a joining player's "Press A" shows their buttons once they touch their pad). Automatic, they
  follow the device Automatic reads (above).

## Mouse [Xbox] (2026-11-02, all four games)

Code: `host/mouse.{h,cpp}` (the names, the bindings over the game's defaults, the capture's state machine; no SDL),
`host/mouse_input.{h,cpp}` (the SDL side: events, SDL's relative mouse mode, the actions held), `main.cpp` (`ReadHostGamepad` takes the
mouse's actions for Player 1 beside the keyboard's), `game::Adapter::mouseDefaults` and `menuLevels` (each game's adapter),
`game::InMenuLevel` and `game::InMenu` (`game.cpp`). Test: `ArkeyanMouseTest` (names, bindings, every capture transition below, the
game-menu pointer), `ArkeyanAlchemyMenuTest`, `ArkeyanJuiceMenuTest`, `ArkeyanGuiMenuTest`, `ArkeyanSettingsTest` (the lines), `ArkeyanInputTest`
(`PressButtons`).

- **Off by default.** `[<game>.input] mouse=1` turns it on ([settings.md](../../getting-started/settings.md)). Off, or nothing mapped:
  `mouseinput` makes no SDL call, `ReadHostGamepad` gets `nullptr` and runs the path it ran before; the pointer is never hidden.
- **Bindings.** One button (or wheel direction) per action, any action (movement included): `mouse_<action>`. With no line, the game's
  attack 1 is on the left button and attack 2 on the right (SSA `a`/`x`, Giants `a`/`x`, Swap Force and Trap Team `x`/`b`). A mouse
  action is held like its key: buttons while pressed, a wheel tick for 120 ms. Moving the mouse does nothing. Player 1 only.
- **Capture** (`mouse::Capture`): the pointer is hidden and kept in the window (`SDL_SetWindowRelativeMouseMode`) only while all hold:
  a mouse action is mapped, the window has the focus and is not minimized, no F3 menu, Toy Box or wheel is open (`ToyboxOverlayOpen`),
  and the level is not one of the game's own menus (`menuLevels`: SSA `frontend`, Giants and Trap Team `title` (`\level\<name>.arc`,
  `game::LevelArcOfFile`), Swap Force `ui\mainmenubackground\mainmenubackground` (its zone lookup); before the first level, the logos and the title, counts as a menu). A loss of focus
  (Alt-Tab, Cmd-Tab, a dialog) or a minimized window frees it until a click in the window takes it back; **that click, and any button
  still held when the pointer is taken, never reach the game** (released first). Closing the F3 menu or the Toy Box takes it back at
  once. Quitting frees it before anything else. A crash ends the process: the system frees the pointer. The log says
  `[mouse] on: a=Mouse Left, x=Mouse Right`, `[mouse] pointer held by the game` / `free`.
- **The game's menus inside a level** (pause, options, shops): told by `game::Adapter::MenuOpen`, read from the game's memory each
  frame; `game::InMenu` is a menu level or `MenuOpen()`. There the pointer is free, as on the front end. A game without `MenuOpen`:
  those menus look like play, the pointer stays hidden and a mapped click does its action.
- **The pointer in the game's menus** (`mouse::MenuPointer`, `mouse::Menu()`): for a game with `game::Adapter::menuPointer`, while
  `game::InMenu` and no F3 menu, Toy Box or wheel is open, **whatever the switch says** (`mouse=0` and nothing mapped included). The
  main thread gives it the pointer's place on the 1280×720 canvas (fitted in the window, like the F3 menu; off the black bars) and
  each left click; the game's own menu hook takes them on the game's thread (`Take`: the place, and the clicks since the last call),
  gives the focus to the item under the pointer and picks it on a click. Leaving the menu drops the clicks not taken, so a click never
  carries over into the next menu. Out of the menus nothing changes; a game without `menuPointer` behaves as before. The log says
  `[mouse] game menu pointer on` / `off`. In an online session or a recording (`netplay::Enabled`, `State::session`) it stays
  out and the pads drive the menus: the focus its hook writes would move one game's menu only. The menu hooks are per game:
  Spyro's Adventure's, the script menus (Giants, Trap Team), the Juice menus (Swap Force) and the Gui menus (SuperChargers,
  Imaginators) below.
- **Spyro's Adventure's menus** (`games/spyros-adventure/ssa/menus.cpp`, `menu_pointer.{h,cpp}`, hooked after the UI copies the pads,
  `GAME_HOOK_Ui_ReadPads`): the UI manager holds nine menus, each a tree of pages; a page that takes input holds a tree of items, the
  focused one, and up/down/left/right links between items by id. A page with the focus is a menu, one without but with its own
  actions a notice (its OK); either makes `MenuOpen` true, until none has been seen for 1 s (a page holds no focus for a frame while
  it moves it, and none for a moment while one screen replaces another). Each item's box is its model's bounds at its place (the UI
  camera looks straight on, 480 units high: 1.5 canvas pixels a unit). Hover: the game's own focus request (the page moves the focus
  on its next frame, with its own animations), only when the pointer moves, so a pointer at rest never takes the focus from the keys.
  A click: on the focused item Accept, on another item the focus first then Accept once the game has moved it; a page with a single
  item (the title's Press START) or none (a notice) takes a click anywhere. Accept is A on player 1's controller for 150 ms
  (`PressButtons`, `host/input.h`): the title's Press START also starts the game's session from the pads. The log says
  `[menu] focus <item id>` and `[menu] accept`. Test: `ArkeyanSsaMenuTest`, `tools/regress/ssa_menu_mouse.sh <disc>` (title to
  `level_027` with clicks, then hover and a click in the pause menu). Back has no mouse button: B on the keys or a pad.
- **Script menus** (Giants, Trap Team; `engines/alchemy/script_menu.{h,cpp}`, `menu_pointer.{h,cpp}`, started by
  `games/*/{giants,trapteam}/menus.cpp` with the game's vtables): the game's script runs them (`Menus.ai`), so they are read
  from the script's variables, as the portal prompt is, on a thread of their own that a scan of the physical heap points to
  them. Both games keep the same objects (a variable's name at +8, its value at +0x1C; a structure's members at +0x18, its
  type at +0x1C; Trap Team tags the low bit of a name's pointer); only the vtables, the type names and the sprite's size
  offset differ. `current menu` holds the page on screen (Giants' `Menu Page Info`, Trap Team's `Menu - Page Info`), 0 in
  play: that is `MenuOpen` (kept 300 ms across a change of page). Its `items` are `Menu Item Info`s (`Menu - Item Info`);
  each item's box is its `container sprite`'s top left on the canvas (+0x3C, +0x44) and its size (Giants +0xB4, +0xB8;
  Trap Team +0xBC, +0xC0) times 1.5 (the art is drawn for 480 lines); `unselectable` ones are left out. The focused item
  is the one a menu's `selection cur` holds (each menu's highlight has its own: the reader takes the one that holds an
  item of the page). The script takes no focus request from outside, so the focus moves by d-pad presses on player 1's
  controller (`PressButtons`, 250 ms apart), each towards the item along the larger distance between their centres (the
  other axis once if the focus did not move, then it gives up), and Accept is A. Hover moves the focus, except in a
  carousel (Giants' pause menu, a `Menu - Scrolling - Page Scroll Info` in the page's `extra data`): the focus scrolls it
  at its ends, which would pull the items from under a pointer at rest, so there a click picks the item (the focus, then
  A). Trap Team's pause menu and its mode menu are rings of 3D objects: their items' sprites sit at the canvas centre with
  no size, so a page with two items or more and no box is turned by its sides (`alchemymenu::Page::turns`): a click in the
  middle third of the canvas is A on the centred item, one in the left or right third presses Left or Right; hovering
  does nothing. No page (the title's Press A screens), a page with a single item or none (a notice): a click anywhere is
  A. The log says `[menu] page <address>: <n> items` with each item's box (`, a carousel turned by its sides` for a
  ring), `[menu] focus: d-pad <buttons> from <item>`, `[menu] turn: d-pad <buttons>` and `[menu] accept`. Test:
  `ArkeyanAlchemyMenuTest`, `tools/regress/giants_menu_mouse.sh <disc>` (title to the tutorial with clicks and a hover,
  then a click on Settings in the pause menu), `tools/regress/trapteam_menu_mouse.sh <disc>` (title to the tutorial with
  clicks and a hover on the save slots, then the pause ring turned right and left). Back has no mouse button.
- **Juice menus** (Swap Force; `engines/alchemy/juice_menu.{h,cpp}`, `juice_pointer.cpp`, started by `games/swap-force/swapforce/menus.cpp`):
  every page is a Juice list (`igJuiceList`) of items, each with a box (`_min`, `_max`) in the list's scroll placeable, under a
  tree of placeables. A placeable maps a point of its own space to its parent's: its pivot (a fraction of its `_extent`) sits at
  its `_position`, scaled by `_scale` about it; the top one is the 1280×720 canvas. Nothing is looked up by address: the game
  keeps metadata for each class (read by `class_meta.{h,cpp}`, shared with the Gui menus), and the reader finds the lists'
  vtable from it (each vtable's first entry, getMeta, is
  `lis; lwz r3; blr`, loading the class's metadata: its name at +8; its fields at +0x14, the list's size in bytes in the word
  before; a field's offset in the high half of +0x10, its name at +0x1C, a bit field's shift at +0x28), then every field by
  name. The lists are found by a scan of the physical heap (~0.1 s; every 2 s on the front end while no page is on screen, every
  10 s in play: the game reuses its lists, the pause menu takes the main menu's). A page is a list with `_hasFocus`, items and no
  placeable above it `_finalHidden` (bit 8; `_hidden`, bit 5, is not what the engine shows) or at alpha 0: a page under another
  keeps its focus but is hidden; when two are on screen, the newest wins. That is `MenuOpen` (kept 300 ms across a change of
  page). A list keeps each player's focus apart: `_hasFocus` is a byte per player, `_focusItem` an item per player; the page
  is the first focused player's (a menu only Player 2 drives holds only Player 2's), and its focused item that player's. A
  list showing fewer items than it holds (`_visibleItems`) counts as a carousel. The focus moves and Accept as in Giants
  (`alchemymenu::Driver`), pressed on that player's controller, with the same log lines (`, player <n>` after the item count
  for another player than the first) and `[menu] <n> Juice lists (<ms>)` at each scan that finds a different number.
  Test: `ArkeyanJuiceMenuTest`, `tools/regress/swapforce_menu_mouse.sh <disc>` (title to the tutorial with clicks and a
  hover, then a hover and a click on OPTIONS in the pause menu). Back has no mouse button.
- **Gui menus** (SuperChargers, Imaginators; `engines/alchemy/gui_menu.{h,cpp}`, `gui_pointer.cpp`, started by
  `games/*/{superchargers,imaginators}/menus.cpp`): the Juice classes became the Gui ones (`igGuiList`, `igGuiPlaceable` with
  the same fields), but the menus no longer use the lists: the pages read as Juice lists hold no item and never the focus.
  Every screen is a project (`igGuiProject`) of the Gui context (`igGuiContext`; the game makes several in the physical heap
  and runs its screens in the one that holds projects, found by a scan of the heap, ~0.1 s, then kept), its `_projects` by
  priority, highest first. Each project holds its focus per controller (`_focusPlaceable`, player 1's first). A page is the
  first project whose focus is set and shown (no placeable from it up `_finalHidden`, bit 11, or at alpha 0): that is
  `MenuOpen` (kept 300 ms across a change of page). Its items are the focused placeable's siblings (its parent's
  `_children`) that have a behaviour (`_behavior`, the game's class that makes a placeable a button: every difficulty card
  is a `CGuiBehaviorPauseMenuDifficultyOption`, every pause menu option its own class, `...OptionQuit`,
  `...OptionOpenMenu`); the pictures around them have none. Where a placeable sits on the canvas, after its anchors (the art is
  drawn for 1920×1080, anchored to a side or the centre), its animations and the scaling to the canvas, is in its `_state`
  (not in the metadata, read as SuperChargers lays it out, Imaginators the same): a 2D transform, its x axis at +0 and y axis
  at +0x10 (the rotation and scale of the placeable and all above it), the placeable's top left at +0x30 and its size at
  +0x4C, all in canvas pixels; an item's box holds its four corners. An item mostly off the canvas makes the page a carousel
  (the pause menu keeps its focused option in the middle and scrolls the others to it): a click picks, hovering does nothing.
  The focus moves and Accept as in Giants (`alchemymenu::Driver`), with the same log lines, `, a carousel` after a carousel's
  item count, and `[menu] Gui context <address> (<ms>)` when the context is found. The titles take a click anywhere (A); the
  boxes logged with a new page may be those of its opening animation. Imaginators' software licence is accepted with Y, which
  has no mouse button. Test: `ArkeyanGuiMenuTest`, `tools/regress/superchargers_menu_mouse.sh <disc>` (the title, a hover and
  a click on the difficulty to the intro, then a click in the pause menu in the rift tunnel),
  `tools/regress/imaginators_menu_mouse.sh <disc>` (the title, the licence with Y, a hover and a click on the save slots and on
  the difficulty). Back has no mouse button.
- **Test aid**: `ARKEYAN_PRESS` items `mleft`, `mright`, `mmiddle`, `m4`, `m5` (`mleft:20` clicks at 20 s, `mleft:20:1` holds 1 s) and
  `wheelup`, `wheeldown` (one tick) go through the same bindings and capture; a script stands for a focused window. Each logs
  `[mouse] script: Mouse Left (held pointer: the game's)` or `(free pointer: not the game's)`; `ARKEYAN_INPUT_LOG=1` shows what the title read.
  With the Toy Box closed, `ARKEYAN_TOYBOX_SCRIPT`'s `move=x/y` and `click=x/y` (canvas pixels) go to the game's menu pointer; each logs
  `[mouse] script: game menu click 640/360`.
- **By hand only** (no real mouse or keyboard in tests): Alt-Tab and Cmd-Tab while playing, a minimized window, quitting with the pointer
  held, a crash, the click that takes it back.

## Touch [Xbox] (2026-12-10, all six games)

Code: `host/touch.{h,cpp}` (the layout and the fingers; no SDL), `main.cpp` (`TouchEvent`: the SDL finger events, and the pointer events
SDL makes of a touch; the state merged into the keyboard's player after `ReadHostGamepad`), `toybox/draw.cpp` (`DrawTouch`, on the Toy
Box's canvas over the game), `game::Adapter::inputRows`. Test: `ArkeyanTouchTest`, `ArkeyanSettingsTest` (the lines).

- **Off by default.** `[input] touch=1` ([settings.md](../../getting-started/settings.md)); Arkeyan Launcher's switch is on Android only.
  The runtime does not check the system: on a desktop, a touch screen (or a Mac's trackpad, which SDL reports as fingers) drives it.
- **The controls** are the game's actions (`inputRows`): one button per distinct action, a second button on an action already placed
  left out (Swap Force: A, X, B, Y, LT, Back, Start, not RB, LB, RT), each with its letter only. Then the left stick, the right stick
  when the game has actions on it (SSA), and a Toy Box button at the top centre. They sit on the 1280-wide canvas, so on a screen
  wider than it the sides stay empty. `touch_size` scales them, `touch_opacity` sets their alpha; a held control is twice as opaque.
- **The stick**: floating by default (it appears where the thumb lands on the left half of the screen, off the buttons; in a game
  menu too, so the left half never points), or fixed (`touch_stick=fixed`). The right stick is always fixed.
- **Fingers**: one per control, any number at once; a button stays held until its finger lifts, wherever it slides. The Toy Box
  button opens the Toy Box, which then takes the touches as a pointer (SDL's pointer events); with the touch buttons on, B's
  hint ("Close", "Back") is a button at the right of a page's footer when the other hints leave room (`PageFooter`), and
  every B hint takes a tap (`HintsFrom`): the way out with no B, Escape or right click (`toybox/draw.cpp`).
- **The pointer**: SDL sends a pointer press for the first finger before the finger itself; one on a control is dropped, with its
  moves and release, so a button never clicks the game's menu under it. A touch off the controls on the right half (or anywhere with the fixed stick)
  points in a game menu, as the mouse does.
- **Hiding**: a key or a pad button (or a stick pushed past half) hides the controls and lets them go; the next touch brings them
  back. Android's back and volume keys do not hide them.

## Remapping and rumble [Xbox] [V] (2026-10-28, all three games)

Settings (docs/getting-started/settings.md): `[<game>.input] pad_<button>=<button>|none` and `rumble_p1` / `rumble_p2`
(`off`, `low`, `normal`, `strong`), read from `[input]` then the game's own section, which wins. The launcher writes them on
the game's settings page, Controller tab ([settings.md](../../getting-started/settings.md); the launcher's own docs).
- **Remapping** (`host/pad_map.cpp`, `RemapPad`; applied in `main.cpp`'s `ReadHostGamepad` to the **real pad's** state only,
  before it is merged with the keyboard's, so the Keyboard tab's keys keep their meaning and the Toy Box, which filters the
  merged state, sees the pad as the player holds it). Every button that is remapped is first taken out of the state, then
  each pressed one adds the button it now stands for: `rb=b` gives B for RB and no RB; `a=b b=a` is a swap; two buttons on
  one are one B; `none` removes a button; LT and RT count as pressed past 30 and a button that becomes a trigger pulls it to
  255; the sticks' axes are never remapped. The button names are `a b x y lb rb lt rt start back ls rs dpad_up dpad_down
  dpad_left dpad_right`. Physical rear paddles exposed by SDL (`right_paddle1`, `left_paddle1`, `right_paddle2`,
  `left_paddle2`) can send any of these actions through the same remap. A held assigned paddle also counts as
  controller activity in automatic input mode. Unit tests: `ArkeyanSettingsTest` (parse, precedence, bad values, every case above).
- **Rumble**: `XamInputSetState` stores the two motors per user; the main loop sends them to the user's SDL gamepad
  (`SDL_RumbleGamepad`, 1 s, sent again every 0.5 s while it runs, 0/0 stops it) after `ScaleRumble`: off 0, low 40 %,
  normal as asked, strong 160 % (capped at 65535). Player 1 is the first pad, Player 2 the second. The log says
  `[input] rumble player 1: the game asked 40000/20000, strong: 64000/32000` at each change. Whether the title ever asks is
  its own business (`ARKEYAN_INPUT_LOG=1` below shows what it reads, not what it sets).
- **The test**: [`tools/regress/pad_qol.sh`](../../../tools/regress/pad_qol.sh) `<ssa|giants|swapforce> <disc>` (about 1 min a
  game): a virtual Xbox 360 pad (`ARKEYAN_GLYPHS_SCRIPT` actions `btn:<name>` / `btnup:<name>` hold and release a button,
  `vibrate` / `vibrate0` make the title ask Player 1's pad to rumble, and the virtual pad's rumble callback logs what
  reached it) holds RB, LT and D-pad up while `ARKEYAN_INPUT_LOG=1` logs what the title reads
  (`[input] user 0: the title reads buttons 0x2000, triggers 0/0`). With `pad_rb=b`, `pad_lt=a`, `pad_dpad_up=rt` and
  `rumble_p1=strong` the title reads 0x2000, 0x1000 and trigger 255, never RB's 0x0200 nor 0x0001, and the pad rumbles
  64000/32000; with no map it reads 0x0200, trigger 255 and 0x0001 and 40000/20000. It runs in `tools/test_all.sh`.

## ARKEYAN_PRESS script (test aid)

`ARKEYAN_PRESS="start:6,a:9,lup:20:2.5"`: `<button>:<seconds since launch>[:<hold seconds>]`, 150 ms presses unless a hold is given.
Buttons: `start back a b x y up down left right` (d-pad); `lb rb` the shoulders, `lt rt` the triggers (full), `ls rs` the stick clicks, `lup ldown lleft lright` push the **left stick** all the way, `rup rdown rleft rright` the right one, `touch500x250` puts a finger at these thousandths of a 3DS's bottom screen. Each menu takes the first press it accepts, so a slow screen only shifts the step.
`ARKEYAN_PRESS_FILE=<file>` reads lines appended to a file while the game runs as presses made at once (`a`, `lup:2`, `2 start` for pad 2, `3 start` and `4 start` for pads 3 and 4): an
unattended run steered from outside by looking at the frames it writes ([`tools/regress/live_run.sh`](../../../tools/regress/live_run.sh)).
With it, the first controller is connected from the start [V] (2026-10-27): Swap Force's title ignored every press
when no pad existed before the file's first line (a pad that appears later is not taken by the title).
`ARKEYAN_PRESS2` is the same script for the second controller (user 1, Player 2): setting it makes that controller exist; `ARKEYAN_PRESS3` and `ARKEYAN_PRESS4` do the same for users 2 and 3.
**The menus belong to the first pad that presses a button at the title** [V] (2026-10-28, SSA): with `ARKEYAN_PRESS2="a:3"` and no press for pad 1, Player 2's
pad drove CHOOSE PLAY and Battle Mode, and pad 1's `down` and `a` did nothing; steer with `2 <button>` lines ([`tools/regress/ssa_arena.sh`](../../../tools/regress/ssa_arena.sh)).
Recipes: [testing.md](../../getting-started/testing.md).

## Glyphs (the button pictures the game shows) [Xbox] [Lux] [Alchemy]

`host/glyphs.cpp` replaces the game's Xbox 360 button pictures **by the XXH3 content hash of the texture's base level as
the renderer reads it** (tiled, big-endian), in `TextureFor`, with pictures it draws (signed-distance shapes, Bungee for
letters, never Sony/Nintendo/Microsoft artwork). **One style per pad family** (2026-10-28; every glyph of every style on
one picture: `ARKEYAN_GLYPHS_SHEET=<file.png>`, a test aid that writes it at start-up with the bindings in use):
- `xbox360`: the game's own pictures; where we add a picture the game lacks (Swap Force's Start), a silver round button
  with a play arrow (START) or a back arrow (BACK), as on the 360 pad;
- `xboxone` (default on Xbox): dark round buttons with coloured letters, Menu = three lines for START, View = two windows
  for BACK, LB RB LT RT, LS/RS;
- `playstation` (PS4 / PS5): cross/circle/square/triangle by position, OPTIONS for START, **the touchpad** for BACK (the
  runtime reads the touchpad's click as BACK too, besides Share / Create: `main.cpp`), L1 R1 L2 R2, L3/R3;
- `playstation3` (a PS3 pad; not a setting value): the same shapes, START and SELECT;
- `nintendo` (Switch): letters **by position** (the 360's A, the south button, is the Switch's B; B is A, X is Y, Y is X),
  + and -, L R ZL ZR, LS/RS;
- `keyboard`: keycaps of the bound keys (a stick shows its four keys, "WASD"), each key named with the letter the
  player's layout prints at the bound place (the bindings are scancodes: [settings.md](../../getting-started/settings.md)).

The **keys are the game's own**: the runtime reads `[input]` then the game's `[<game>.input]` (Arkeyan Launcher's per-game
copy, which wins), so each game's keycaps show its own bindings [V] (2026-10-28: `key_y=G` for Giants only, the Mash! coin
reads G in Giants and SSA's keycaps keep V; `key_a=G` for Giants: "Press G to begin"; `key_start=Tab` for Swap Force:
"PRESS TAB"). The log says `[glyphs] keycaps: a=... b=... x=... y=... start=... back=...` at start-up.

`auto` follows the last device used (a key press -> keyboard; a pad's family from `SDL_GetGamepadType`: PS4/PS5 ->
PlayStation, PS3 -> PlayStation 3, Switch Pro/Joy-Cons -> Nintendo, Xbox One/Series -> Xbox One, anything else Xbox 360).
The change shows on the next frame (each texture is checked once a frame). With the keyboard and the pad on one player
(Automatic), an input of the device not in use switches nothing until that device could take over (0.5 s after the
other let go): a pad mapped to keys no longer flips the pictures while the stick is held. Only a typing key counts
(letters to the keypad, the modifiers; `activedevice::KeyboardKey`): a handheld's system or extra buttons, which Android
sends as key presses (Back, Menu, a button SDL does not map), keep the pad's pictures. The log names each such key
(`[glyphs] key <n> (<name>, keyboard <id>) ignored`) and the key that selects the keycaps (`[glyphs] key <name>
(keyboard <id>)`).

**Keyboard-only glyphs** (`ArrowsLeftRight`, `ArrowsUpDown`, and `Controller` in the Classic look): pictures that suit
every pad as they are but not the keyboard; on a pad style the game's picture stays.

**Looks** (`glyphs::Look`, `game::Adapter::glyphLook`, 2026-12-06; launcher #238): the styles above are drawn in a look
chosen per game. **Classic** (every game but SSA): dark round buttons with the style's coloured mark, the `xbox360` style
left to the game. **Bold** (SSA): every picture is ours, in every style, `xbox360` included: a glossy face in the
button's colour (Xbox: A green, B red, X blue, Y yellow; PlayStation: the shape's colour, the shape in white; Nintendo:
the letter at that place, A red, B yellow, X blue, Y green; START, BACK, the shoulders and the sticks on slate) inside a
thick ink outline, a soft highlight, a chunky white mark; keycaps are cream with the key in ink. The Controls page's pad
is drawn for every style, with the style's buttons where the 360's were (`glyphs::draw::Drawn` says what is ours;
`ArkeyanGlyphDrawTest`). A whole texture's button is drawn in the box of the game's own picture (its pixels at least half
opaque, `glyphs::draw::Ink`, from the guest's base level), not across the whole texture, so it keeps the game's size on
every screen (SSA's marks, START pill and BACK pill fill different shares of their 128x128 textures); the pad, the
256x256 stick and the keyboard's arrows keep the whole texture. The Toy Box's hints draw the same pictures for a pad (`HintButton`, toybox/draw.cpp).

Each game lists its glyph textures in its adapter (`game::Adapter::glyphTextures`, `games/*/<id>/adapter.cpp`), in two kinds:
- **whole textures** (the texture is one button): drawn at the texture's size, with its mips;
- **atlas cells** (the texture is a font atlas and only some cells are buttons): the guest's base level is decoded (DXT1 or
  DXT5, `GuestBaseRgba` in `d3d/render.cpp`), each cell (its picture's bounding box, plus one pixel) is cleared and
  redrawn, the rest (the letters) is the game's. The result is an RGBA8 texture of the same size.
A texture stored upside down (`flipped`) is drawn upside down too. **Models** (`glyphs::Model`, 2026-11-02): a 3D prompt
whose button is letters of geometry on a textured card (Trap Team's RT): its cells are drawn over the game's pixels
(`over`), the letters' indexed draw (index count + XXH3 of its indices) is skipped, and the card's shaders get the
identity for the texture matrix they spin (a vertex constant), all only while a style other than the 360's is in use
(`HidesDraw`, `UvMatrix`, called by `d3d/render.cpp`; [glyphs.md](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/glyphs.md#the-world-prompts-2026-11-02)); `IssueDraw` calls `HidesDraw` first, before the `Prompt` pairing: it was dropped by mistake in 0.9.0 and the 360's "RT" showed over the keycap, [glyphs.md](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/glyphs.md#the-rt-card-showed-the-keycap-and-the-360s-letters-together-090-fixed-2026-11-06)).
**World prompts** (`glyphs::Prompt`, `game::Adapter::glyphPrompts`, 2026-11-05): the 3D prompts of the later Alchemy engine
(`models/UI/ButtonPrompt/XENON`, SuperChargers and Imaginators) are two meshes, a flat **face** (a disc, a pill) and the
button's **letters** of geometry on it, both coloured by a flat 4x4 map and a tint, so no texture holds the button. Each
prompt lists the face's indexed draw (index count and XXH3 of the indices as stored) and the letters', and a picture (a
`Texture` row with `plate`: the glyph at 4/5 of a dark opaque plate, drawn at the size the prompt gives). The order is the game's
and differs: SuperChargers draws the face, then its letters, in both passes of the RB prompt; Imaginators the same in its depth pass and the
letters first in its colour pass (measured: the first renderer that held only a face left a plain white pill there). So a draw whose
indices are a listed face or letters (`PromptPartOf`) is built with CPU copies of its streams and **held for one draw** (the held draw owns
copies of its streams, indices and constants, and is issued before any other draw, clear, resolve or the present); when the next draw is
the other part of a listed prompt (`PromptOf`: the face's and the letters' hashes name the prompt, so that A and Y, which share a face, are
told apart) the face is issued with the picture as sampler 0's texture instead of the map and its TEXCOORD0 rewritten from its
positions (`PlanarUv`: SNORM16 x y z and FLOAT16_2 pairs, the bounding box of the draw's indices covers the picture; `uAxis`, `vAxis` and the
flips orient it, `uScale` undoes the stretch the game's shader applies to u), and the letters are dropped; any other next draw issues the
held draw as the game drew it, first. A prompt's draws repeat in the depth pass and the colour pass; both are treated
alike. A face whose layout is not those formats stays the game's, with one
log line. The Xbox 360 style changes nothing. Unit test: `ArkeyanGlyphModelsTest`. Per game: SuperChargers
([art.md](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/art.md), "World prompts"), Imaginators
([art.md](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/art.md), "World prompts").

**Named mash models** (issue #94): `engines/alchemy/mash_prompts.h` supplies A/B/X/Y picture mappings for both later
Alchemy games. A `Prompt` can name an `archive` and `asset` instead of embedding mesh fingerprints.
At startup, `host/glyph_assets.cpp` resolves the installed model's two triangle lists from its IGZ memory handles;
`host/glyphs.cpp` retains only their counts and hashes for the existing draw pairing. Matching accepts archive path
separators and encoded asset names, with a filename boundary. Unsupported or ambiguous models retain the original
prompt and produce a startup diagnostic. This does no asset discovery or allocation during draws.
[V] Synthetic coverage in `ArkeyanGlyphModelsTest`: all four picture mappings, exact stored-byte matching, shared
faces, Xbox 360 bypass, malformed models and UV projection. [?] The actual mash assets and their orientation/stretch
still require a player check; see the Imaginators scene and capture instructions below its world-prompt table.

**SSA [Lux]**: every glyph is a whole texture (128x128 DXT5, the stick 256x256 DXT1) loaded from the `.str` packages
(`APKF` images) and drawn as a quad next to the text: `5CFC101A45FC493F` a_mark, `955A4B4B799FF8E9` b_mark,
`37ACF5999A3F9F99`/`16DB4319FA0899CB` x/y, `6B77FA0C8847038E`/`43493F9409303C0A` hud a/b (pause menu), `629C5B2704B8047E`
START pill, `E217909DBA45F2A0` right stick, and (2026-10-28, `uigameimage.str`) `B20E0561D39D1F43` back_mark (the BACK pill
of `&ICON(0,ICON_DETAILS)`, "Skylander Info") and `24D8176CD8936388` 360_rsmark ("RS" of `&ICON(0,ICON_RS)`, "Unjoin
Game"; drawn as the right-stick icon: the keyboard has no right-stick click, its keycap shows the camera keys) [?] (hashes
from the disc by the renderer's method, which gives back every other SSA hash; not seen in a run). Text buttons are the
markup `&ICON(0,ICON_<name>)` (ENTER A, UNDO B, HATK X, SP Y, RL arrow_rl, UD arrow_ud, RS 360_rsmark, DETAILS
back_mark): the CRC-32 of the name is a key of `text/global_alllang.lxb`, whose text is the image's name in
`uigameimage.str`; no icon exists for START, the shoulders or the left stick [V]. 360_rsmark was seen drawn as a keycap
(Player 2's "Unjoin Game", 2026-10-28 [V]); back_mark is a HUD hint not reached in a run [?]. The keyboard (2026-10-28):
- **the Controls page** (Options > Controls): its pad `360_controller` (`E27708D85EE5F3B7`, 256x256) is drawn as a plain
  pad shape with a keycap of the bound key where each button is (centres measured on the disc's texture), so the
  page's leader lines (`controller_360line`, another texture) point at keycaps [V] (shot); since the Bold look (2026-12-06)
  every pad style gets the same pad with its own buttons there [?] (not seen in a run yet);
- **the blue arrows** `arrow_rl` (`7BBEBB5A5444F7C2`, 64x32) and `arrow_ud` (`D6AA804FD58B90A5`, 32x32) are drawn as the
  left stick's keys (A D, W S) [V] (`arrow_ud drawn as keyboard` in a menu);
- **the two hints that name the stick** (no string says START or BACK by word; scan of every `text/<lang>/*.lxb`):
  level_008's boat (`A0DDCEC4`) and level_025's War Machine (`7A811D43`), in ten languages. `games/spyros-adventure/ssa/stick_text.cpp`
  hooks the text lookup (`Text_Lookup` `sub_82861060`, r5 the key) and its compile (`Text_Compile` `sub_82860FC8`, r3 the raw
  text): on the keyboard style the language's noun for the stick (a short word list, no game text) becomes
  `&ICON(0,ICON_RL)` (boat) or `&ICON(0,ICON_RL)&ICON(0,ICON_UD)` (aim), drawn as the keys. [?] the two scenes were not
  reached in a run (the hook runs on every text and the texts read right); "Move right stick" (`4AFF071A`) is used by
  nothing found. The disc also holds unused `ps3_*` and `pc_*_mark` textures.

**Giants [Alchemy] [V]** (2026-10-26, coin 2026-10-27): the buttons are **characters of the UI fonts**: each font atlas (DXT5, one level)
has, after the letters, A, X, Y, B, the four d-pad arrows (kept: they suit every device), LS, RS, and the START (play
arrow) and BACK (back arrow) pills. Atlases: `AD2E31ADEC576354` (512x512, the prompts' font: "New Game", "Back",
"Accept"), `462EB82E5F1D8851` (1024x1024, the large font); their cells are in `games/giants/giants/adapter.cpp`. Whole
textures: `F4C85169D542FC77`, a 64x64 DXT5 green A ("Press A to begin" on the title), stored upside down;
`E88F26B298A077B7`, a 64x64 DXT1 **gold Y coin** floating above a rock to smash (a world prompt in the tutorial: it only
shows when a Giant is on the portal; stored upside down too), drawn as the style's Y (the coin's gold is replaced by the
style's button); and (2026-10-28) the **large coins of the world prompts' model** (`ButtonIcons_HD_360`, driven by
`UI_Controller_Prompt.ai` in 79 levels), 128x128 DXT1, upside down: `6DE08CB96DD4DD23` the Y of the **"Mash!"** prompt
when a Giant lifts the rock (the Y the user still saw on the keyboard in 0.6.0) and `7FAE9AE5883D1AB9` its A [V]; and the
giant robot's RT keycap `179828095390F2C2` (86x85, [?] not seen). A third atlas, `1F11BD3F9CB5136B` (1024x1024), has **Wii** buttons (A, B, Z, C, the nunchuk, +, -):
loaded, never shown on the 360, left alone. Every inventory (what was searched, what stays): [art.md](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/art.md), "Button pictures".

**Swap Force [Alchemy] [SwapForce] [V]** (2026-10-27): the game draws every string into small textures it fills on the CPU
(the HUD's "Press (X) to Attack", the menus' "Select" / "Back"), so the GPU never samples a font atlas or a button. The
buttons come from **two `igImage2` named "button"** in the fonts (`fonts\proximanova-body.igz`, 256x83, and
`-info.igz`, 256x168; 32-bit ARGB, tiled, big-endian; A, B, X, Y, LB, RB, LT, RT, LS, RS side by side), which the CPU
renderer copies into each string. They are loaded into physical memory and stay there, so `glyphs::MemoryImage`
(adapter `glyphImages`, `host/glyphs.cpp`) **redraws them in place**: a thread looks for each image in the guest heaps
by the XXH3 of its first 4096 bytes (the pixels start on a 4 KB boundary; every 2 s until found, `[glyphs] <name> found
in guest memory at <address>`), keeps the game's bytes, and at each style change redraws the cells over them (the
Xbox 360 style puts the game's bytes back; `[glyphs] <name> (guest memory) drawn as <style>`). Strings the game
composes afterwards carry the new buttons, so a switch shows at the next prompt or menu, not on a string already on
screen. **Online** the thread does not run and the press-Start prompts keep their word (`[glyphs] online: the game's
own button pictures`): the game copies these pictures into its strings, guest memory both computers must hold alike,
so both players see the game's own Xbox 360 buttons ([netplay.md](../host/netplay.md), "Swap Force, SuperChargers and
Imaginators"). The shoulder buttons are drawn too (`Glyph::LeftBumper`.. `RightTrigger`: LB/RB/LT/RT, L1/R1/L2/R2, L/R/ZL/ZR,
or the bound keys on keycaps). The 3D prompts that float in the world (`models\ui\buttonprompt\xenon\a`, `b`, `x`,
`y`, `mash_*`, `b_hold`, `lt`, `rt`, `rs_*`) are **meshes** coloured by 4x4 colour maps (`ColorMap_Yellow_Y`...): the
letters are geometry, not a texture, and stay the 360's [V]. One real texture, `juicestandard_turbo_a_10` (128x128, a
green A of the Turbo race HUD, hash `0758AAD79A30A2C8`), is in `GlyphTextures` unseen in game [?]. **Words** (2026-10-28): every in-text button is a font character
of the font's alternate list (`ʘ` A, `^` B, `~` X, `` ` `` Y, `[ ]` LB RB, `< >` LT RT, `{ }` LS RS) drawn from those images,
except the title's "PRESS START" / "APPUYER SUR START" (font proximanova-info), and the font has no Start. Now **START is a
picture** in every style [V] (shots: ENTER keycap, OPTIONS, START, +, Menu, the 360's ▶; live on a device switch):
`engines/alchemy/prompt_text.cpp` (shared with SuperChargers and Imaginators since 2026-11-06) interns the text with its last word START replaced by U+0001 (`String_Intern`
`sub_823EC0D8`), and answers the font's character lookup (`Font_CharMetrics` `sub_82553E48`: binary search of the main list,
then the alternate one; nothing cached) for U+0001 in the info font with metrics of ours: a copy of the A's moved to an
empty part of the button image (x 199-245, y 0-55), where the adapter's added Start cell is drawn in every style (the
Xbox 360 style too, since the game has none). The log: `START shown as the Start button's picture`, `the info font's Start
character made at <address>`.
Inventory: [art.md](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/art.md), "Button pictures".

**Audit, Giants against Swap Force and Trap Team** (2026-10-31; "follows" = the style's picture or the bound keycap; [V] seen in a capture, [?] not seen on a screen):

| Where | Giants | Swap Force | Trap Team |
|---|---|---|---|
| Title ("Press A", "PRESS START") | follows [V] | START picture follows [V] | the title's A follows [V] |
| Menu hints ("Select" / "Back", "Accept" / "Back") | follows [V] | follows [V], and the rebound `key_a=G`, `key_b=H` [V] | follows [V], and the rebound G, H [V]; PS5 cross and circle after a pad switch [V] |
| In-text A X Y B | font cells [V] | font images [V] | atlas cells redrawn; a sentence of the tutorial not reached [?] |
| LB, RB | the game has none | images redrawn (keycaps of `key_lb`/`key_rb`) [?] | the game has none: no picture, no text |
| LT, RT | an RT keycap in the robot HUD [?] | images redrawn [?] | atlas cells redrawn [?]; the world RT [V] |
| Sticks, Start, Back in text | cells [?] | sticks: images [?]; Start: picture [V]; no Back | cells [?] |
| World prompts in a level | gold Y and A coins follow [V] | meshes, the letters are geometry: stay the 360's [V] | the RT card follows (a `Model`) [V]; mash flipbooks, LT, coins listed [?] |
| Controller diagrams (`controls_*.png`) | stay the 360's | stay the 360's | stay the 360's |
| Skip prompt on movies | not looked for [?] | not looked for [?] | none in the title and tutorial text |

Swap Force's and Trap Team's default keycaps are the runtime's own table (`g_keyActions`: A Space, B X, X C, Y V, Start Return,
Back Backspace, LB Q, RB E, LT 1, RT 3) and the launcher's table for both (`game_keys.cpp`, one table for the two games) is the
same. Trap Team's real button roles are not checked against it: the tutorial's text says `[` is "jump", `]` "Primary attack".

**Finding a new game's glyphs** (about 30 minutes): run the game with `ARKEYAN_TEXTURE_DUMP=1 ARKEYAN_TEXTURE_DUMP_LOG=1`
through the title and the menus. Each dumped file is logged with its guest hash: `[texpack] dumped <file>: guest hash
<hash>, WxH` (the dump's file name is a hash of the decoded pixels, not the one glyphs.cpp matches). Look at the small
textures and the font atlases (a contact sheet of the `.dds` files), note the button ones, and for an atlas measure
each button's bounding box from the alpha channel (connected components below the last row of letters). Check the
orientation on a shot: Giants' A is stored upside down.

**When the dump has no atlas** (Swap Force): the game composes its strings on the CPU. Look in the font files (`igBitmapFont`:
one `igImage2` for the letters and, here, one named "button"), decode them (tiled, big-endian), note each button's box,
find the image in guest memory (hash of its first 4096 bytes; a probe of 64 of its bytes over the heaps helped: the
physical heap is reached through `PhysicalToGuest`) and redraw it in place (`MemoryImage`). The hash of a texture found
in an archive is the XXH3 of its **storage** (a tiled 64x64 DXT5 is 16 KB, not 4 KB), as the renderer reads it.

**Tests**: `ARKEYAN_GLYPHS_SCRIPT` (test aid, [testing.md](../../getting-started/testing.md)) plugs virtual SDL gamepads
(`ps5`, `ps4`, `ps3`, `switch`, `xboxone`, `xbox360`) and sends key presses at given times, so `auto` switches through the
real event path. The log says `[glyphs] <style>` at each switch and `[glyphs] <texture> drawn as <style>` (the first
64 draws). `tools/test_all.sh` plugs a PS5 pad into its Giants run and checks those lines, into a Giants tutorial run that walks to the rock (`y_coin 64 drawn as playstation`), plugs a Switch,
an Xbox One, a PS3 and an Xbox 360 pad by the rock (`drawn as nintendo`, `xboxone`, `playstation3`), then sends a key press and lifts the
rock (`y_coin 128 drawn as keyboard`: the "Mash!" prompt) with Giants' own Y key (`keycaps: ... y=G`, a `[giants.input]`
binding the SSA run must not see: its `y=V`), and into its Swap Force run (`(guest memory) drawn as playstation`; the title's
`START shown as the Start button's picture`).
