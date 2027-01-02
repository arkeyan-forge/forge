# games/trap-team/trapteam_wiiu/: Skylanders Trap Team (Wii U)

> **Purpose:** what is in the Wii U edition's game folder and how its hooks work · **Status:** current (2026-12-31) · **Tags:** none

Status: [docs/status.md](docs/status.md). The console's side is in [docs/runtime/wiiu/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/README.md), what it shares with
the other Wii U games in `engines/alchemy/wiiu/`. The engine is that of [Spyro's Adventure's Wii U edition](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa_wiiu/README.md), a few years later; the
scripts are those of the Xbox 360 edition, [games/trap-team/trapteam/](../trapteam/README.md).

| File | What |
|---|---|
| `game.txt` | the title, the executable and its update's Arkeyan-Builder accepts |
| `hooks.txt` | the game's symbols the host uses, functions and data |
| `adapter.cpp`, `info.cpp` | the `game::Adapter` (`runtime/game.h`): the menus, the commands |
| `scripts.{h,cpp}` | what is on screen, from the scripts' variables: the portal's screens, the menus; the card of the action button |
| `macros.{h,cpp}` | the scripts' macros, by name, and their arguments |
| `zone.cpp` | the level's name for the Toy Box; `ARKEYAN_LEVEL=<level>` |
| `cheats.cpp` | gold, invincible, the multiplier ([cheats.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/cheats.md)) |
| `nightmare.cpp` | Nightmare offered from a new game |
| `awards.cpp` | the achievements: those of the Xbox 360 edition, by the same numbers |
| `language.cpp` | the language of the texts and the voices, one choice here |
| `menu_buttons.cpp` | the bottom button accepts in the menus |
| `glyphs.cpp` | the buttons of the device in use, in the font's two pages |
| `gamepad_alone.cpp` | "play on the GamePad alone": the window shows the GamePad's picture |
| `ultrawide.cpp` | a window wider than 16:9 shows more of the world, the interface centred, the movies in 16:9 |
| `edge_filter.cpp` | the game's edge filter at a higher resolution |
| `water.cpp` | the ripples of the water keep their speed above 30 FPS |
| `error_viewer.cpp` | the console's error screen, which never shows |
| `art.json` | the pictures, the music and the names the launcher reads from the game's folder |

## The game is its scripts
As in Spyro's Adventure: the menus, the portal's screens, the gold and the health are scripts of the disc, compiled to objects, and most hooks sit
where the engine runs them and go by the scripts' own names. `ScriptReference`'s copy is a variable being set (`PlacementReference`'s, one that holds
something to place), `OpDefineMacro::execute` a macro being called.

## The font's two pages
The letters are on a 565 page with a coverage in each channel: the letter in red, its outline in green, its shadow in blue. The buttons' pictures
have their coverage on the same page, 610 rows down, in red too, and their colours on a page of their own.
