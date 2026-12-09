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
argument) does what the hero reaching the end does: unless `mode` is 2 it records the level in the save data
(`sub_8276D9E0`): `mode` 0, the level's completion; `mode` 1, a Heroic Challenge won (`sub_8276D5A0`: the challenge's
index N in the list of challenges, `1 << N` set in each player's figure, then the "New Challenger" and "Can't stop me!"
achievements counted from those bits, `sub_82766450`); then with `levelComplete` set it starts the results and the switch to `nextLevel`
(`sub_826D9850`), except in `Level_010b` (Kaos' arena), which switches directly (`sub_82808620`). The level manager
(`0x82CA3700`) holds the current level's CRC-32 at +12 and the one asked for at +16.

Each story level and adventure pack holds one trigger that completes it, to `Level_Hub` (`level_010`: to `Level_010b`;
`level_018` has a second one back into itself). The hub and the arenas have none; the hub's own completing trigger
leads nowhere (`nextLevel` 0). A Heroic Challenge has two, to `FrontEnd` (`0D2A3A2A`), both back to the hub: won
(`mode` 1) and lost (`mode` 2). The level end fires the won one when the level has it, else the newest trigger. When a level's triggers load, the level manager already names that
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
(ARKEYAN_LEVEL_CHAIN)`. `ARKEYAN_LEVEL_CHAIN_WAIT=<seconds>` is the hub's wait instead of the delay, so a chained
level can last longer than the hub's wait (a Heroic Challenge's timer). Cleared online.

**The Heroic Challenges** [SSA] (2026-12-08): Bodi's script in the hub's mission (`RuinsBodiPrompt`) calls the native
`open_challenge_menu` (`sub_82246E78`); the menu's entry N (`sub_826BC5B8`, events `EventEnterC00` to `EventEnterC31`)
calls the same level switch with `Challenge_Level_0NN`'s CRC-32, then hands the challenge to the first player with a
figure (`sub_827DDD90`). The chain `Level_Hub,Challenge_Level_0NN` from a story save does the switch, so the hero
spawns with the challenge's HUD (timer, goal counter); `coverage_run.py`'s `challenge` route fires its won exit 5 s
in (2026-12-08: 150 s of play, its exit to the hub). The figure stores the challenges won (`heroicChallenges`, LE32 at 0x56 of its progress area, one bit per
challenge; `ArkeyanFigureTest <dump>` prints it); the route reports it.

**The 32 challenges played** (2026-12-08, macOS, a game built from a kit, `coverage_all.sh --games ssa --only
'^challenge_level_'` at 30 and at 60, each from a story save that run made with the story route): every challenge
loaded from the hub with Gill Grunt and its HUD (Chompy Chomp-Down: timer 2:10 to 0:38, "9 of 100"), played 150 s and
went back to the hub, at both rates. The random presses won 6 at 30 and 5 at 60 (`008`, `023`, `025`, `026`, `030`,
and `029` at 30): the figure's bit for challenge N is `1 << N`. The rows marked crash (6 at 30, 4 at 60) hold only
`[guard]` lines on the JQ Worker as the hub unloads, the billboard render's freed Action of #367 and four more render
call sites of the same kind; one hang at 60 was the Mac going to sleep (the same challenge passed again). 2026-12-09, the won exit (dev build, from the
same story save, each challenge alone): 32 of 32 won at 30 and at 60 (the figure's bit, "New Challenger"), 0
`[guard]` lines. With 40 s before the exit, `013`, `014` and `024` were lost first by the idle hero and the route's
presses, hence 5 s and no press before the exit.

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
- `level_021`'s end reproduces the billboard render's freed particle Action (`sub_829B71D0`,
  [ngl_renderer.md](ngl_renderer.md)) in a game built from a kit: 10 to 15 `[guard]` lines on the JQ Worker as the level
  unloads, 4 runs of 4 (2026-12-06); the dev build skips its draws and has none. Not caused by the switch (it happens
  at 15, 25 and 35 s): forge #367.
