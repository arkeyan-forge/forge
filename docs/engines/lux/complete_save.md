# The 100% save in the Lux games

> **Purpose:** how "Complete this save" finishes Spyro's Adventure's story in a save slot through the game's own code, how its achievements stay off, and how it was checked · **Status:** current (2026-12-16) · **Tags:** [Lux] [SSA]

Code: [`engines/lux/complete_save.cpp`](../../../engines/lux/complete_save.cpp),
[`engines/lux/complete_save.h`](../../../engines/lux/complete_save.h) (the levels, checked by `ArkeyanCompleteSaveTest`),
[`runtime/host/complete_save.h`](../../../runtime/host/complete_save.h) (the request and the slot's mark), addresses in
[`games/ssa/addresses.h`](../../../games/ssa/addresses.h). What the player sees: [cheats.md](../../runtime/host/cheats.md#complete-this-save-the-100-save).

## What it does [SSA]

The F3 menu's **Complete this save** (or `ARKEYAN_COMPLETE_SAVE=1` in a test run) is taken on the game's thread, each
frame after the UI read the pads (`games/ssa/menu_hook.cpp`), once the level manager's current level is `Level_Hub`
and the game is neither paused nor in a menu. Asked elsewhere, it waits for the hub. There it calls the level record a
level's end makes ([level_complete.md](level_complete.md): `lux::LevelTrigger`'s firing calls it unless its mode is 2)
for each story level, in story order: `Progress_Get` (`sub_827663A0`) gives the save's progress, `Progress_RecordLevel`
(`sub_8276D9E0`, r4 the level's CRC-32, r5 0: a level's end, not a Heroic Challenge's) records it: the level's
completion bit, the script variables of the story (`sub_8278E218`), the story's end for `Level_010b`, and a save asked
of the save manager (`sub_827FF188`). The levels: the 22 chapters, Kaos' arena (`Level_010b`), the four adventure
packs (Chapters 23 to 26). It then reads each level back through `StoryFlag_Get`, the question the chapter select, the
hub and Continue ask, and logs `[complete] the save is completed: 27 story levels recorded in the hub, 27 read back
done; the game saves it`. The game saves the slot a few frames later, the usual way (a backup of the slot first).

Not done by it: the collectibles (soul gems, treasure chests, legendary treasures, story scrolls, hats, each level's
stars); the Heroic Challenges are the figure's own (the Collection's figure editor); the ending and credits are not
played (the hub moves to its last stage, as after Kaos' arena).

## The slot's achievements

The save manager writes and reads a slot through `SaveSlot_Write` (`sub_828538E8`) and `SaveSlot_Read`
(`sub_828539F8`), r4 a request whose first word is the slot (0 to 3), each opening "Skylanders - Slot <n>". Both are
hooked to wrap the game's call in a `completesave::SlotScope`: the kernel takes the content folder it opens inside one
as the slot in play. SSA replaces the slot's folder at every save (`flags 0x12`, create always): the kernel writes the
mark (`arkeyan_completed.txt`) into the new folder when the old one had it, or when the slot was just completed. A save
made while the first chapter (`Level_027`) is not done is a new game's: the mark goes. While the slot in play has the
mark (or a completed slot waits for its save), the kernel keeps no achievement:
`[achievement] user 0: achievement 2 (Hello!! Skylander) not kept (a completed save)`.

## Test switch

`ARKEYAN_COMPLETE_SAVE=1`: asks at start, so the action runs in the first hub. `ARKEYAN_COMPLETE_SAVE=check`: changes
nothing; once in the hub, logs `[complete] in the hub, the save has <n> of 27 story levels done`. Both are cleared
online.

## Checked (2026-12-16, Windows, a kit built from the branch, offscreen)

1. A new game through the fast recipe ([testing.md](../../getting-started/testing.md)) with
   `ARKEYAN_NEXT_LEVEL=Level_Hub ARKEYAN_COMPLETE_SAVE=1`: the hub loads, the 27 levels are recorded and read back done,
   the slot is saved (`[saves] backup`, `create lux: "Skylanders - Slot 1" ... flags 0x12`), its folder has the mark,
   "Hello!! Skylander" is not kept. 0 `[guard]` lines.
2. That save continued (the same presses, `ARKEYAN_COMPLETE_SAVE=check`): the hub loads `mission_stage6.str` (the new
   game of step 3 loads the hub's `mission.str`), `27 of 27 story levels done`, two more saves keep the mark, the achievement is still not kept.
3. A new game without the switch: "Hello!! Skylander" unlocked, no mark.
