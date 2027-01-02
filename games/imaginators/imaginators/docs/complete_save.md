# The 100% save in Imaginators

> **Purpose:** how "Complete this save" completes an Imaginators save slot through the game's own code, what it leaves out, and how it was checked · **Status:** current (2026-12-29) · **Tags:** [Imaginators] [Alchemy]

Code: [`games/imaginators/imaginators/complete_save.cpp`](../complete_save.cpp), [`games/imaginators/imaginators/complete_save.h`](../complete_save.h)
(the story's variables and the tracker types, checked by `IMGCompleteSaveTest`), addresses in
[`games/imaginators/imaginators/addresses.h`](../addresses.h) (`Complete_*`, `game::complete`). The request and the slot's mark:
[cheats.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/cheats.md#complete-this-save-the-100-save). Spyro's Adventure's:
[complete_save.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/lux/complete_save.md).

## What it does

The F3 menu's **Complete this save** (or `ARKEYAN_COMPLETE_SAVE=1` in a test run) is taken the next time the slot in
play enters the Academy (`2016/hub_2016/hub_2016`, from the zone entry hook in `chests.cpp`, on the game thread). There,
in this order, each through the game's own call:

1. **Stars**: each zone that is a level (the zone system's list, type not 3) gets its three stars, as a level's end
   gives them (`sub_82E0E958`, difficulty -1: the one played).
2. **Collectibles**: the collectible tracker system's collect (`sub_82A14D28`, player 0, no popup) for every tracker
   of the types in `complete_save.h`: butterflies, hats, legendary treasures, each level's own collectibles, soul
   gems, story scrolls, treasure chests, creation parts, creation part sets, legendary frames, and the Collection's
   Skylanders, race packs, expansions, Skystones cards and crystals. The collect gives each one's reward and skips
   those the game refuses (most soul gems: 41 of 194 are taken in a new game).
3. **Creation classes**: each of the 16 made (`sub_829E0758`), as a creation's first build of that class.
4. **Races**: every race (a zone of kind 1, 12 of them) at each of its three difficulties gets a best time of 3:00
   and a second record of 1:00 through the setters a race's end calls (`sub_82E074E0`, `sub_82E07640`). A time
   already set is kept. These are the only values made up: the races' emblem needs a time in every race.
5. **Emblems**: each emblem's goal reached, then claimed. A game-variables emblem has its variables raised to its last
   tier's value (`sub_82A1AB00`, `sub_82A1AC68`); a game-state emblem has its counter raised to its last tier's target
   (`sub_829F8EE8`, mode 3). Then the emblem's claim (`sub_82F17740`, the emblems screen's) gives every reached tier
   and its reward. The collectible, three-star, creation classes' and races' emblems are reached by steps 1 to 4.
6. **Story**: the story's game variables, found by their name's hash, raised to the end values the overland map's
   script sets for a finished story (every chapter's and side level's `Level_State_*` 3, `Map_Progression` 500,
   `Final_Boss_Battle_State` 3, `Parts_Collected` 10, `SenseiGateOpened` 1; `Map_Locations` 15 only with
   `Map_Progression`'s raise). A
   variable is never lowered. The slot's header record gets "story completed" and "credits watched", as the last
   chapter's end and the credits set them.
7. **Nightmare** unlocked (`sub_829C4350`, the script's `unlockNightmareDifficultyLevel`).

The log says `[complete] the save is completed: 23 levels starred, 2408 collectibles collected, 12 races timed, every
creation class made, 64 emblem tiers claimed, story finished, Nightmare unlocked; the game saves it`. The collects mark the slot to be saved and the game
saves it a few seconds later, the usual way.

The game's completion (the slot's percentage: emblem tiers 20 %, part sets 20 %, level stars 60 %) counts every
emblem's 64 tiers after it. Left out: the soul gems the game refuses, the toys, vehicles and magic items (the
figures' side, the Collection's figure editor).

## The slot's achievements

The save manager (a static object, `0x8381DE40`) writes a slot through `sub_82F566E8` (r4 the content: one of its
table's XCONTENT_DATA, the four slots then the options) and reads it through `sub_82F56498` (r6 the content). Both are
hooked for the slots only, to wrap the game's call in a `completesave::SlotScope`; a read also tells the achievements
a save was loaded. A slot whose header record does not say "story completed" is a new game's: the mark goes. While
the slot in play has the mark the kernel keeps no achievement: `[achievement] user 0: achievement 104 (Clash Titan)
not kept (a completed save)`.

## Test switch

`ARKEYAN_COMPLETE_SAVE=1`: asks at start, so the action runs in the first Academy. `ARKEYAN_COMPLETE_SAVE=check`:
changes nothing; logs `[complete] in the Academy, story completed <0|1>` at each Academy entry.

## Checked (macOS)

1. A new game with `ARKEYAN_LEVEL=hub_2016 ARKEYAN_COMPLETE_SAVE=1` (2026-12-29, offscreen): the line above, the slot
   saved, its folder has `arkeyan_completed.txt`, "Clash Titan" and "Sky-Chi for Ye" not kept. Before the races,
   classes and Collection were added (2026-12-25): the saved header had percent 0.979, story completed and credits
   watched 1.
2. That save loaded again with `ARKEYAN_COMPLETE_SAVE=check` (2026-12-25): `story completed 1`, the completion still 97.9 %, the
   mark kept after the next save, the achievement still not kept.

3. Played from the launcher (2026-12-29): the completed slot checked in the game's own menus.

Not checked: a new game started in a completed slot (the mark should go); the percentage read after the races,
classes and Collection were added.
