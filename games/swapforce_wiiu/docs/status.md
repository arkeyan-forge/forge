# Skylanders SWAP Force, Wii U edition (swapforce_wiiu)

> **Purpose:** which files the Wii U edition needs, how far the port is, what was not reached · **Status:** current (2026-12-31) · **Tags:** [Alchemy] [SwapForce] [V] [?]

## At a glance

- **Played on:** Windows. Scripted runs with an emulated portal, no player yet.
- **Known limits:** the first minutes of the story and the start of every zone were run by script; no level, arena or boss to its end. No real portal or pad, the sound not listened to.

## The files
| | |
|---|---|
| Game | the player's decrypted title `0005000010140400` (Europe), a folder with `code/`, `content/` and `meta/`, or a `.wua` |
| Update | the decrypted title `0005000E10140400`, optional |
| Executable | `code/nova-cafe-fin.rpx`, one in each (SHA-256 of both in `game.txt`), without symbols |
| Engine | Alchemy, the one SuperChargers' grew from ([README](../README.md#hooks-without-symbols)) |

The two executables have no names, so the hooks go by address and only these two can be played: another region or a later update
needs its own section in `hooks.txt` first. The disc has twelve text languages.

## Three traps of this edition
- **A heap made inside a block.** The engine makes a zone's heap in a block of a larger heap, at the block's own address. The guard against
  double frees (`engines/alchemy/live_blocks.h`) took the new heap for the end of that block and dropped its free: the pool ran out at
  the first change of zone. `ArkeyanLiveBlocksTest`.
- **The save slots.** A save task starts its thread, then clears the done flag: the Xbox 360 edition's race
  ([history.md](../../swapforce/docs/history.md)), fixed the same way in `save_tasks.cpp`. SuperChargers clears the flag first.
- **Shader files of four sections.** The first shader of such a file was missed (`waterripple.igz`): the water's ripples were not drawn
  (`tools/wiiu/latte_shaders.cpp`). `ArkeyanLatteShadersTest`.

## What works
| What | Without the update | With the update |
|---|---|---|
| Installed by the kit's builder (Windows): the game starts | not tried | [V] |
| New game: the save slot, the difficulty, the opening scene, on foot, a fight in `tutorial_a` | [V] | [V] |
| Continue a save | not tried | [V] |
| A Swap Force pair of two different toys, both halves on the portal | [V] | [V] |
| 60 FPS (`[swapforce_wiiu.video] fps_limit=60`, 30 by default), scale 2 | 60 in the tutorial at scale 1 [V] | 58 to 60 in the zones below at scale 2 [V] |
| Text languages | French [V] | English, French; French texts with German voices chosen, the voices not listened to [V] |
| `skip_intro_movies=1`; a cutscene seen for the first time can be skipped | [V] | [V] |
| `nightmare_from_start=1` | not tried | the padlock is gone, a new game starts in Nightmare [V] |
| A window wider than 16:9 | not tried | 21:9: more of the world, the HUD and the menus centred and in shape; a menu's page stays 16:9 with the scene at its sides [V] |
| Button pictures in the texts and the menus | a PlayStation pad's [V] | the keyboard's, an Xbox pad's [V] |
| Cheats | not tried | gold (65000), invincible (290 health through the first fight, 245 without it) [V]; revive: a Skylander out of health put back on the portal returns with 290 health [V] |
| Two players | not tried | the second player joins, the game's prompt opens the Toy Box on that player's place, both on foot with their HUD [V] |
| HD textures (`--hd-textures 2x`): 7 455 doubled, 717 s with 3 jobs, 2.8 GB | not tried | loaded, 60 FPS at scale 2 in the tutorial [V] |
| The pipeline baseline | not tried | installed by the kit: 0 pipelines built while drawing up to the first fight, 220 with an empty list [V] |

## The zones
`ARKEYAN_LEVEL=<area>/<map>` from a save, with the update, about 12 s in each, a different figure or pair in each, 60 FPS, scale 2
(2026-12-31): 130 zones start and draw the right picture, none faults [V]:
- the 17 other maps of the story's levels (`wildwoods`, `barrens`, `frostguard`, `outlands`, `verdant`, `tutorial_b`, the final boss) and the 2 adventure packs;
- the 13 states of Woodburrow (`town/town_state1` to `13`, the last one the credits), up to a figure's arrival;
- the 20 heroic challenges, up to the page that gives the goal;
- the 42 Swap Zones, on foot at the entrance of the game itself; their `_staging` maps are pieces of them and were left out;
- the 30 arenas, up to the page that asks which Skylander fights; `ARKEYAN_LEVEL` gives a survival arena Solo Survival's mode, without which it faults;
- `lockpick_minigame` (2) and `townarchetypes` (4), the developers' own test maps.

`townarchetypes/town_statics` faults: a piece of other zones without an archive of its own, left out of the Xbox 360 edition's tour too.

The survival arena `survival_barrens` (Sand-Pit-Fall) was also played for 30 s of its first stage: the waves come, the fight and the score are drawn, 60 FPS [V].

## Not reached
- A level, an arena or a boss played to its end; the lock puzzles from a door; Battle Arena and Ring Out with two players.
- Another region's files, which are not at hand.
- A real portal, a real pad, the sound by ear; macOS and Linux.
- Achievements: recorded by the game's own calls, none earned in these runs [?].
- The console's online shop: it does not connect.
- The copies of real toys (`[portal] keep_real_copies`): the Wii U editions do not make them.
