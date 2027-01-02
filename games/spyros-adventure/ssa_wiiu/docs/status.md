# Skylanders Spyro's Adventure, Wii U edition (ssa_wiiu)

> **Purpose:** which files the Wii U edition needs, how far the port is, what was not reached · **Status:** current (2026-12-29) · **Tags:** [Alchemy] [SSA] [V] [?]

## At a glance

- **Played on:** Windows, and Linux up to a first level, in scripted runs with an emulated portal; no player yet.
- **Known limits:** in Japanese, the edition being sold in Japan alone; the player's Wii disc adds its languages. Every level opens; none was played by hand from start to finish.

## The files
| | |
|---|---|
| Game | the player's decrypted title `0005000010142D00` (Japan, product WUP-P-AS7J), a folder with `code/`, `content/` and `meta/`, or a `.wua` |
| Update | none exists |
| Executable | `code/tfbGame_cafe.rpx`, version 1.0 (SHA-256 in `game.txt`), with its symbols |
| Engine | Alchemy, with Toys for Bob's scripts: nothing in common with the Xbox 360 edition's program ([games/spyros-adventure/ssa/](../../ssa/README.md), the Lux engine) |
| Texts | `JAPANESE.pak` alone; others from the Wii disc ([disc_languages.md](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/disc_languages.md)) |

## What works
| What | Result |
|---|---|
| New game: the logos, the opening movie, the first figure, the tutorial, the save; the save read again at the next start | [V] |
| 60 FPS: the console's own rate (the game asks for every screen refresh) and the launcher's default; `fps_limit=30` for a slower computer | 60 in the menus and the levels at scale 2 [V] |
| `skip_intro_movies=1`; the top button ends a story movie | [V] |
| Two players: a second pad plugged in before or during a level, "join" with the bottom button, then the second figure | the tutorial, `Level_001_Castle` [V] |
| 21:9: more of the world, the interface centred, the movies in 16:9 | from the title to the first level [V]; the scene of a figure's arrival shows the edges of its backdrop, made for 16:9 |
| The edge filter at any scale | [V] |
| Button pictures: in the texts, on the title, over the levels' objects, on the controls page | the keyboard's, an Xbox pad's, a PlayStation pad's [V] |
| A click on the picture is a touch on the GamePad's screen, in the menus | from the title to a new game [V] |
| "Play on the GamePad alone", asked at the title: the window shows the GamePad's picture, 854x480 times the scale | from the title to the first level [V] |
| Cheats | infinite gold, the multiplier, invincible, revive, seen in play [V]; gates not tried |
| The game's 19 titles as achievements: the banner, the F3 page | "Captain" won in play [V] |
| The languages of the European Wii disc: French from the title to a new game, its opening movie; German into the first level | texts, accents, buttons, the voices and movies played as the disc has them [V] |
| [Texture packs](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/texture_packs.md): `--hd-textures`, 7027 textures, 5.5 GB | `Level_001_Castle`: 212 of 366 replaced, 60 FPS [V] |
| Installed by the kit from the `.wua`, its 4463 shaders translated | Windows [V]; Linux, from the folder: the title and `Level_001_Castle` on a software GPU [V] |

## The levels
`ARKEYAN_LEVEL=<level>` with another figure in each, at scale 2 (2026-12-28).

| Levels | Result |
|---|---|
| The 27 levels, the expansions' (`Level_032`, `036` to `046`) included, and the 6 stages of the hub | in play, 60 FPS, no crash [V] |
| `Credits`, `Minigame_Lockpuzzle`, `Minigame_Sheepsplosion` | [V] |
| The 32 heroic challenges (`Challenge_Level_000` to `031`) | in play, the clock running [V] |
| Battle mode, from the title's menu with two players: the 4 arenas a new game offers (`PvP_Level_003`, `004`, `006`, `007`) | the duel starts [V] |

An arena opened with `ARKEYAN_LEVEL` stays on its loading picture: it waits for the battle mode's menus.

## Not a fault
- "Too many Skylanders" with two figures and one player: the game accepts a figure for each player who joined. The second player joins first, once the level can
  be played; the message has no way to join.

## Not reached
- A level or a boss played by hand to its end; the 5 other arenas; the cheat gates.
- A real portal, a real pad, the sound by ear; macOS; Linux on a real graphics card.
- The console's brightness: the game's settings ask the television for a gamma of 0.8 (`GX2SetTVGamma`), which the host does not apply; no picture of the
  console was at hand to compare.
