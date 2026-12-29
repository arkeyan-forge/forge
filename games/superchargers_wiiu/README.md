# games/superchargers_wiiu/: Skylanders SuperChargers (Wii U)

> **Purpose:** what is in the Wii U edition's game folder and how its hooks work · **Status:** current (2026-12-25) · **Tags:** none

Status: [docs/status.md](docs/status.md). The console's side is in [docs/runtime/wiiu/](../../docs/runtime/wiiu/README.md), what the Wii U games share
(the settings, the engine's fields by name) in `engines/alchemy/wiiu/`; the Xbox 360 edition is
[games/superchargers/](../superchargers/README.md).

| File | What |
|---|---|
| `game.txt` | the title and the two executables (the game, its update) Arkeyan-Builder accepts |
| `hooks.txt` | the game's symbols the host uses, functions and data |
| `adapter.cpp`, `portal_prompt.cpp`, `info.cpp` | the `game::Adapter` (`runtime/game.h`): the portal prompt, the menus, the commands |
| `zone.cpp` | the level's name for the Toy Box; `ARKEYAN_LEVEL=<map>` |
| `movies.cpp` | `skip_intro_movies` (the top button that ends a story movie: `engines/alchemy/wiiu/movies.cpp`) |
| `achievements.cpp` | the game's awards, recorded as achievements (`engines/alchemy/wiiu/awards.h`) |
| `language.cpp` | the text's language and the voices' |
| `cheats.cpp` | gold, invincible, gates ([cheats.md](../../docs/runtime/host/cheats.md)) |
| `owner.cpp` | the same owner id from one session to the next |
| `heap_guard.cpp` | a block of a heap that was made again is not freed twice |
| `ultrawide.cpp` | a window wider than 16:9 shows more of the world, the interface centred |
| `menu_buttons.cpp` | the bottom button accepts in the menus |
| `glyphs.cpp`, `prompts.cpp` | the buttons of the device in use: in the fonts and the books, on the prompts that float in the levels |
| `art.json` | the pictures the launcher reads from the game's folder |

## One set of hooks for the game and its update
The executable keeps its symbols, so a hook names its function: `WIIU_HOOK(<name>)`, with the name in `hooks.txt`
([guest.h](../../runtime/wiiu/guest.h)). No address is written here, the base game's and the update's differ.

The update also moves fields of some classes. The engine describes its own classes: for each field a global,
`k_<field>__Q2_<class>10MetaFields`, points at a meta field whose half word at +0x10 is the field's offset.
`alchemy::FieldOffset` reads it, once the engine has started.
Offsets written as constants (`ZoneInfoName`, the Bink movie's fields) are the same in both.
