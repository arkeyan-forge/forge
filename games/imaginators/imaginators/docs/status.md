# Skylanders Imaginators (imaginators)

> **Purpose:** which disc Imaginators needs, where the port stands, and where to start · **Status:** current (2026-11-29) · **Tags:** [Xbox] [XDK] [Alchemy] [Imaginators]

## At a glance

- **Played on:** macOS (the test suite, the owner); Windows (issue #47).
- **Known limits:** Linux not tried yet; a created character's HUD portrait fixed in 0.9.6 (#47).

(The source of the README's game table: `python3 -I tools/game_status.py` writes it from this section and `game.txt`.)

## Disc
| | |
|---|---|
| Release | 2016, Toys for Bob; Redump "Skylanders - Imaginators (Europe) (Fr,Nl)" (the only disc tried) |
| Title ID, media ID, version | `41560930`, `0133F901`, `0x00000004` [V] |
| `default.xex` SHA-256 | `1c6d7e05...` (full value in `game.txt` and `info.cpp`), 25739264 bytes |
| Engine | **Alchemy**, SuperChargers' line, XDK **2.0.21256** [V] ([research.md](research.md)) |

The disc stays outside git; everything derived from it is in `private/imaginators/`.

## Status (day 2, 2026-11-05)
A new game goes from the boot to the **first level, on foot with Eruptor**, without a fault (14-minute run); 30 fps at the default
limit ([boot.md](boot.md)).

| Step | Result |
|---|---|
| Codegen | one new instruction (`mulhd`); 440 function entries the analyzer missed, added to the config ([boot.md](boot.md) 2) |
| Shaders | 1190 of 1190 translate; no missing shader in the menus, the opening and the first level |
| Story | the movies, the title, the licence (Y), the difficulty, the opening and its cutscenes, the portal's figure, the first level |
| Figures | the emulated portal's Eruptor (`new:9`) is read and played |
| ARKEYAN_LEVEL | `ARKEYAN_LEVEL=<map>` enters `2016/<map>/<map>` instead of the first level (`hub_2016`: the hub) [V] |
| Test | `tools/regress/imaginators_hub.sh`: a new game to the hub, then a continue from its save: PASS (no fault, 30 fps, sound, saves) [V] |

## The finishing details (day 2, 2026-11-05)
Each checked in a run (`private/runs/`); [V] seen, [?] not checked.

| Detail | Result |
|---|---|
| Glyphs | the fonts' two button pictures redrawn for the device in use (SuperChargers' way; the body one is new, 128x250, with a Back): the pause menu's hints as PS5, Switch, keyboard and 360 [V] ([art.md](art.md), "Button pictures") |
| Portal prompt | **the Toy Box opens by itself** on Player 1 at "place your Skylander", Return seats the figure, the game takes it, the Toy Box closes (run `imgC1`) [V]; player 2 and the Dead state not run [?] ([toybox.md](toybox.md), "The portal prompt") |
| Text and voices | French or Dutch from the settings (`language`, `voice_language`); voices follow the text or take the other; the movies' voice track follows [V] ([boot.md](boot.md) 5) |
| Ultrawide | 21:9 (scene 1696x720, Hor+ 96.4 degrees) and 32:9 (scene 2048x576, 118.4 degrees) in the hub [V] ([ultrawide.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/ultrawide.md#imaginators-alchemy-imaginators-v-2026-11-05)) |
| Movies | the logos in `skip_intro_movies`; `fmv01` skipped with Y after a first press shows the game's prompt [V] ([boot.md](boot.md) 7) |
| Save task | Swap Force's race is not in this game's code: no hook [V] ([boot.md](boot.md) 6) |
| 60 FPS, scale 2 | the first level 59.6, the hub 58.4 before the Metal lossless compression (GPU-bound with the full-resolution scene; 60.0 with `original_resolution=1`); **now the hub and all 12 levels (`level_500`-`510`, `512`) hold 59.8-60.0, no drop to 30** (2026-11-05) [V] ([renderer_threads.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/renderer_threads.md)) |

## Nightmare (2026-11-05) [Imaginators] [V]
The difficulty menu (a new game's first empty slot, after the licence) has four portraits, Medium highlighted; the fourth,
**Cauchemar** (Nightmare), carries a padlock on a new save, its text saying to beat Kaos on another difficulty to unlock it.
- **The lock**: `sub_829BE430` reads the slot's property `nightmare_difficulty_unlocked` and answers whether it is 1: Swap Force's
  `sub_829CC788` instruction for instruction (the slot's data at +44, not +40); the only reader of the property (its writer,
  `sub_829C4350`, is the script's `unlockNightmareDifficultyLevel`). Its two callers are the menu's (`sub_8317D680`,
  `sub_8317D888`); it is asked when the menu opens.
- **`[imaginators] nightmare_from_start=1`**: the shared hook `engines/alchemy/nightmare.cpp` (`GAME_HOOK_NightmareUnlocked`, Swap
  Force's) answers 1 while the option is on; the save is not written.
- **Proof** [V]: `IMAGINATORS_ISO=<disc> tools/regress/nightmare_menu.sh imaginators` PASS (`private/regress/nightmare/imaginators/`):
  option off, the padlock and `the save says locked, the option is off: locked`; option on, no padlock, the text "Tu ne peux pas
  changer la difficulté dans ce mode. +50% de récompenses", A takes it and the first level opens (`level_508.pak`). In `test_all.sh`.

## Imaginite chests from the launcher (launcher #152, 2026-11-18) [Imaginators] [V]
The launcher's Chests page asks for chests of nine kinds (the in-game one, the five purchased tiers, the three Mystery Chest
tiers) for the save slot played last; the game adds them through its own award the next time that slot enters the Academy, and
saves them (`games/imaginators/imaginators/chests.cpp`; the files: [settings.md](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/settings.md), "chests.txt";
how: [research.md](research.md#the-chest-pile-launcher-152-2026-11-18-v)). At most 99 in the pile. `[chests]` lines in the log.
Proof: `tools/regress/imaginators_chests.sh` PASS (in `test_all.sh`'s Imaginators section).

## Coverage (2026-11-07) [Imaginators] [V]
`tools/regress/coverage_all.sh` runs the whole catalogue (313 entries: the 44 zones of `zoneinfos.pak` less the menu
background, and the 284 toy types of the accept list): the 10 story levels, the final battle, both adventure packs, the
Crash level, the 10 Sensei Realms, the hub, the overland map and the five `pu_*` zones each play 30 s with the hero from a
new game (`ARKEYAN_LEVEL`), no fault, no hang; every figure (Senseis, the 10 Creation Crystals blank, vehicles and traps too,
though no seat takes them) is read by the game. The 12 race tracks (`ARKEYAN_LEVEL` takes their full zone path) load and run
without a fault, but a race starts from the racing menus (not scripted), so they are not counted; the credits
(`credits.bk2`) follow the final battle won. Results: [STATUS.md](https://github.com/arkeyan-forge/forge/blob/main/docs/status/STATUS.md), what is left:
[COVERAGE.md](https://github.com/arkeyan-forge/forge/blob/main/docs/status/COVERAGE.md).

**Pipeline baseline** (2026-11-17): `pipelines/baseline.zst`, 1631 pipelines from the coverage run; draw-time builds
once a zone opens 245-315 -> 0-1 ([pipeline_cache.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/pipeline_cache.md#imaginators-alchemy-imaginators-v)).

## The mouse in the game's menus (2026-11-30) [V]
The pointer works in the game's own menus whatever the mouse switch says: the title, the save slots and the difficulty
(hover moves the focus, a click picks the item). The menus are Gui projects, as SuperChargers', read through the game's
class metadata: [input.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/xbox360/input.md), "Gui menus". The software licence is accepted with Y,
which has no mouse button. Test: `tools/regress/imaginators_menu_mouse.sh <disc>`. Not tried: the pause menu, the
Creation Crystal and Imaginite chest screens, the shops.

## Online (2026-11-29) [Imaginators] [V]
Two players, each on their own computer, play one Imaginators game through Arkeyan Launcher's Online tab (version
0.2.0). Its job queue has SuperChargers' wait (`engines/alchemy/job_wait.cpp`, the same fix), and its buttons are the
game's own Xbox 360 ones online. Two instances on one Mac kept every checkpoint equal from the title to the first level
(`2016/level_508`) while both played: [netplay.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/netplay.md), "Swap Force, SuperChargers and Imaginators". Not tried online yet: the Creation Crystals, the hub.

## The Sky Fortress wrecking ball at 60 FPS (#134, 2026-12-04, 2026-12-05) [Imaginators] [V]
Above 30 FPS the wrecking ball minigame (`level_503`, the crane's panel) moved its crane twice as fast and hit half as
hard, so the vultures were hard to knock off the ship (players' report: fine at 30). The minigame is two visual scripts
with steps tuned for 30 FPS. The crane's controller (`Level_503_CraneGame_Controller`) adds a fixed step to the crane's
position each frame the stick is held (its input listener's holding callback: `XVal` += stick Y x -12.5, `YVal` +=
stick X x 7.5, kept inside the crane's bounds); its update, once a frame, only places the crane, the ball's anchor and
the camera from them, and its thrust on the ball is a force the physics apply (the same at any rate, below). The ball's
detector (`Level_503_WreckingBallDetector`) takes the distance the ball moved since its last update as the hit's speed
(`Momentum` = 1.5 x (that distance x 0.5 + its horizontal distance to the ball entity's origin x 0.04)), the speed it
sends to the vulture it hits. Every other script update in the level runs on an interval of game time (a survey of
the update nodes during the minigame). `games/imaginators/imaginators/script_rate.cpp` (the functions and layouts in
`addresses.h`, the arithmetic in `script_rate.h`, shared with the Wii U edition): above 30 FPS the detector runs 30 times a second (game time), and the crane's step is scaled to the
frame's game time, every frame. The first fix (0.10.0b3) ran both scripts 30 times a second, the crane's listener on the wall clock: the speeds
were right, but at 60 the crane, the ball's anchor and the camera moved every second or third frame, and the ball shook
(launcher #262); its wall clock also differed between two computers online.

Measured on Windows (scripted runs to the minigame, the same presses; the ball's speed over 200 ms windows during 2 to 3
minutes of the same swings, the median of its 10 s stretches; a stretch of very high swings comes now and then, at any
rate):

| | 30 FPS | 60 FPS, no fix | 60 FPS, first fix | 60 FPS, now |
|---|---|---|---|---|
| The crane's speed (`XVal` per second, stick held) | 377 | 731 | 372 | 370-382 |
| The crane head's moves | 12.5 every 33 ms | 12.5 every 17 ms | 21 on average every 34 ms (up to 52, 63 ms apart) | 6.25 every 16.7 ms (at most 22 ms apart) |
| The detector's distance / the ball's speed | 0.034 s | 0.0167 s | 1/30 s | 0.0331-0.0336 s |
| The ball's speed, median / 90th percentile | 408 / 574 | 475 / 678 | | 413 / 598, 425 / 704 (two runs) |

At 60 a vulture put in the ball's path leaves the ship in one hit (3 of 3). With a limit of 120 on a machine that drew
58 frames a second, the crane's speed is 372 and the detector's distance 0.0332 s (a step scaled by the limit would have
been half as fast). Explosive crates break on contact whatever the rate (not through `Momentum`). Not checked [?]: Mac
and Linux, online.

## The Golden Arcade's Bounce ducks at 60 FPS (#407, 2026-12-08) [Imaginators] [V]
Above 30 FPS the two `Room_2_Duck_Bounce_*` targets of the Golden Arcade's shooting gallery (`level_500`, Room 2) could
not be broken (players' report: fine at 30). Each sits behind a wall and can only be hit by a shot passing just over it.
A shot registers on a target's trigger when their Havok boxes overlap, and each step Havok sweeps a moving body's box
over its motion for the step: at 60 the step is 1/60 s and the shot's box is half as long on the same path. At 30 the
breaking shot's box reached the trigger's top by one unit of the 16-bit box; at 60 the same shot's box stopped one unit
short. `games/imaginators/imaginators/physics_box.cpp` (the box builder in `addresses.h`): above 30 FPS the builder gets a copy of
the world's step data with a step of 1/30 s, so every moving body's box is the size it has at 30; positions and speeds
still use the real step. Measured on Windows (scripted runs, the slingshot aimed by the stick):

| | 30 FPS | 60 FPS, no fix | 60 FPS, now |
|---|---|---|---|
| The shot's box, x span (16-bit units) | 7-8 | 4-5 | 7.5-7.6 |
| The shot's move per step (units) | about 100 | 47-50 | 47-50 (unchanged) |
| `Bounce_Left` (aim 16.6, -21.0) | breaks (1 of 3 shots) | 0 of 48 | breaks on the first shot (2 runs) |
| `Bounce_Right` (aim -16.6, the aim stepped up 0.7 at a time) | breaks in the first pass | 0 in 4 passes | breaks in the first pass (2 runs: at -19.6, at -21.0) |

The other targets broke as before in the same sweeps (`Middle_Row_1` to `3`, both `Chompie`); the bottom row was out of
the sweeps' reach at both rates.
Not checked [?]: other levels' triggers and moving bodies above 30 FPS (their boxes are now as at 30), Mac and Linux,
online.

## Next
1. The hub test in `tools/test_all.sh`.
2. The hub at a locked 60 with the full-resolution scene (the GPU's cost, stream P); player 2's prompts; the parts' names in the
   creation editor ([toybox.md](toybox.md)).
