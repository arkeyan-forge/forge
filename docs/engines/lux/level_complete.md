# Ending a level from a test run in the Lux games

> **Purpose:** how SSA ends a level, and the test-only switch that ends one the game's way so the coverage runs can play the story to its end · **Status:** current (2026-12-07) · **Tags:** [Lux] [SSA]

Code: [`engines/lux/level_complete.cpp`](../../../engines/lux/level_complete.cpp) (the hooks),
[`engines/lux/level_complete.h`](../../../engines/lux/level_complete.h) (which trigger fires and when, checked by
`ArkeyanLevelCompleteTest`), addresses in [`games/ssa/addresses.h`](../../../games/ssa/addresses.h). The coverage side:
`tools/regress/coverage_all.sh --finish` ([testing.md](../../getting-started/testing.md)). Class **[Lux]** structure,
**[SSA]** addresses.

## How a level ends [Lux] [SSA]

A level's end is a **`lux::LevelTrigger`** thing in its `mission.str` (static reading, 2026-12-05): its field load
(`sub_8220B5E0`, vtable slot 10) reads `nextLevel` (+68, a level's CRC-32), `levelComplete` (+72, a byte, 1 when
absent) and `mode` (+76) by their CRC-32 keys. Its firing (`sub_8220B7F0`, slot 6, `r3` the trigger, no other
argument) does what the hero reaching the end does: unless `mode` is 2 it records the level's completion in the save
data (`sub_8276D9E0`); then with `levelComplete` set it starts the results and the switch to `nextLevel`
(`sub_826D9850`), except in `Level_010b` (Kaos' arena), which switches directly (`sub_82808620`). The level manager
(`0x82CA3700`) holds the current level's CRC-32 at +12 and the one asked for at +16.

Each story level and adventure pack holds one trigger that completes it, to `Level_Hub` (`level_010`: to `Level_010b`;
`level_018` has a second one back into itself). The hub, the Heroic Challenges and the arenas have none; the hub's own
completing trigger leads nowhere (`nextLevel` 0). When a level's triggers load, the level manager already names that
level as both current and asked for (seen in runs, 2026-12-06).

## The switch (test runs only)

**`ARKEYAN_LEVEL_COMPLETE=<seconds>`**: that long after a level's first frame, once the game is not paused and the
hero's controls are free (no cinematic), the level's own trigger fires: completion in the save, the results, the next
level. A trigger counts for the level it was loaded for (the level asked for then, else the current one) and must lead
to another level (not 0); each visit of a level fires once. Online the switch is cleared, as `ARKEYAN_LEVEL` is.

Log: `[level] level trigger <address> loaded: to <next>, completes, level <current>, asked <requested>` at each load,
then `[level] level <level> complete: trigger <address> fired, to <next> (ARKEYAN_LEVEL_COMPLETE)`, or
`... is gone, level <level> not completed` when its memory no longer holds the trigger. Each change of what holds the
end back is logged too: `[level] level <level> end held: paused <0|1>, menu <0|1> (<word>), controls locked <0|1>
(<word>), lock count <n>`, then `... end free: ...`. A level that never ends shows there why (paused with menu 1 then 0
after the hero's health ran out: the "needs to rest" screen). Levels are CRC-32s
(`Level_027` is `2F2FA0CC`, `Level_Hub` `D1F4E59D`).

## The story as one chain (test runs only)

**`ARKEYAN_LEVEL_CHAIN=<hub>,<chapter>,...`** (level names, with `ARKEYAN_LEVEL_COMPLETE`): in the hub, the same delay
after its first frame and with the hero free, the chapter after the last one ended loads (the first when none has),
through the level manager's own switch (`sub_82808C60` returns the manager, `sub_82808620(manager, level, 1)`, the
call `Level_010b`'s trigger makes). After the last chapter the chain stops; the hub's chapter map is not used. Log:
`[level] story chain: the hub <crc>, <n> chapters`, then `[level] level <hub>: the story chain loads <level>
(ARKEYAN_LEVEL_CHAIN)`. Cleared online.

**The story order** [SSA] (static reading, 2026-12-07): the save's completion bits (`sub_8276B018`, one bit per index
of the 22-level table at `0x82AD5360`, the story's end at 22 bits) follow the levels' numbers, not the story. The
English text's string table lists the levels' keys in chapter order, each beside its chapter's title: `level_027`
(Chapter 1, Shattered Island, the level the frontend's mission starts), `021`, `018`, `026`, `014`, `037`, `006`,
`001`, `019`, `038`, `017`, `009`, `040`, `034`, `023`, `002`, `032`, `000`, `024`, `039`, `025`, `010` (Chapter 22,
Lair of Kaos), then the adventure packs `003`, `008`, `036`, `046` (Chapters 23 to 26). `coverage_run.py`'s `story`
route holds that list.

**Played through** (2026-12-07, macOS, dev build, 30 FPS, `coverage_run.py ssa <disc> <dir> story level_027`, one
save, a level-10 Gill Grunt): the 22 chapters ended in story order, then Kaos' arena, in 41 minutes; the hub's
mission went from `mission_stage2` to `mission_stage6` along the way (the save's story state), the story's movies
played (`sl_sc01` to `sl_sc21`), 0 `[guard]` lines. The ending is not reached: it is the arena's cinematic
(`Level_010b\Cinematics\Sc03_Ending`: `sl_sc30`, then `credit`), started by Kaos' defeat, and firing the arena's
trigger skips the fight; the arena leads back to the hub's `mission_stage6`.

## Not done yet

- The ending and credits after a chain: Kaos has to be defeated in `Level_010b` (the credits route plays both movies
  on their own).
- The Heroic Challenges end in their own way (no `LevelTrigger`).
- `level_021`'s end reproduces the billboard render's freed particle Action (`sub_829B71D0`,
  [ngl_renderer.md](ngl_renderer.md)) in a game built from a kit: 10 to 15 `[guard]` lines on the JQ Worker as the level
  unloads, 4 runs of 4 (2026-12-06); the dev build skips its draws and has none. Not caused by the switch (it happens
  at 15, 25 and 35 s): forge #367.
