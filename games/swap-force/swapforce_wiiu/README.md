# games/swap-force/swapforce_wiiu/: Skylanders SWAP Force (Wii U)

> **Purpose:** what is in the Wii U edition's game folder and how hooks work without symbols · **Status:** current (2026-12-31) · **Tags:** none

Status: [docs/status.md](docs/status.md). The console's side is in [docs/runtime/wiiu/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/README.md); the Xbox 360 edition is
[games/swap-force/swapforce/](../swapforce/README.md).

| File | What |
|---|---|
| `game.txt` | the title, its product code and the two executables (the game, its update) Arkeyan-Builder accepts |
| `hooks.txt` | the names the hooks use, then the address of each one in the two executables (below) |
| `nova_game.h` | what the shared hooks ask of this game: its zones' names, whose achievements it shares, its edge filter |
| `adapter.cpp`, `portal_prompt.cpp`, `info.cpp` | the `game::Adapter` (`runtime/game.h`): the portal prompt, the menus, the commands |
| `zone_load.cpp` | the zone about to load, `ARKEYAN_LEVEL=<area>/<map>`, the pipelines' loading wait |
| `language_screen.cpp` | the language screen of a European console, skipped |
| `menu_buttons.cpp` | the bottom button accepts in the menus, in the legend too |
| `glyphs.cpp` | the pictures of buttons in the game's two fonts |
| `revive.cpp`, `achievements.cpp` | the revive cheat, the awards: this engine has other functions for them than the later games |
| `nightmare.cpp` | `nightmare_from_start` |
| `cutscene_skip.cpp` | a cutscene seen for the first time can be skipped ([dialogue_skip.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/dialogue_skip.md)) |
| `frame_rate.cpp` | above 30 FPS: the pickup radius, the stuck fall, the heads that follow a target |
| `save_tasks.cpp` | a race of the game's own that could stop it at the save slots |
| `heap.cpp` | a heap this engine makes with its first pool |
| `art.json` | the pictures the launcher reads from the game's folder |
| `pipelines/baseline.zst` | the pipelines built at the first start ([pipeline_cache.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/pipeline_cache.md)) |

The rules shared with the Xbox 360 edition (the pickup radius, the look-at's gain) are in headers of `games/swap-force/swapforce/`, read by both.
The other hooks are the later games', in `engines/alchemy/wiiu/`, listed in
[games/imaginators/imaginators_wiiu/](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators_wiiu/README.md#the-engines-hooks-shared-with-superchargers).

## Hooks without symbols
SuperChargers' and Imaginators' executables keep their symbols; this game's have none. Its hooks keep the later games' names, and
`hooks.txt` gives the address of each in a section per executable, `[<its fingerprint>]` ([loader.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/loader.md)). So only
the two executables of `game.txt` can be played. A function the later games do not have carries a name of the same form.

This engine is a year older than SuperChargers': its interface classes are `CJuice...` where the later ones are `CGui...`, named as the
later ones in `hooks.txt`. A name with `?` in front is one this game does not have; the shared code asks before it uses it.
