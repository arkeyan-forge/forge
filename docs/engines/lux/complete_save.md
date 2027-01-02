# The 100% save in the Lux games

> **Purpose:** how "Complete this save" finishes Spyro's Adventure's story, stars and finds in a save slot through the game's own code, how its achievements stay off, and how it was checked · **Status:** current (2026-12-25) · **Tags:** [Lux] [SSA]

Code: [`games/spyros-adventure/lux/complete_save.cpp`](https://github.com/arkeyan-forge/spyros-adventure/blob/main/lux/complete_save.cpp),
[`games/spyros-adventure/lux/complete_save.h`](https://github.com/arkeyan-forge/spyros-adventure/blob/main/lux/complete_save.h) (the levels, checked by `ArkeyanCompleteSaveTest`),
[`runtime/host/complete_save.h`](https://github.com/arkeyan-forge/runtime/blob/main/host/complete_save.h) (the request and the slot's mark), addresses in
[`games/spyros-adventure/ssa/addresses.h`](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/addresses.h). What the player sees: [cheats.md](../../runtime/host/cheats.md#complete-this-save-the-100-save).

## What it does [SSA]

The F3 menu's **Complete this save** (or `ARKEYAN_COMPLETE_SAVE=1` in a test run) is taken on the game's thread, each
frame after the UI read the pads (`games/spyros-adventure/ssa/menu_hook.cpp`), once the level manager's current level is `Level_Hub`
and the game is neither paused nor in a menu. Asked elsewhere, it waits for the hub. There it calls the level record a
level's end makes ([level_complete.md](level_complete.md): `lux::LevelTrigger`'s firing calls it unless its mode is 2)
for each story level, in story order: `Progress_Get` (`sub_827663A0`) gives the save's progress, `Progress_RecordLevel`
(`sub_8276D9E0`, r4 the level's CRC-32, r5 0: a level's end, not a Heroic Challenge's) records it: the level's
completion bit, the script variables of the story (`sub_8278E218`), the story's end for `Level_010b`, and a save asked
of the save manager (`sub_827FF188`). The levels: the 22 chapters, Kaos' arena (`Level_010b`), the four adventure
packs (Chapters 23 to 26). It then reads each level back through `StoryFlag_Get`, the question the chapter select, the
hub and Continue ask, and logs `[complete] the save is completed: 27 story levels recorded in the hub, 27 read back
done; the game saves it`. The game saves the slot a few frames later, the usual way (a backup of the slot first).

Before the story, the finds ([below](#the-finds-and-the-stars)): each chapter's record at its three stars, the
tallies raised, the rewards given, the Collection's pages filled (32 soul gems, 26 legendary treasures, 26 story
scrolls, 19 accolades, 37 Skylanders), the 32 Heroic Challenges unlocked ([below](#heroic-challenges)); the log line
adds `26 level records completed (202 finds added), 26 levels read back with three stars, 32 Heroic Challenges unlocked,
32 soul gems, 26 legendary treasures, 26 story scrolls, 19 accolades, 37 Skylanders`.

Not done by it: the hats' wardrobe (below); a Heroic Challenge won is the figure's own (the Collection's figure
editor); the ending and credits are not played (the hub moves to its last stage, as after Kaos' arena).

## The finds and the stars

Each story level has a **record** (`Progress_FindRecord`, `sub_82764D68`: a property table named by the level's
CRC-32, a sorted tree keyed by the CRC-32 of a lowercase name, each value a type and an integer). The game builds it at
start from the disc's level table (`global\spyrocollection.lxb`) with the level's totals: `total treasure chest`,
`total legendary treasure`, `total champion upgrade medal` (the soul gem), `total hat`, `total story tablet` (the
scroll), `total butterfly`, `total enemy`, `total area`, `total mission`, `total time`. Play adds what was found under
the same names without `total`, plus `enemy killed`, `area found`, `best time`, a flag per mission and the dare's last
goal (`MissionDone`, `DareDone` in `complete_save.h`, names not known). Chapter Select's three stars are bits of
`Progress_LevelStats` (`sub_827650D0`, +108; `sub_82763990`): the story (`0x8`, every mission), the dare (`0x100`:
every enemy, every area, the time, the last goal) and the finds (`0x4000`: chests, legendary treasure, soul gem, hat,
scroll; butterflies do not count).

The action brings every found value to its total (`lux::CompleteRecord`, checked by `ArkeyanCompleteSaveTest`), adds
what it added to the progress's **tallies** (the table at progress+8, which also holds the story: chests, legendary
treasures, soul gems, hats, scrolls; the Portal Master rewards read them) and asks `Progress_Rewards` (`sub_8276B788`,
kinds 1 to 4) for what they earn, as a pickup does. A whole disc's tallies come to 78 chests, 26 legendary treasures, 32
soul gems, 41 hats (the 40 of the levels and the one a new game has), 26 scrolls: the thresholds `Progress_Rewards`
tests (10, 26, 32, 41).

**The soul gems.** A pickup also keeps its own item's name in the tallies (`sub_8276BDA8`); a soul gem's item is
`UPGRADE_Lv00` to `UPGRADE_Lv32` (no 28; `lux::SoulGems`), and a Skylander's soul gem upgrade is sold once the tallies
hold the item its definition names (`itemToUnlock`, the upgrade's +32; `sub_827492F0` asks `sub_82763FC0`). The counts
alone leave Persephone's soul gem upgrades locked: the action writes and commits the 32 items.

**The Collection.** Its pages ask the tallies for items too (`sub_82763FC0`): the legendary treasures `LEGEND_Lv<NN>`
(`sub_826A6A88`), the story scrolls `STORY_Lv<NN>` (`sub_826A58F0`), one of each per chapter, numbered as its level
(`lux::ChapterItems`), and the soul gems. The accolades (`sub_826A6008`) are keys named by their English title
(`lux::Accolades`): the game gives each through `sub_8276ABB0`, which counts them under `0xBBD0CA63` and gives Grand
Admiral at the 18th; the action writes them the same way, without the game's notice for each. The Skylanders page
(`sub_826BED08`) shows the Skylanders the progress has seen, the table at progress+24, keyed by the Skylander's internal
name (`lux::Skylanders`, value 1).

**What the slot keeps.** A property table written in memory is not saved: the slot (`SLOT.DAT`) is the save manager's
registry (its object +716: tables by name, then key and value), which `Property_Commit` (`sub_829561D8`) fills from a
table, every key but a level's totals with key 0. A level's record is committed when the level is played, so the action
commits each record and the tallies it wrote; without it the stars are gone at the next load.

**The slot's "% Complete"** (`SLOT.NFO`, a float; `sub_82764AE8`): the bits set in three 22-bit masks of the tallies,
one bit per chapter (`1D5C35EC` for the story, which the story's records set, and `ChapterStarMasks`), plus one for
Kaos beaten, of 67. The action sets the two other masks whole: the slot shows 100%.

Not done: the **hats' wardrobe**. A hat found is also kept by name (the CRC-32 of `hat_<name>`, the table at
progress+32), and the 40 level hats' names are in each level's own files, not loaded in the hub: the hat count and its
rewards are there, the hats themselves are not.

## Heroic Challenges

Bodi offers a Heroic Challenge (`sub_82765550`, for each of the 32) when its own Skylander is on the portal, or when the
challenge is **unlocked for good**: a list at progress+200 (first node +204, next +4; the challenge's index +8, its
level's CRC-32 +12, its Skylander +16, unlocked +65). A slot's load sets +65 from a mask of the tallies, `086E3AEA`, a
bit per index (`Progress_ReadChallenges`, `sub_827641D8`). The action sets every index's bit, commits the mask and asks
the game to read it again, so Bodi lists all 32 at once and after a load. A challenge won stays the figure's.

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
nothing; once in the hub, logs `[complete] in the hub, the save has <n> of 27 story levels done, <m> levels with three stars, <c> Heroic
Challenges unlocked, <g> soul gems, <t> legendary treasures, <s> story scrolls, <a> accolades, <k> Skylanders` (the stars as `Progress_LevelStats` gives them to Chapter Select, the challenges as their list holds
them). Both are cleared
online.

## Checked (2026-12-16, Windows, a kit built from the branch, offscreen)

1. A new game through the fast recipe ([testing.md](../../getting-started/testing.md)) with
   `ARKEYAN_NEXT_LEVEL=Level_Hub ARKEYAN_COMPLETE_SAVE=1`: the hub loads, the 27 levels are recorded and read back done,
   the slot is saved (`[saves] backup`, `create lux: "Skylanders - Slot 1" ... flags 0x12`), its folder has the mark,
   "Hello!! Skylander" is not kept. 0 `[guard]` lines.
2. That save continued (the same presses, `ARKEYAN_COMPLETE_SAVE=check`): the hub loads `mission_stage6.str` (the new
   game of step 3 loads the hub's `mission.str`), `27 of 27 story levels done`, two more saves keep the mark, the achievement is still not kept.
3. A new game without the switch: "Hello!! Skylander" unlocked, no mark.

## Checked: the finds (2026-12-25, macOS, offscreen)

1. The same new game with `ARKEYAN_NEXT_LEVEL=Level_Hub ARKEYAN_COMPLETE_SAVE=1`: `26 level records completed (202
   finds added), 26 levels read back with three stars`; the tallies at 78, 26, 32, 41, 26, and seven rewards set;
   `SLOT.NFO`'s percentage 100.0 (34.3 with the story alone). 0 `[guard]` lines.
2. That save continued with `ARKEYAN_COMPLETE_SAVE=check`: `27 of 27 story levels done, 26 levels with three stars`
   (without `Property_Commit`: 0, the tallies kept). Kaos' arena has no record of its own: Chapter 22's holds it.
3. The Heroic Challenges (2026-12-26), the same two runs: `32 Heroic Challenges unlocked` after the action and after
   the load (the mask `FFFFFFFF` in `SLOT.DAT`; 1 bit before, the placed Skylander's). 0 `[guard]` lines.
4. The soul gems (2026-12-26), the same two runs: `32 soul gems` after the action and after the load. 0 `[guard]`
   lines.
5. The Collection (2026-12-26), the same two runs: `26 legendary treasures, 26 story scrolls, 19 accolades, 37 Skylanders` after the
   action and after the load. 0 `[guard]` lines.
6. Not checked here: Bodi's list, Chapter Select, the Portal Master page and Persephone's soul gem upgrades seen on screen.
