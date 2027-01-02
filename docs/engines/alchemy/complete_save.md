# The 100% save in the Alchemy games

> **Purpose:** how "Complete this save" completes a Giants save slot (story and finds, where the slot keeps them, how it reaches the file) and a Swap Force one (story, modes, arenas, challenges, collectibles, in the game's own objects), how their achievements stay off, and how they were checked · **Status:** current (2026-12-28) · **Tags:** [Alchemy] [Giants] [SwapForce]

Code, Giants: [`games/giants/giants/complete_save.cpp`](https://github.com/arkeyan-forge/giants/blob/main/giants/complete_save.cpp),
[`games/giants/giants/complete_save.h`](https://github.com/arkeyan-forge/giants/blob/main/giants/complete_save.h) (the bit order, the chapter's flag, the
layout check, the save opens; checked by `ArkeyanGiantsCompleteSaveTest`), addresses in
[`games/giants/giants/addresses.h`](https://github.com/arkeyan-forge/giants/blob/main/giants/addresses.h). Swap Force:
[`engines/alchemy/complete_save.cpp`](https://github.com/arkeyan-forge/alchemy/blob/main/complete_save.cpp),
[`engines/alchemy/complete_save.h`](https://github.com/arkeyan-forge/alchemy/blob/main/complete_save.h) (what it completes, found by reflection
names; checked by `ArkeyanAlchemyCompleteSaveTest`),
[`engines/alchemy/complete_save_hooks.cpp`](https://github.com/arkeyan-forge/alchemy/blob/main/complete_save_hooks.cpp) (when, the slot's mark),
addresses in [`games/swap-force/swapforce/addresses.h`](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/addresses.h). Both:
[`runtime/host/complete_save.h`](https://github.com/arkeyan-forge/runtime/blob/main/host/complete_save.h) (the request and the slot's mark). What the
player sees: [cheats.md](../../runtime/host/cheats.md#complete-this-save-the-100-save). Spyro's Adventure:
[../lux/complete_save.md](../lux/complete_save.md).

## Where Giants keeps the story [Giants]

The disc's script (`SaveGame_Init.ai`) runs the save, no native code: the slot is a list of 32-bit words,
`Save_Slot_<n>.xsg` holds them (big-endian) and an FNV-1a hash of them in its last 4 bytes. Every field is a "save
param", a structure of the script's 'console save params' giving its first bit, its bits per field and its number of
fields; bit n is in word n / 32, counted from the word's low end. Read from the game, never written into the code:

| Save param | Holds | What the action writes |
|---|---|---|
| `level flags` | one field of 12 flags per adventure of 'adventure data' (20: the 16 chapters of 'story adventures', then the four adventure packs): completed, chests 1-4, the story scroll's hint, all areas found, target time, no life lost, enemies, all collection objectives | the first 11 flags of each story chapter: its three stars ('Save - Get Adventure Stars': completed, the four dares, the collection objectives) |
| `level flags - areas`, `level flags - objectives` | per adventure, 30 and 4 bits | every bit, for each story chapter |
| `collection - story tablets`, `collection - fairy tokens` | per adventure (the story scroll, the winged sapphire) | each story chapter's |
| `collection - legendary treasure`, `- cards` (Skystones), `- charms`, `- upgrade widgets`, `- movies` | one bit per find | every field |
| `collection - upgrade slots` | an Upgrade-o-Tron slot, 2 bits (3: collected and installed) | 3 each |
| `collection - hats` | a hat by its id ('HatsUI_Names') | every id with a name on the disc (`giants::HatGiven`: 7 ids have none) |
| `collection - upgrade tokens` (soul gems), `collection - accolades` | one bit per find (64 and 32 fields; the game reads those of its own lists: 16 soul gems) | every field |
| `collection - minions` | a Skylander (64; its Heroic Challenge opens with it) | every field |
| `collection - toys` | a figure on the Skylanders page: field = the character's `save offset` + its variant (`toy data`, `subtype mapping - ...`: normal 0, Series 2 1, Lightcore 2, Legendary 3, Lightcore Legendary 4, special edition 5) | the variants the game's lists name: every character of `character level loads` (its own toys too: the 2012 Legendaries, Dark Spyro) but the placeholder 999, `sky1 characters with repose` as Series 2, `display as lightcore` as Lightcore, the `normal` of each `subtype lookup - legendary` entry as special edition (100 figures); the page shows every variant field set, so a variant no figure has would show as a fake one |
| `heroic challenges purchased` | a Heroic Challenge bought in the store (10). The others open with the Skylander that brings each one, once in the slot's collection (or a first-game Skylander, or always open: the challenge screen's 'available challenges'); a challenge's completion is kept on each figure | every field |
| `arena progress` | an arena (3), 4 bits: one per challenge, 7 all done ('Accolade Check - Great Gladiator') | 7 each |
| `header - options flags` (the header) | the system flags; flag 3: the story is beaten (it offers Nightmare) | flag 3 |

The slot's percent is the game's own: at the save it counts the chapters' stars (100 % with three on each). A slot load
fills each adventure's `complete` and `unlocked` from the flags, and the hub's stage follows them
(`level_hub_2_stage_1` to `_4`).

## What it does in Giants [Giants]

The F3 menu's **Complete this save** (or `ARKEYAN_COMPLETE_SAVE=1` in a test run) is taken on the game's thread, each
frame after the pads are read (`GAME_HOOK_CompleteSave_Frame`), in any level (not the title) once no menu is open. A
chapter's end only adds its flags ('Save - Get/Adjust Level Saved Flags'), so asking inside a chapter, the first one
of a new game included, loses nothing. A heap scan (a few tens of ms) finds 'console save params', 'story adventures' and
'adventure data'; if the save params do not fit what is known (`giants::SaveLayoutKnown`, `giants::FieldFits`), it
changes nothing and says so. Otherwise it writes the table's values in the save the game holds, gives each chapter
`complete` and `unlocked` 1 as a load would, and logs `[complete] the save is completed: 16 of 16 story chapters done
with their three stars, 561 finds, the story's end set; the game writes it at its next save`.

**The game writes it at its next save**, the usual way (a backup of the slot first): a continued slot's hub makes no
save of its own, the next one comes when the player ends or enters a chapter ('Game - Init Minions in Level') or quits from the
pause menu. Starting a save from native code would mean building the script's 'Save - Slot Request' objects, which the
script creates for each save. Until that save, the slot's folder holds a pending note
(`completesave::MarkPending`, `arkeyan_complete_pending.txt`): if the window closes first, the slot is completed again
at its next load. The game reads a slot through `GAME_HOOK_SaveContent_Open` and closes it through
`GAME_HOOK_SaveContent_Close` (`sub_8226CC80`, the same request); at that close the file's words are in the script's
list and the script has not read them yet. The action writes them there (log: `... as the slot loads ...`), so the
game's own load gives every chapter done and the last hub stage, and the save it makes on arriving in the hub writes
the file. The slot's next save, or a new game in it, drops the note.

Not done by it: what each figure keeps (its Heroic Challenges done, its level: the Collection's figure editor), the
two Skylander counters (`collection count - toys`, the header's `header - slot minions collected`: the game counts
them when a new figure is collected, which no longer happens once every one is), the adventure packs (they follow the
toys owned); the ending is not played.

## The slot's achievements in Giants [Giants]

The game opens a save file through `GAME_HOOK_SaveContent_Open` (`sub_8226C800`), r4 a request: byte 2 of its word at
+0x20 is 1 to read, 2 to write; +0x24 points at its path (`\Save_Slot_<n>`, `\Save_Header`). A slot's open is wrapped in
a `completesave::SlotScope`: a load, a save, or a new game's save when the first chapter is not done in it (the mark
goes). The header is left out. A successful slot read is reported to RecompLauncher as a save loaded. A slot with the
pending note keeps its achievements off too.

## Test switch in Giants [Giants]

`ARKEYAN_COMPLETE_SAVE=1`: asks at start, so the action runs in the first hub. `ARKEYAN_COMPLETE_SAVE=check`: changes
nothing; once in the hub, logs `[complete] in the hub, the save has <n> of 16 story chapters done`. Both are cleared
online.

## Checked in Giants (2026-12-25, macOS, offscreen, scratch saves)

1. A new game sent to the hub (`ARKEYAN_LEVEL=level_hub_2_stage_1`), the action asked 60 s after the hub loaded: the
   game's next save (3 s later) has the 16 chapters and the header's flag 3, the slot's folder has the mark, four more
   saves keep it. Continued with no level switch: the game loads `level_hub_2_stage_4` by itself, `16 of 16`.
2. A slot played to the hub and saved; continued, completed in the hub, the game closed before any save: the folder
   has the pending note. Continued again with no level switch: `[complete] the save is completed as the slot loads`,
   the game loads `level_hub_2_stage_4`, its arrival save writes the file: 16 chapters with their 11 flags, every area
   and objective bit, 16 story scrolls and winged sapphires, 19 legendary treasures, 80 Skystones, 86 hats, 8 charms,
   16 widgets, 4 slots at 3, 11 movies, the 64 soul gem and 32 accolade fields, 10 Heroic Challenges bought, 64
   Skylanders and 100 figures, the 3 arenas at 7, header flag 3 and the slot's percent at 100 (the game's own count); the mark
   is there, the note gone. 0 `[guard]` lines, no fault.
3. A new game started in a slot with the note: its first save drops it (`ArkeyanCompleteSaveTest` too).

## What it does in Swap Force [SwapForce]

The F3 menu's **Complete this save** (or `ARKEYAN_COMPLETE_SAVE=1` in a test run) is taken in Story Mode (game mode 1)
at the slot load's end (`SaveSlot_Loaded`, `sub_829CF000`, once the save handlers loaded their parts), or at the game's
next save of the slot (`SaveSlot_Save`, `sub_829D3878`, on the main thread: it builds the save from the game's objects,
then starts the save task; the game saves at each zone's start, the hub's included), just before it reads them. Not
between a slot load's start and its end, when the game's objects still hold the slot before. Asked elsewhere, it waits.

It writes what the game's own records write, in the objects the slot's save reads:

- every story zone (a progression index of 0 or more, not a hub: the 18 chapters, tutorials and bosses included) and the
  two adventure packs (`adventurepacks/...`): its `CZoneInfoSave` gets the three stars of `_storyModeRecordStarsMask`
  (the chapter select's and the slot's star count: three per zone, `sub_829E46C8`), 100
  `_storyModeRecordPercentComplete`, `_storyModeHighestDifficulty` raised to Nightmare, as a zone's results screen
  records them (`sub_82BFF7B0`); the time attack record (`_raceModeRecordTime`, its stars and difficulty) at the zone's
  `_raceModeThreeStarTime` unless it is better, and the score mode record at `_scoreModeThreeStarScore`. A record time
  counts 1/8192 s (the zone card shows it scaled by 2^-13, `sub_82C06C98`; -1 or 0: no time), the star times are float
  seconds;
- every bonus mission (`heroicchallenges/...`): three `_scoreModeRecordStars`, the score raised to the zone's
  `_scoreModeThreeStarScore`, its highest difficulty;
- every Swap Zone (zone flag `_isTurboZone`, bit 5 of +0x38): the three stars of its story mask;
- every survival arena (`multiplayer/survival/...`): solo and team records at their three-star scores, three stars
  each, `_rivalSurvivalCompleted`. A new game's slot has records for 8 of the 20 arenas only (the others come with the
  next slot load), so a completed slot is topped up at each load: what is already full adds nothing;
- every challenge of player 1's accolade list (`CAccoladeSystem._accoladeLists[0]`, a `CAccoladeData._questType` of -1;
  the Portal Master's bottom row: compass, trophy, backpack and portal by `_accoladeGroup`): `_isComplete` set, active
  cleared, each goal's `_progress` at its `_numberOfCompletions`, every `_percentComplete` at 1. The game shows no popup
  and unlocks no achievement for them. The slot saves the goals' progress only and completes at load each accolade at
  target; a goal a record satisfies with its progress short of the target makes the game complete them all at once
  there, a popup each, out of memory. The Skylander quests (a `_questType` of 0 or more) are kept on each figure, not
  in the slot: left as they are;
- every collectible: each zone's own (`_collectibles._levelCollectibles`: treasure chests, areas, the zone's own
  finds), the tracker system's lists (hats, legendary treasures, soul gems, story scrolls, winged sapphires, maps,
  charms, areas, Swap Zones, arenas) and the toys, only in its `_collectiblesByType` (26 inline vectors of count,
  capacity, items: the 272 `CToyCollectibleTracker` Skylanders and the magic items and traps): `_collected` set. Not
  the 49 soul gems of Skylanders that have no ability in this game (an empty `_abilityName`): the slot does not save
  those;
- the Swap Force combinations (the Collection's grid): every bit of the tracker system's `_playedCombinationsBitMask`
  (256, a top and a bottom of 16 each). The toys and the combinations are in the global save (`SWAPFORCE_OPTIONS`,
  `CCollectibleTrackerSystemGlobalSaveData`: `_toysCollectedBitMask`, 305 bits, and the combinations), not in the
  slot: every slot's Collection shows them full, and the options save that `Nightmare_Unlock` starts writes them;
- the game object: the farthest zone (byte +805) and the hub to continue from (+812) moved to the story's end
  (`town\town_state13`, index 30);
- the Portal Master's stars (stat 18, 6 per rank) raised by the new stars once, to the top rank's at most (the max
  rank at `0x831330A4`): `Stats_Handle` `sub_82870E38`, `Stats_Get` `sub_8298D288`, `Stats_Set` `sub_829A28A0`,
  `Handle_Release` `sub_82430498`. The game's own adder (`sub_82A85948`) goes one star at a time with a rank-up screen
  per rank, out of memory for some 700 stars; and
  Nightmare unlocked as the story's end unlocks it (`Nightmare_Unlock`, `sub_82ABFEC8`, the script's
  `tryUnlockNightmareDifficultyLevel`: the slot's property, then an options save).

The zone, tracker and accolade systems are found among the save storage's handlers (storage `0x8320AC48`, its handler list at
+36, each handler's system at +12) by class name; every field by its reflection name. It logs `[complete] the save is
completed before the game saves: 18 of 18 story zones done (20 with the adventure packs), 20 bonus missions, 42 Swap
Zones, 20 arenas, 225 challenges, 754 collectibles found, 288 toys and 256 Swap Force combinations added to the
collection; 772 stars added, 474 in all; the game saves it` (or `as the slot loads`); a top-up that adds anything logs `[complete] the completed slot loads: ...`. The game saves the slot the usual way (a backup of the slot first).

Not done by it: the Skylander quests (per figure), the adventure packs' own unlock (their piece on the portal, as in
the normal game), the ending. A game started in a hub (`ARKEYAN_LEVEL`) and completed plays the story's ending and its
credits once, at the next load (the credits skip with Y); the slot then continues in the last hub.

## The slot's achievements in Swap Force [SwapForce]

The save tasks run on their own thread: `SaveSlot_Read` (`sub_829CAB30`, the slot load's worker) and `SaveSlot_Write`
(`sub_829CC4C0`, the slot save's) wrap the game's call in a `completesave::SlotScope`. Swap Force replaces the slot's
package at every save (`flags 0x12`, create always): the kernel writes the mark (`arkeyan_completed.txt`) into the new
folder when the old one had it, or when the slot was just completed. A save while the farthest zone is a tutorial (index
1 or less) is a new game's: the mark goes. The slot load's end tells the launcher a save was loaded.

## Test switch in Swap Force [SwapForce]

`ARKEYAN_COMPLETE_SAVE=1`: asks at start, so the action runs as the first slot loads or at a new game's first save.
`ARKEYAN_COMPLETE_SAVE=check`: changes nothing; at each slot load, logs `[complete] the slot loads with <n> of 18 story
zones done`. Both are cleared online. `ARKEYAN_LEVEL=town/town_state1` starts a new game in the first hub.

## Checked in Swap Force (2026-12-25 and 2026-12-27, macOS, offscreen, emulated portal)

1. A new game's slot saved in the second tutorial, continued with `ARKEYAN_COMPLETE_SAVE=1`: completed as the slot
   loads (the line above), the slot saved with its mark, no achievement unlocked.
2. That save continued with `ARKEYAN_COMPLETE_SAVE=check`: the slot menu shows 100% and Portal Master rank 10, the
   game continues in `town\town_state13`, `18 of 18 story zones done`; the trackers read back 358 of 358 zone
   collectibles and 380 of the tracker system's 446 (the 17 magic items and the 49 soul gems above left out).
3. A new game with `ARKEYAN_LEVEL=town/town_state1 ARKEYAN_COMPLETE_SAVE=1`: completed before the new slot's first
   save, the slot has its mark, the game plays on in the first hub.
4. A new game in the first hub completed, then loaded: no popup, no out of memory; after the ending, the Portal Master
   grid shows every category full (57, 126, 60, 57, 57, 120, 87, 53, 52, 94) and rank 80; a chapter's time attack card
   shows its three-star time as the record (05:30.00), three stars, Nightmare. The Collection shows hats 147/147, every
   Skylander (air 34/34) and "You've tried all of the 256 Swapabilities!".
5. A new game started over that slot with the full global collection: no popup, no out of memory, no achievement.
