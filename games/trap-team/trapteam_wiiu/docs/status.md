# Skylanders Trap Team, Wii U edition (trapteam_wiiu)

> **Purpose:** which files the Wii U edition needs, how far the port is, what was not reached · **Status:** current (2026-12-31) · **Tags:** [Alchemy] [TrapTeam] [V] [?]

## At a glance

- **Played on:** Windows, in scripted runs with an emulated portal; no player yet.
- **Known limits:** the European edition alone. Every level opens; none was played by hand from start to finish.

## The files
| | |
|---|---|
| Game | the player's decrypted title `0005000010181F00` (Europe, product WUP-P-BK7P), a folder with `code/`, `content/` and `meta/`, or a `.wua` |
| Update | `0005000E10181F00`, version 16, optional: it has its own executable and saves |
| Executable | `code/tfbGame_cafe.rpx` of each (SHA-256 in `game.txt`), with their symbols |
| Engine | Alchemy, with Toys for Bob's scripts: that of [Spyro's Adventure's Wii U edition](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa_wiiu/README.md), later; the scripts of the [Xbox 360 edition](../../trapteam/README.md) |
| Texts and voices | English, French, German, Spanish, Italian, Dutch, Swedish, Norwegian, Danish, Finnish: one choice for both |

## What works
| What | Result |
|---|---|
| New game: the logos, the opening movie, the first figure, the tutorial, the save; the save read again at the next start | [V] |
| Traps: an element's trap in the emulated portal, its villain played and swapped back (Sheep Creep, already in its Life Trap) | [V]; a villain caught in play not tried |
| 60 FPS: the console draws 30; the launcher's option doubles it, and the water's ripples keep their speed | 60 in the menus and the levels at scale 2 [V] |
| `skip_intro_movies=1` | [V] |
| 21:9: more of the world, the interface centred, the movies in 16:9 | from the title to the first level [V] |
| Button pictures: in the texts, on the title, on the card over what can be used, on the pages that ask to press a button fast | the keyboard's, a PlayStation pad's [V] |
| No figure on the portal: the game's prompt opens the Toy Box, the figure chosen there is taken and the level goes on | [V] |
| A second player joins in a level, with a second pad: the prompt opens the Toy Box for that player, both play | [V] |
| The pause menu, opened and closed: the pointer is free there | the game's variable followed [V], the pointer not tried |
| Nightmare offered from a new game, with the game's own warning | [V] |
| Cheats | infinite gold and the multiplier (350 gold where the game gives 25 to 35) seen in play [V]; invincible in place, its effect not seen; no gates |
| The game's edge filter at the picture's resolution, and off with `edge_smoothing=off` | seen in a level [V] |
| Played on the GamePad alone (Settings, Display mode) | into the first level [V] |
| The portal's voice, by the emulated portal | its samples reach the host's sound [V], not judged by ear |
| The achievements of the Xbox 360 edition | in place, none won in a run |
| The game without its update | from the title to a new game [V] |
| [Texture packs](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/texture_packs.md): `--hd-textures`, 12541 textures, 4.8 GB | the first level: 243 of 447 replaced, 60 FPS [V] |
| Installed by the kit from the folder, its shaders translated | Windows [V] |

## The levels
`ARKEYAN_LEVEL=<level>` with another figure in each, at scale 2 (2026-12-31).

| Levels | Result |
|---|---|
| The 23 levels of the story and the expansions (`level_300` to `314`, `316` to `320`, `325` to `327`) | in play, 60 FPS, no crash [V] |
| The hub's three stages (`Level_Hub_2014_01` to `03`) | in play, 60 FPS [V] |
| The 14 challenges (`Challenge_Level_056` to `077`) | the introduction, then the challenge [V] |
| `Credits_Sky4` | [V] |
| The places of the arenas and the trials (`Horde_Level_*`) | they load, with nobody in them [V] |

## Not a fault
- An arena (`Arena_Challenge_*`) opened with `ARKEYAN_LEVEL` is empty, then stops the game: its ground and its physics are in an `Arena_Mesh_*` that only
  the arena menu loads, as on the [Xbox 360](../../trapteam/docs/status.md#arenas-in-the-tour-2026-10-31-v).
- The hub's sky is flat grey when `ARKEYAN_LEVEL` opens it: its lighting is a file of its own that only the way from a chapter loads, as on the
  [Xbox 360](../../trapteam/docs/010.md).
- "There are too many Skylanders" with two figures and one player: the game accepts a figure for each player who joined, as Spyro's Adventure does.

## Seen once, cause not found
- Black blocks of 64 pixels over half the picture for less than 4 s, when a test build went from the hub straight to `level_309_sewers`. The same level
  opened by itself, with the same figure and a picture a second, has none. A value that is not a number spread by the blur's smaller pictures? [?]

## Not reached
- An arena, from the hub's menu; the enemies of the `Horde_Level_*` places, which an arena or a trial sends.
- A level played by hand to its end; a villain caught in play, and what it says from the portal; invincible's effect; an achievement won.
- A real Traptanium Portal (its own speaker included), a real pad, the sound by ear; macOS; Linux on a real graphics card; online play.
- An edition other than the European one.
