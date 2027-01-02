# The 100% save in Trap Team

> **Purpose:** how "Complete this save" finishes Trap Team's story in a save slot, where the slot keeps its progress, and how it was checked · **Status:** current (2026-12-25) · **Tags:** [TrapTeam] [Alchemy] [V]

Code: [`complete_save.cpp`](../complete_save.cpp), [`complete_save.h`](../complete_save.h) (the bits, checked by
`TTCompleteSaveTest`), [`script_objects.h`](../script_objects.h) (the script's objects in memory), the hooks in
[`addresses.h`](../addresses.h). What the player sees and the slot's mark:
[cheats.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/cheats.md#complete-this-save-the-100-save).

## Where the progress is [V]

No native code keeps Trap Team's progress: the global script does. `/character/init_setup.bld` ('Save Init - Define All
Save Params') defines each save param (a name, a field count, bits a field), and 'Save Init - Finalize Save Params and
Construct SaveGame' packs them one after the other into one bit stream: the slot's list of 32-bit numbers ('SaveGame',
250 of them) and the header's ('SaveGame_Header', shared by the four slots). A param's field is at its own 'bit index' +
field * 'num bits', bit 0 of the stream being bit 0 of the first number ('System - Save - Get Save Param',
'System - Save - Bit Field - Get/Set Bit Field'). The game writes those lists as they are: `Save_Slot_<n>` (and
`Save_Header`) replaced at each save, at each level's start and at Quit ('Portal - Player Interface - Init Level at
Location', 'System - Level Loading - Quit').

In play the params are members of the global structure 'console save params', each a structure whose 'bit index' and
'num bits' the game computed: the code reads them there, never a number of its own. A new game's values, read in play:
'level flags' at bit 3175 (20 bits for each of the 22 adventures), 'portalmaster - stars' at 4363 (180 bits),
'header - options flags' at 44 (8 bits) of the header; its 'option - difficulty' 1 sits at bit 2643 (number 82,
`0x00080000`), its 'portalmaster - rank' 1 at 4623.

What a chapter's end records ('Level - Load - Level End'):
- the adventure's 'level flags' field, bit 0 'completed' (the other 19: the three chests, the villain safe, the level up
  tokens, the gates, the objectives; 'System - Save - Get/Adjust Level Saved Flags');
- its Portal Master stars, 4 * the adventure's id onward: level clear, completion, collection, dare
  ('System - Save - Get Adventure Stars');
- after The Machine, the header's system flag 3, the story beaten, which offers Nightmare
  ([status.md](status.md#nightmare-2026-11-17-trapteam-v); 'Global - Game Completed Set Save Flags').

The adventures are 'level progression data'.'adventure data', the field of each its place there: the 18 chapters in
story order (Soda Springs to The Machine), then the four adventure packs. The Academy has three stages
(`Level_Hub_2014_01` to `_03`): the second follows Level_304_WaterWave's end, the third Level_326_SciFi's; both are read
from the chapters' 'complete', nothing else.

## What it does

The F3 menu's **Complete this save** (or `ARKEYAN_COMPLETE_SAVE=1` in a test run) is taken on the game thread, each frame
after the pads are read (`GAME_HOOK_CompleteSave_Frame`), once the level is the Academy (`level_hub_2014_*`). It reads
the slot's list whole, sets what a finished game leaves in it (`Fills` in [complete_save.h](../complete_save.h)), and
writes it back:
- every adventure's 'level flags' (completed, chests, villain safe, tokens, gates, story tablet hint, the dares),
  objectives and areas, the four adventure packs included;
- the 180 Portal Master stars: each adventure's level clear, completion, collection and dare stars (ids 4 * the
  adventure's id onward, 'System - Save - Get Adventure Stars'), the arenas' (100 to 129) and the Kaos Doom Challenges'
  (130 to 179); the 100 % of the slot screen is the story stars' share ('System - Save - Calculate Percent Complete');
- rank 40, the param's 'limit to val' (180 stars, 'System - Save - Portalmaster - Stars Required for Rank'), and each
  rank's reward earned, for the game to hand over;
- the collectibles: legendary treasures, story scrolls, soul gems ('upgrade tokens'), Skystones ('cards'), hats, level
  up tokens, baubles, fairy tokens, charms;
- every villain caught, trapped and its quest done ('collection - criminals', '- trapped', '- quests completed': the
  Wanted list; Kaos caught opens the dare stars, 'System - Save - Get 4th Star Available'), and the ally quests;
- the arenas: 4 completed on each track (UI_ArenaSelect draws the gold frame at 4); the Kaos Doom Challenges: progress
  10, the ten done (UI_HordeModeSelect: a challenge below the progress is done);
- in the header, shared by the four slots as the game keeps it: every toy collected, each variant included
  ('collection - toys': 16 subtype bits a Skylander, from its 'save offset'; '- items': 6 a magic item or location;
  '- swapper tops': 4 a swapper; '- traps': each element's sculpts, then their legendary twins). The Collection's
  Skylanders page (misc/UI_Collection_Champions) lists a figure as owned from these bits, and shows its soul gem only
  then; the Traps page (misc/ui_collection_traps) counts the sculpts of its own list. Both read only the bits of the
  figures they list, so a variant no figure has changes nothing.

A param is filled field by field up to its 'fields total'; an id no item uses changes nothing, since each screen reads
the bits of the items it lists. In the header it sets the story beaten flag; in play it marks every adventure
'complete' and the 18 chapters 'unlocked', as their ends do. The log: `[complete] the save is completed: 24 of 24
params filled, 18 chapters read back done, ...`. The game writes the slot at its next save: the next level, or Quit in
the pause menu. Closed before that, the slot is as it was.

Not done by it, on purpose: what belongs to the figures (the traps' villains, the adventure packs' and expansions'
unlocks, the Light and Dark toys: the Collection's figure editor), the elemental strength each element's count gives a
figure placed on the portal ('collection - toy element counts', written onto the figure), Legendary treasure equipped,
the money, the Academy's own variables ('village generic vars'), the ending, which is not played. Forge #611.

## The slot's achievements

The save manager opens a slot's content through `sub_825913D8` (`GAME_HOOK_SaveContent_Open`, XamContentCreateEx's
arguments): `Save_Slot_<n>` to read (open existing) or to write (create always, the folder replaced). The hook wraps
the call in a `completesave::SlotScope`: a load, a save, or a new game's save when no chapter of the list is done (the
mark goes). `Save_Header` is not a slot.

## Test switch

`ARKEYAN_COMPLETE_SAVE=1` asks at start; `=check` changes nothing and logs, once in the Academy,
`[complete] in the Academy, the save has <n> of 18 chapters done, <n> of 24 params complete, story beaten yes|no`,
after a line for each param not complete.

## Checked (2026-12-28, macOS, a dev build, offscreen)

1. A new game, `ARKEYAN_LEVEL=level_hub_2014_01 ARKEYAN_COMPLETE_SAVE=1` (A pressed every 4 s to leave the title): the
   Academy loads, `24 of 24 params filled,
   18 chapters read back done, 22 adventures marked in play, story beaten set`; the game saves `Save_Slot_1`, whose
   folder gets `arkeyan_completed.txt`.
2. That save continued, `ARKEYAN_COMPLETE_SAVE=check`: the game loads `level_hub_2014_03` (a new game's is `_01`),
   `18 of 18 chapters done, 24 of 24 params complete, story beaten yes`.

Not seen in these runs (offscreen): the screens themselves (the slot's 100 %, each level's stars, the Collection, the
Wanted list, the arenas and Doom Challenges).
