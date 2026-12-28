# The 100% save in the Alchemy games

> **Purpose:** how "Complete this save" completes a Giants save slot, story and finds, where the slot keeps them, how it reaches the file, how its achievements stay off, and how it was checked · **Status:** current (2026-12-25) · **Tags:** [Alchemy] [Giants]

Code: [`games/giants/complete_save.cpp`](../../../games/giants/complete_save.cpp),
[`games/giants/complete_save.h`](../../../games/giants/complete_save.h) (the bit order, the chapter's flag, the
layout check, the save opens; checked by `ArkeyanGiantsCompleteSaveTest`),
[`runtime/host/complete_save.h`](../../../runtime/host/complete_save.h) (the request and the slot's mark), addresses in
[`games/giants/addresses.h`](../../../games/giants/addresses.h). What the player sees:
[cheats.md](../../runtime/host/cheats.md#complete-this-save-the-100-save). Spyro's Adventure: [../lux/complete_save.md](../lux/complete_save.md).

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

## What it does [Giants]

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

## The slot's achievements

The game opens a save file through `GAME_HOOK_SaveContent_Open` (`sub_8226C800`), r4 a request: byte 2 of its word at
+0x20 is 1 to read, 2 to write; +0x24 points at its path (`\Save_Slot_<n>`, `\Save_Header`). A slot's open is wrapped in
a `completesave::SlotScope`: a load, a save, or a new game's save when the first chapter is not done in it (the mark
goes). The header is left out. A successful slot read is reported to RecompLauncher as a save loaded. A slot with the
pending note keeps its achievements off too.

## Test switch

`ARKEYAN_COMPLETE_SAVE=1`: asks at start, so the action runs in the first hub. `ARKEYAN_COMPLETE_SAVE=check`: changes
nothing; once in the hub, logs `[complete] in the hub, the save has <n> of 16 story chapters done`. Both are cleared
online.

## Checked (2026-12-25, macOS, offscreen, scratch saves)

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
