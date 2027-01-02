# Skylanders Imaginators, Wii U edition (imaginators_wiiu)

> **Purpose:** which files the Wii U edition needs, how far the port is, what was not reached · **Status:** current (2026-12-28) · **Tags:** [Alchemy] [Imaginators] [V] [?]

## At a glance

- **Played on:** Windows. Scripted runs with an emulated portal, no player yet.
- **Known limits:** Every level opens; none was played from start to finish. macOS and Linux are untried.

## The files
| | |
|---|---|
| Game | the player's decrypted title `00050000101FB100` (Europe), a folder with `code/`, `content/` and `meta/`, or a `.wua` |
| Update | the decrypted title `0005000E101FB100`, version 16, optional: it adds two levels, `level_515` and `level_516` |
| Executable | `code/nova-cafe-fin.rpx`, one in each (SHA-256 of both in `game.txt`), with its symbols |
| Engine | Alchemy, SuperChargers' of the year before ([README](../README.md#the-engines-hooks-shared-with-superchargers)) |

Another region or a later update is known by its product code (`WUP-P-BL6`, then the region's letter) and tried: every hook goes by
name, and Arkeyan-Builder refuses an executable that lacks one ([loader.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/loader.md)). Only a
made-up one was tried: the European game under North America's product code [V].

## Game and update
Every hook exists in both executables. What the update moves is read from the engine's class tables, as in
[SuperChargers](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers_wiiu/README.md#one-set-of-hooks-for-the-game-and-its-update). The save quota of `meta.xml` is
37 MB, nine times SuperChargers' (`fs::SaveQuota`).

## What works
| What | Without the update | With the update |
|---|---|---|
| Installed by the kit's builder (Windows): the game starts | [V] | [V] |
| New game: the licence, the save slot, the difficulty, the opening scene, on foot in `level_508` | [V] | [V] |
| Two players: the second joins in a level with its own pad, both on foot | not tried | `level_503` [V] |
| Continue a save; the figure's owner id, the same at each start | not tried | [V] |
| The update added over the installed game: a save made without it goes on | | [V] |
| The Academy, the crystals: one made in the Toy Box taken as signed, a creation made with it, its portrait kept in the collection as the HUD shows it | not tried | [V] |
| Imaginite chests asked from the launcher: made by the game, in the pile, in the save | not tried | [V] |
| Achievements: recorded, shown in the F3 menu; "Open a Sensei Shrine" earned by the game in `ea_01` | not tried | [V] |
| 60 FPS (`[imaginators_wiiu.video] fps_limit=60`, 30 by default), scale 2 | the menus [V] | 54 to 60 FPS in every zone below [V] |
| Text and voice languages | not tried | French texts with Italian voices, up to `level_505` [V] |
| `skip_intro_movies=1` | [V] | [V] |
| `nightmare_from_start=1` | not tried | the padlock is gone from the difficulty menu [V] |
| A window wider than 16:9 | not tried | 21:9 in `level_505`: more of the world, the interface centred and in shape, its effects included; the dark veil behind a full page stays 16:9 [V] |
| Button pictures: the keyboard's in the two fonts | [V] | [V]; a PlayStation pad's in the texts and the menus [V] |
| Cheats | not tried | gold, x10, revive [V]; invincible (260 health throughout `level_510`'s fight) [V]; gates not reached |
| The edge filter ([`edge_smoothing`](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/settings.md#edge-smoothing)): off has 12 % more fine detail than the game's at scale 2 | not tried | [V] |
| HD textures (`--hd-textures 2x`): 18 240 doubled, 467 s with 5 jobs, 3.1 GB | not tried | played in the Academy: 280 of 468 textures replaced, 60 FPS [V] |
| The pipeline baseline | not tried | 2628 pipelines built in 1.8 s at the first start, none at draw time up to `level_508` [V] |

## The zones
`ARKEYAN_LEVEL=<zone>` from a save at the Academy, with the update, about 60 s in each, a different figure in each, 60 FPS,
scale 2 (2026-12-28): no crash, no hang, 54 to 60 FPS.

| Zone | Result |
|---|---|
| `hub_2016` | the Academy: Hugo's and Stealth Elf's talks, on foot, the Imaginite chests [V] |
| `overland_map` | the map between the levels: on foot [V] |
| `level_500` The Golden Arcade | on foot [V] |
| `level_501` Shellmont Shores | on foot, the first objective [V] |
| `level_502` Fizzland | on foot, Pop Fizz's talk [V] |
| `level_503` Sky Fortress | on foot [V]; the wrecking ball not reached |
| `level_504` Mushroom River | on foot [V] |
| `level_505` Abandoned Amusement Park | on foot, texts in French [V] |
| `level_506` Dragon Temple | on foot [V] |
| `level_507` Gryphon Park Observatory | on foot [V] |
| `level_508` Cradle of Creation | the first level: the opening scene, on foot, the first objective [V] |
| `level_509` Scholarville | on foot [V] |
| `level_510` The Lair of Kaos | the opening movie, a fight that takes the hero from 260 to 29 health [V] |
| `level_512` Enchanted Elven Forest | on foot [V] |
| `level_515`, `level_516` | the update's: Cynder's talk in the first, on foot in the second [V] |
| `level_crash` Thumpin' Wumpa Islands | Mags's talk, on foot [V] |
| `ea_01` to `ea_10` | the ten Sensei Realms (Tech, Fire, Earth, Life, Undead, Air, Magic, Light, Water, Dark): on foot [V] |
| `actionpacks/<track>/<track>` | the 12 race tracks (`apl`, `aps` and `apa`, 1 to 4): the picture up to the start line, 60 FPS [V]; the race itself starts from the racing menus, as on Xbox 360 |

## Not reached
- A level, a race or a boss played to its end; the racing menus; the wrecking ball itself (its script is read as on Xbox 360 [V]).
- Another region's files, which are not at hand.
- A real portal, a real pad, the sound by ear; macOS and Linux.
- The cheat gates on a real gate (the code is the Xbox 360 edition's).
- The console's online shop (Imaginite kits): it does not connect.
