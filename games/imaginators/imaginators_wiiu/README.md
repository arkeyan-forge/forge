# games/imaginators/imaginators_wiiu/: Skylanders Imaginators (Wii U)

> **Purpose:** what is in the Wii U edition's game folder and where the rest of its hooks are · **Status:** current (2026-12-28) · **Tags:** none

Status: [docs/status.md](docs/status.md). The console's side is in [docs/runtime/wiiu/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/README.md); the Xbox 360 edition is
[games/imaginators/imaginators/](../imaginators/README.md); how one set of hooks serves the game and its update:
[games/superchargers/superchargers_wiiu/](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers_wiiu/README.md#one-set-of-hooks-for-the-game-and-its-update).

| File | What |
|---|---|
| `game.txt` | the title, its product code and the two executables (the game, its update) Arkeyan-Builder accepts |
| `hooks.txt` | the game's symbols the host uses, functions and data |
| `nova_game.h` | what the shared hooks below ask of this game: its zones' names, whose achievements it shares |
| `adapter.cpp`, `portal_prompt.cpp`, `info.cpp` | the `game::Adapter` (`runtime/game.h`): the portal prompt, the menus, the commands |
| `glyphs.cpp` | the pictures of buttons in the game's two fonts |
| `toys.cpp` | a crystal made in the Toy Box is taken as signed |
| `portrait.cpp` | a creation's HUD portrait, kept as its picture in the collection |
| `chests.cpp` | the Imaginite chests the launcher adds |
| `nightmare.cpp` | `nightmare_from_start` |
| `physics_box.cpp`, `script_rate.cpp` | above 30 FPS: the boxes of fast bodies, the Sky Fortress wrecking ball |
| `art.json` | the pictures the launcher reads from the game's folder |
| `pipelines/baseline.zst` | the pipelines built at the first start ([pipeline_cache.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/pipeline_cache.md)) |

What this edition shares with the Xbox 360 one (the rules of the chests, the signature, the box, the ball, the portrait) is in headers of
`games/imaginators/imaginators/`, read by both.

## The engine's hooks, shared with SuperChargers
Both games are the same line of Alchemy on Wii U, with the same names: their hooks are in [`engines/alchemy/wiiu/`](https://github.com/arkeyan-forge/alchemy/tree/main/wiiu) and
`engines/alchemy/wiiu/nova/`, built into a game whose folder has a `nova_game.h`.

| File | What |
|---|---|
| `engine.{h,cpp}` | the engine's fields by name, its strings |
| `movies.cpp`, `level.cpp` | the top button ends a story movie; the level in play |
| `nova/zone.cpp` | the level's name for the Toy Box; `ARKEYAN_LEVEL=<map>`; the pipelines' loading wait |
| `nova/movies.cpp` | `skip_intro_movies` |
| `nova/language.cpp` | the text's language and the voices' |
| `nova/cheats.cpp` | gold, invincible, gates, the multiplier, revive ([cheats.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/cheats.md)) |
| `nova/achievements.cpp` | the awards the game completes, recorded as the Xbox 360's achievements |
| `nova/objects.{h,cpp}` | the magic moment and the menus, for the portal prompt |
| `nova/heap_guard.cpp` | a block of a heap that was made again is not freed twice |
| `nova/ultrawide.cpp`, `nova/edge_filter.cpp` | a window wider than 16:9; the game's edge filter at a higher resolution |
| `nova/menu_buttons.cpp` | the bottom button accepts in the menus |
| `nova/glyphs.cpp`, `nova/prompts.{h,cpp}` | the button pictures beside the fonts', the prompts that float in the levels |
