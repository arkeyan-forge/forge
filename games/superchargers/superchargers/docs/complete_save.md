# SuperChargers' 100% save

> **Purpose:** how "Complete this save" finishes SuperChargers' story, collectibles, races, emblems and Portal Master rank in a save slot through the game's own code, and how it was checked · **Status:** current (2026-12-29) · **Tags:** [Alchemy] [SuperChargers]

Code: [`games/superchargers/superchargers/complete_save.cpp`](../complete_save.cpp), addresses in
[`games/superchargers/superchargers/addresses.h`](../addresses.h), the current-zone override in
[`engines/alchemy/zone_request.cpp`](https://github.com/arkeyan-forge/alchemy/blob/main/zone_request.cpp). The request and the slot's mark:
[`runtime/host/complete_save.h`](https://github.com/arkeyan-forge/runtime/blob/main/host/complete_save.h). What the player sees:
[cheats.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/cheats.md#complete-this-save-the-100-save).

## What it does

The request (F3, or `ARKEYAN_COMPLETE_SAVE=1` in a test run) is taken in the Academy, on the game's main thread
(`GAME_HOOK_Pad_Update`, after 60 frames there), in one frame:

1. **The story.** Every zone with a progression index (the zone manager's list, 16 zones from `intro` to `final2`), in
   story order, is ended by the script native `completeLevel`'s body (`GAME_FUNC_Level_Complete`) with the current-zone
   lookup (`GAME_HOOK_Zone_Enter`) pointed at it by `alchemy::g_currentZoneOverride`. The game counts the completion,
   moves the save's progression on and, after the last zone, marks the story completed.
2. **The records.** Each zone's record gets 100 percent and Nightmare as its highest difficulty
   (`GAME_FUNC_Zone_SetSessionField`), and a star for each of its land, sea and sky objectives, or one for a quest zone
   (`GAME_FUNC_Zone_SetStars`).
3. **The quests.** The Story quest track (the quest system's first track, 29 quests, "Kaos' Crown" last) is moved to its
   last quest, which resolves every one before it (`GAME_FUNC_QuestTrack_SetProgress`), and that one is resolved too
   (`GAME_FUNC_Quest_Resolve`). Without this the Academy stays at the chapter the player reached.
4. **The collectibles.** Every tracker of kinds 1 to 0x24 is collected. Areas, winged sapphires, hats, legendary
   treasures, level items, soul gems, story scrolls, treasure chests, vehicle mods and blueprints, Skystones Smash cards
   and theater go through the game's own silent call (`GAME_FUNC_Collectible_Collect`, player 4, no notice). Toys,
   vehicles, magic items, expansions, toy packs and the items a figure brings are only marked
   (`GAME_FUNC_Tracker_SetCollected`), as the save's load does: a toy's collect loads its assets and crashes in the
   Academy.
5. **The races.** Each Racing Action Pack track (a zone with a boss pursuit goal, 12 of them) gets the record that meets
   each goal's last tier: single race and time trial on each difficulty, boss pursuit's third star. The value is the
   goal's own target, checked with its comparison (`GAME_FUNC_RaceGoal_Met`). Each cup, normal and mirror, is marked
   won on Hard (`CActionPacksSaveData`).
6. **The Portal Master.** The rank (game state number 26) is raised to the last, 75, with the stardust that rank needs
   (number 28, from the rank data's table: 29,600), before the emblems so that no rank-up plays. Each rank-up with no
   perk taken gets the first perk it offers (`GAME_FUNC_PortalMaster_ChoosePerk`, as the rank-up screen's choice); a
   unique perk already taken at another rank is passed over, as the screen does, so the ranks that offer ten take the
   first one left. Perks the player already took are kept. The rank, its stardust, the perks and the emblems' numbers
   are the profile's: the game keeps them in `SUPERCHARGERS_OPTIONS`, not in the slot.
7. **The emblems.** The six emblems that count a game state number (Skystones games won, enemies defeated, elemental
   gates, online races...) get it raised to their last tier's goal (`GAME_FUNC_GameState_SetInt`, under the game
   state's lock). Then every emblem redeems its tiers now met (`GAME_FUNC_Emblem_Redeem`), as at Eon. The log line
   says how many emblems reached their last tier.
8. **The save.** The slot's `credits_watched` is set, or the end credits play on its next load, and the game saves the
   slot in play (`GAME_FUNC_Save_Request`).

`GAME_HOOK_Content_Create` wraps each open of a slot package (`SUPERCHARGERS_<n>`) in a `SlotScope`: a read (flags
0x13) is a load, which also reports the load to the achievements; a write (0x12, the folder replaced) is a save, or a
new game's when the slot's story is not completed. The options package is left alone.

## How it was checked

On a new game's slot in the Academy, with `ARKEYAN_COMPLETE_SAVE=1`: 16 story zones completed, 29 story quests resolved,
1813 collectibles collected, 12 race tracks, no crash, the slot saved with `arkeyan_completed.txt`. All 16 emblems
reached and redeemed their last tier. The same slot loaded again: no end credits, the 16 emblems still redeemed, the
Story quests resolved, toys 463 of 463 and vehicles 51 of 51, and the Academy's post-game talk.

The same on a new slot with a profile already at rank 18 with 17 perks taken: rank 75, 57 perks taken (the first offered
at ranks 19 to 75; at 30, 45, 60 and 75 the second, the first being taken), 16 of 16 emblems. Loaded again: rank 75,
74 rank-ups with a perk, 16 emblems at their last tier.

The items a figure brings (`_acquisitionMethod` 1: the other Skylanders' soul gems, each vehicle's own mods, 20
Skystones cards, 2 theater items, the driver quests) are never written to a slot: the game marks them again from the
figures. So in a completed slot (the `arkeyan_completed.txt` mark) they are marked again each time the Academy is
entered, 60 frames in. Reloaded, the slot reads soul gems 151 of 153, mods 260, cards 108, theater 48: the two soul
gems left are Bowser's and Donkey Kong's, whose figures this edition does not take.

Untried: the Academy's screens that show the totals, a race or a level played after it, a new game over a completed
slot.
