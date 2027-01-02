# games/spyros-adventure/ssa_wiiu/: Skylanders Spyro's Adventure (Wii U)

> **Purpose:** what is in the Wii U edition's game folder and how its hooks work · **Status:** current (2026-12-28) · **Tags:** none

Status: [docs/status.md](docs/status.md). The console's side is in [docs/runtime/wiiu/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/README.md), what it shares with
the other Wii U games in `engines/alchemy/wiiu/`. The Xbox 360 edition, [games/spyros-adventure/ssa/](../ssa/README.md), is another program on another engine.

| File | What |
|---|---|
| `game.txt` | the title and the executable Arkeyan-Builder accepts |
| `hooks.txt` | the game's symbols the host uses, functions and data |
| `adapter.cpp`, `portal_prompt.cpp`, `info.cpp` | the `game::Adapter` (`runtime/game.h`): the portal prompt, the menus, the commands |
| `scripts.{h,cpp}` | what is on screen, from the scripts' variables: the portal's screens, a figure's arrival, the menus |
| `macros.{h,cpp}` | the scripts' macros, by name, and their arguments |
| `zone.cpp` | the level's name for the Toy Box; `ARKEYAN_LEVEL=<level>` |
| `cheats.cpp` | gold, invincible, gates, revive, the multiplier ([cheats.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/cheats.md)) |
| `awards.cpp` | the achievements: the game's own 19 titles |
| `language.cpp` | the F3 menu's language: the texts' one |
| `languages.json` | what `Arkeyan-Builder --languages` needs to add a Wii disc's languages ([disc_languages.md](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/disc_languages.md)) |
| `menu_buttons.cpp` | the bottom button accepts in the menus |
| `glyphs.cpp` | the buttons of the device in use: in the font, on the title, over the levels' objects, on the controls page |
| `touch.cpp` | a click on the TV's picture is a touch on the GamePad's screen, in the menus |
| `gamepad_alone.cpp` | "play on the GamePad alone", asked before the saves: the window shows the GamePad's picture |
| `ultrawide.cpp` | a window wider than 16:9 shows more of the world, the interface centred |
| `edge_filter.cpp` | the game's edge filter at the resolution of the picture |
| `files.cpp` | an asynchronous read's answer waits for the call that asked for it |
| `art.json` | the pictures, the music and the names the launcher reads from the game's folder |

## The game is its scripts
The executable is the engine: the menus, the portal's screens, the gold, the health, the gates and the titles are scripts of the disc, compiled to
objects. So most hooks sit where the engine runs them, and go by the scripts' own names:

- **A variable is set** (`ScriptReference`'s copy): `scripts.cpp` keeps those that tell which screen is up.
- **A macro is called** (`OpDefineMacro::execute`): `macros.cpp` reads its arguments by name and tells `cheats.cpp` and `awards.cpp` before it runs.
  The call only starts the macro: what it answers is not there when the hook's original returns.
- **A pad button is read** (`buttonPressureData`): `menu_buttons.cpp`.

## Titles as achievements
The console has no achievements. The Xbox 360's are not used: this program does not know them, and no text of theirs is on the disc. The game has
19 titles of its own ("Captain", "Savior of Skyland"), which the script `Save - Accolade Check` checks when a new figure is placed and when a
level starts, and which the save keeps. Each is recorded as the achievement of its number plus one: when the game queues its message, or finds it in the save.
Their Japanese names come from the disc's texts, the English ones from the names of those texts (`awards` in `art.json`).
