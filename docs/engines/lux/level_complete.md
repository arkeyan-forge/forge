# Ending a level from a test run in the Lux games

> **Purpose:** how SSA ends a level, and the test-only switch that ends one the game's way so the coverage runs can play the story to its end · **Status:** current (2026-12-05) · **Tags:** [Lux] [SSA]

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

## Not done yet

- The story as one chain (a level, the hub's chapter map, the next level, on one save): each level is still started
  alone with `ARKEYAN_NEXT_LEVEL`, then ended.
- The Heroic Challenges end in their own way (no `LevelTrigger`).
- `level_021`'s end reproduces the billboard render's freed particle Action (`sub_829B71D0`,
  [ngl_renderer.md](ngl_renderer.md)) in a game built from a kit: 10 to 15 `[guard]` lines on the JQ Worker as the level
  unloads, 4 runs of 4 (2026-12-06); the dev build skips its draws and has none. Not caused by the switch (it happens
  at 15, 25 and 35 s): forge #367.
