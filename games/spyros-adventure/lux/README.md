# games/spyros-adventure/lux/: the Lux engine's hooks (Spyro's Adventure)

> **Purpose:** what code is in this folder and where its documentation is · **Status:** current (2026-10-26) · **Tags:** [Lux] [SSA]

Hooks that belong to the engine, not to the Xbox and not to one game (class **b**,
[docs/architecture/hooks.md](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/hooks.md)). Compiled into the runtime when `ARKEYAN_GAME=ssa`; the
addresses come from `games/spyros-adventure/ssa/addresses.h`.

| File | What |
|---|---|
| `patches.cpp` | `Ngl_SceneTraversal`, `Ngl_ListSubmit` (empty NGL lists), `Heap_Free` (a free that would corrupt the heap) |
| `movie.cpp` | `Movie_Update`: skipping movies (`ARKEYAN_SKIP_MOVIES`, `[video] skip_intro_movies`) |
| `light_tiles.cpp` | `LightTile_ClassifyJob`: which scene depth the light tile job reads; online, its depth, outputs and stack marked render-only (they differ between two GPUs) |
| `dialogue_skip.cpp` | `TextDialog_Update`, `Cinematic_Update`, `Cinematic_End`: B skips a spoken line the game keeps unskippable (`dialogue_skip.h`) |
| `level_complete.cpp` | `LevelTrigger_Load`: ends a level the game's way after a test run's play (`ARKEYAN_LEVEL_COMPLETE`, `level_complete.h`; the frame step from `games/spyros-adventure/ssa/menu_hook.cpp`) |
| `complete_save.cpp` | the F3 menu's "Complete this save": every story level recorded in the hub as its own end records it (`complete_save.h`); `SaveSlot_Write` / `SaveSlot_Read` mark the slot in play for its achievements (`runtime/host/complete_save.h`) |
| `ultrawide.cpp` | the 16:9 scene targets and the sun tile grid, widened for ultrawide (`consoles/xbox360/d3d/ultrawide.h`) |

Documentation: [docs/engines/lux/README.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/lux/README.md) (the engine, its pages, the gotchas).
