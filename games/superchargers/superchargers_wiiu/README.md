# games/superchargers/superchargers_wiiu/: Skylanders SuperChargers (Wii U)

> **Purpose:** what is in the Wii U edition's game folder and how its hooks work · **Status:** current (2026-12-28) · **Tags:** none

Status: [docs/status.md](docs/status.md). The console's side is in [docs/runtime/wiiu/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/README.md), what the Wii U games share
(the settings, the engine's fields by name) in `engines/alchemy/wiiu/`; the Xbox 360 edition is
[games/superchargers/superchargers/](../superchargers/README.md).

| File | What |
|---|---|
| `game.txt` | the title, its product code and the two executables (the game, its update) Arkeyan-Builder accepts |
| `hooks.txt` | the game's symbols the host uses, functions and data |
| `nova_game.h` | what the shared hooks ask of this game |
| `adapter.cpp`, `portal_prompt.cpp`, `info.cpp` | the `game::Adapter` (`runtime/game.h`): the portal prompt, the menus, the commands |
| `owner.cpp` | the same owner id from one session to the next |
| `glyphs.cpp` | the pictures of buttons in the game's two fonts |
| `art.json` | the pictures the launcher reads from the game's folder |

The other hooks are the engine's, shared with Imaginators: `engines/alchemy/wiiu/`, listed in
[games/imaginators/imaginators_wiiu/](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators_wiiu/README.md#the-engines-hooks-shared-with-superchargers).

## One set of hooks for the game and its update
The executable keeps its symbols, so a hook names its function: `WIIU_HOOK(<name>)`, with the name in `hooks.txt`
([guest.h](https://github.com/arkeyan-forge/runtime-wiiu/blob/main/guest.h)). No address is written here, the base game's and the update's differ.

The update also moves fields of some classes. The engine describes its own classes: for each field a global,
`k_<field>__Q2_<class>10MetaFields`, points at a meta field whose half word at +0x10 is the field's offset.
`alchemy::FieldOffset` reads it, once the engine has started.
Offsets written as constants (`ZoneInfoName`, the Bink movie's fields) are the same in both.
