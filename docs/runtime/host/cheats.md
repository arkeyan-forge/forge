# Cheats

> **Purpose:** which cheats each game offers, how a cheat changes the game without touching its save (Infinite gold aside), the one-shot 100% save, and where each hook is · **Status:** current (2026-12-26) · **Tags:** [Alchemy] [Lux] [SSA] [Giants] [SwapForce] [TrapTeam] [SuperChargers] [Imaginators]

## What the player gets

Arkeyan Launcher's Extras tab has a Cheats section with one switch per cheat the game offers; the F3 menu's Extras page
has the same switches under Cheats, and they apply at once. A cheat changes what the game reads while it is on, never what it
writes: turn it off and the game is as it was. Infinite gold is the one exception: it really gives the gold. Online, the host's cheats go to both games through the lobby and the
F3 switches are locked ("Set by the host").

| Cheat | `[<game>] cheats` | What it does |
|---|---|---|
| Infinite gold | `gold` | the gold is set to the cap (65000) and stays there; a purchase costs nothing |
| Invincible | `invincible` | the heroes take no damage, enemies still do; a fall out of the level still counts |
| Every level open | `levels` | every level of the map can be chosen |
| Every gate open | `gates` | an elemental gate opens for any figure |
| XP and gold | `cheat_multiplier` | every gain of experience and gold times 2, 5 or 10 (`1`, the default, is off); the figures keep it |
| No XP (level lock) | `cheat_xp_lock` | the figures earn no experience and keep their level; gold is not changed (`0`, the default, is off) |
| Revive on the portal | `revive` | a Skylander out of health plays again, with its full health, once taken off the portal and put back |

The XP and gold multiplier is a choice, not a switch: `[<game>] cheat_multiplier=1|2|5|10` (`ARKEYAN_CHEAT_MULTIPLIER`,
`--cheat-multiplier`; `off` reads as 1). Only a gain is multiplied (a coin, an experience orb, a quest's reward), never a
purchase or the figure's own XP and gold when it is placed. What it gives is real: the figure keeps the XP and the gold
when the game saves it, after the multiplier is turned off too. With Infinite gold on, the gold is full anyway. It is
local only: online it is off for both games (the lobby does not carry it), and the F3 row says "Not online".

The XP lock is a switch of its own, offered wherever the multiplier is and off online like it: `[<game>]
cheat_xp_lock=0|1` (`ARKEYAN_CHEAT_XP_LOCK`, `--cheat-xp-lock`). A gain of experience becomes 0, gold still follows the
multiplier, and the XP a figure already has stays. An older build ignores the key. It is not a name of the `cheats` list,
which an older build would drop whole.

Alchemy games fill the gold at the first change of the gold stat once the cheat is on (a figure placed, a coin picked
up, a purchase); Spyro's Adventure at the first gold picked up. The figure keeps that gold when the game saves it, after
the cheat is turned off too, and an upgrade bought stays bought.

A cheat on, or "Complete this save", makes the rest of the session Casual in RecompLauncher
([../xbox360/xam.md](../xbox360/xam.md#recomplauncher)).

## Complete this save (the 100% save)

Unlike the cheats, a one-shot action that changes the save for good: the F3 menu's **Complete this save** (Extras, under
Cheats, only for a game that offers it, not online) asks first, with A held on **Complete**: "Every chapter is marked
done, with all it counts toward 100%, in the save slot you are playing, at once in a level or, in some games, the
next time you are in the hub. This cannot be undone, and that slot earns no more achievements (your other slots still
do). The save as it was stays in the saves backups." The game's own code then completes the slot in play and saves it
the usual way, so no save format is written by hand ([../../engines/lux/complete_save.md](../../engines/lux/complete_save.md)
for Spyro's Adventure: the story, each chapter's three stars and finds, the Collection (soul gems, legendary treasures,
story scrolls, accolades, Skylanders), the 32 Heroic Challenges unlocked, the slot at 100%;
[../../engines/alchemy/complete_save.md](../../engines/alchemy/complete_save.md) for Giants: the story, its stars and
finds, every Skylander and figure, the Heroic Challenges unlocked, the arenas, written at the game's next save or the
slot's next load, and for Swap Force: the story, its modes, arenas, challenges and collectibles, the
Skylanders collection and the swap combinations, saved by the game at once;
[../../../games/trapteam/docs/complete_save.md](../../../games/trapteam/docs/complete_save.md) for Trap Team, in its
Academy: the story, its stars, Wanted list and collectibles, the Skylanders and traps collection, written at the game's
next save; [../../../games/imaginators/docs/complete_save.md](../../../games/imaginators/docs/complete_save.md) for
Imaginators, in its Academy: the story, its stars, collectibles, the Collection, races, creation classes, emblems and
Nightmare, saved by the game a few seconds later;
[../../../games/superchargers/docs/complete_save.md](../../../games/superchargers/docs/complete_save.md) for
SuperChargers, in its Academy: the story, its quests, stars and collectibles, the Racing Action Pack records, the 16
emblems and the Portal Master's last rank with a perk at each rank-up, saved by the game at once; the other games:
forge #611).

- `runtime/host/complete_save.h`: the request (`Request`, taken by the engine), and the slot's mark. The engine wraps
  the game's own slot load and save in a `SlotScope`; the kernel (`kernel/xam_content.cpp`) reports each content folder
  opened inside one: the slot in play. A completed slot's folder holds `arkeyan_completed.txt`; the game replaces the
  slot's folder at each save, and the kernel writes the mark into the new folder when the old one had it, or when the
  slot was just completed. A save the engine calls a new game's drops it; a slot the game deletes takes it along; a
  backup restored from before the action has none. `kernel/xam_achievements.cpp` keeps no unlock while the slot in play
  has the mark, or while a completed slot waits for its save: `[achievement] user 0: achievement N (<name>) not kept (a
  completed save)`.
- An engine whose game writes the completion only at its next save (Giants) leaves a pending note in the slot's
  folder (`MarkPending`, `arkeyan_complete_pending.txt`) and completes the slot again at its next load
  (`PendingInPlay`); the slot's next save or a new game drops it, and achievements stay off meanwhile.
- F3: `runtime/host/toybox/menu.cpp` (the row, shown when `game::Adapter::completeSave` is set; its confirmation).
- Test switch: `ARKEYAN_COMPLETE_SAVE=1` asks at start (cleared online, as `ARKEYAN_LEVEL`).

## Which game has which

| Game | Gold | Invincible | Levels | Gates | XP and gold, No XP | Revive |
|---|---|---|---|---|---|---|
| Spyro's Adventure | yes | yes | yes (chapter select) | yes | yes | yes |
| Giants | | | | | yes | |
| Swap Force | yes | yes | | | yes | yes |
| Trap Team | | | | | yes | |
| SuperChargers | yes | yes | | yes | yes | yes |
| Imaginators | yes | yes | | yes | yes | yes |
| SuperChargers (Wii U) | yes | yes | | yes | yes | yes |
| Spyro's Adventure (Wii U) | yes | yes | | yes | yes | yes |
| Swap Force (Wii U) | yes | yes | | | yes | yes |
| Trap Team (Wii U) | yes | yes | | | yes | |

A cheat a game does not offer is ignored, with a line in the log (`<game> has no cheat <name> yet`). Giants and Trap Team
keep gold, health and gates in the disc's scripts, which no hook reaches yet; their XP and gold gains are the scripts'
award macros, which the multiplier follows through the script variables they read and write ("How it works").
SuperChargers' gearbits in the rift tunnel are not the gold stat and are not multiplied. The Wii U
editions of Swap Force, SuperChargers and Imaginators have what their Xbox 360 ones have.

## How it works

- `runtime/host/cheats.h`: the four cheats, their names in `launcher.ini` (`gold,invincible,levels,gates`, `none`) and
  the set in force, an atomic the hooks read; the multiplier's choices (`Multipliers`), its value in force
  (`ActiveMultiplier`) and `Multiplier`, the bit an adapter sets to offer it and the XP lock (never in the set in
  force); the XP lock, and the factor each hook gives a gain of XP (`XpFactor`: 0 when locked, else the multiplier);
  `runtime/host/settings.cpp` reads `[<game>] cheats`, `ARKEYAN_CHEATS`
  and `--cheats` (an unknown name: the whole value is ignored, with a warning); `runtime/host/game_options.cpp` keeps
  the cheats the game's adapter offers (`game::Adapter::cheats`) and, online, takes the host's from `ARKEYAN_CHEATS`.
- F3: `runtime/host/toybox/menu.cpp` (one row per offered cheat, on the Extras page), `runtime/host/gamemenu.cpp` (`SetCheat`: in force at
  once, written to `[<game>] cheats`).
- Alchemy hooks, `engines/alchemy/cheats.cpp`, each one compiled in when the game's `addresses.h` names it:
  - `GodModeDamageFilter`: the damage check of the game's debug god mode ("Damage reduced when in God-Mode"), which
    zeroes a hit on a hero when its flag byte (`game::GodModeFlag`) is set. The hook sets the byte from the cheat
    before each check: the option the game registers at start writes 0 there. SuperChargers and Imaginators, both
    editions, and Swap Force on Wii U: only when the victim is a player's own Skylander or vehicle. The check covers the whole heroes' team, and
    the game makes room for a hero's new minion by killing the oldest: kept alive, they filled the hero's 411 KB of
    memory and the game stopped (Fiesta's musicians, in about three minutes).
  - `PlayerStatChange` (and `PlayerStatChangeCapped`): every player stat change, gains and purchases alike; a negative
    add to the gold stat (`game::GoldStat`, 13) becomes 0, then the same function sets the stat to `game::GoldCap`
    (mode 1), so the HUD and the figure's save see it (`engines/alchemy/cheat_rules.h`, `ArkeyanCheatRulesTest`).
    The multiplier multiplies a positive add (mode 0) to the XP stat (`game::XpStat`, 11) or the gold stat
    (`alchemy::Multiplied`); a figure's own XP and gold are loaded with a set (mode 1) and stay as they are.
  - `TestSkylanderElement`: the script native an elemental gate asks; it answers "matches" after the game's own test.
    The native code's element bonuses do not use it.
  - `ScriptValue_Set` and `ScriptValue_Get` [Giants] [TrapTeam]: the setter and the getter of the script variables'
    integer type (a record: its name pointer at +8, its value at +0x20; Trap Team's take their arguments by reference,
    and its setter is also the dialogue skip's hook, which calls `alchemy::ScriptValueWritten`). A coin is the award
    macro (Giants `Game - Award Money`, Trap Team `Player - Minion - Award Money`): it binds `amount` to the gain, adds
    it to the player's `loot collected` tally, adds the figure's saved gold to `amount` (`prev amount` keeps the saved
    gold), caps it at 65000 and writes it to the figure. At the tally write the gain is known and not yet added: the
    tally and `amount` take the multiplied gain. An experience orb is `Award Experience`: it multiplies its `amount` by
    the Skylander's `exp value` (1.0; Giants then by `Difficulty XP Multiplier`), the write of `amount` right after a
    read of `exp value`, which takes the factor (`alchemy::ScriptAwards`, `ArkeyanCheatRulesTest`). Only names are
    matched, each name's pointer remembered once seen; with the multiplier and the XP lock off the hooks only call the
    game's. With the lock the orb's `amount` is written as 0.
- Lux hooks, `engines/lux/cheats.cpp`: `Character_AddGold` (Infinite gold, or the multiplier when it is off) and
  `Character_AddXp` (the multiplier, or 0 with the XP lock: the game adds 0 and writes the same XP back); a pickup
  (`Loot_Collect`) and a quest's reward call them, and so do the shared pickups of Players 2 to 4, each multiplied once.
- Revive [SSA], `games/ssa/extra_players.cpp`: a Skylander out of health puts its figure on the portal manager's list
  of figures that must rest until the next level (`Portal_RestFigure`), and its figure put back comes with no health.
  The portal's arrival step (`Portal_Arrival`) hides the character, reads its health, and with none shows "This
  Skylander needs to rest. Please remove the Skylander from the Portal of Power." and never shows the Skylander; health
  given later does not undo it. With the cheat on, the list stays empty, and a character the arrival step hides with no
  health gets its full health right there (the `Character_Hide` hook; `Character_SetHealth` caps it at the figure's
  maximum), so it comes in as any other; `cheats::ReviveOnArrival` is the rule. The log says `[cheats] revive: a
  Skylander out of health comes back with H health`, and the Toy Box clears its out-of-health crosses
  (`ToyboxRevived`). Checked in level_027: the game's damage function killed the hero (its death, then the game asks
  for the seat), the figure taken off and put back through the Toy Box script: the hero is back with full health,
  walks, and loses health to the next hit.
- Revive [Alchemy], `engines/alchemy/cheats.cpp` (`MagicMomentLoad`): in Swap Force, SuperChargers and Imaginators a
  Skylander out of health brings up the portal's "Dead" prompt (pick another one), and its figure put back is refused:
  the portal's Load step (the magic moment's state 8, SuperChargers' 9) checks the Skylander coming in and, with no
  health, sends it back to Dead for the rest of the level. With the cheat on, the hook gives it its full health just
  before that check (`alchemy::OutOfHealth` is the rule), so it comes in as any other:
  - Swap Force: the character's int health (`game::CharacterHealth`) and its "kept alive" byte; the game's own revive
    (the character's virtual `game::CharacterReviveSlot`, fraction 1.0 of the maximum health), which the Load step calls
    itself in some game modes. The log says `[cheats] revive: a Skylander out of health comes back with H health`.
  - SuperChargers and Imaginators: the figure's health fraction, which the Load step reads through the figure's virtual
    `game::CharacterHealthSlot` (the stats its virtual `game::CharacterStatsSlot` returns, at
    `game::StatsHealthFraction`: +20, Imaginators +24), set to 1. The log says `[cheats] revive: a Skylander out of
    health comes back with its full health`.

  - On Wii U (`engines/alchemy/wiiu/nova/cheats.cpp`) the character reads that fraction earlier, as it takes the
    figure's data (`CActor::changePortalData`): filled only before the Load step, the figure came in and died at once.
    The hook fills it before both [V]. The Xbox 360 editions may do the same: not checked [?].

  The Toy Box clears its crosses (`ToyboxRevived`). Checked in Swap Force's Boulder Brush (`barrens/brn1`): every hit
  made fatal by a local test aid in the damage filter, the hero died (Dead, reason "player death"), the figure taken off
  and put back through the Toy Box script: with the cheat off it went back to Dead (Load, then Dead, twice), with it on
  it came back with 290 health and entered the level. SuperChargers (`quest3`) and Imaginators (`level_508`): no
  scripted run reached a hit, so a local aid emptied the health fraction of a figure put back: off, Load sent it to
  Dead; on, it came in. A real death in a fight there is not checked yet.
- Revive [Giants] [TrapTeam]: not offered. Both keep the figures that must rest in the portal scripts (Giants
  `portal data.requirements.defeated`, filled by `Portal - Add/Remove Must Keep or Remove`; Trap Team
  `portal tag interface.defeated`), which the cheats do not touch yet.
- Arkeyan Launcher: the Extras tab's switches and the XP and gold row (x1, x2, x5, x10), the lobby's settings (protocol 5), `ARKEYAN_CHEATS` for an online game.
- Spyro's Adventure (Wii U), `games/ssa_wiiu/cheats.cpp`: the disc's scripts keep it all, and call their macros by name
  (`macros.cpp`). The hook changes a macro's argument before it runs: `Game - Award Money` (a gain multiplied, or the
  cap with Infinite gold and a purchase at 0), `Game - Award Experience`, `Combat - Hurt Creature` (no damage to a
  Skylander). Gates: the element check of `Elemetal_Gate_Template.ai` goes on into its block.
  Revive: the figure's entry in the portal script's `defeated` and `need remove` lists, and in the one that remembers its
  health (`tag stored data`), is emptied once it is off the portal.
- Trap Team (Wii U), `games/trapteam_wiiu/cheats.cpp`: the same way, with the macros `Player - Minion - Award Money`,
  `Player - Minion - Award Experience` and `Combat - Hurt Creature`. An elemental gate (`Elemental_Gate_Base_2014.ai`) also
  asks for a Trap Master, so Gates is not offered.

## Tests

- `ArkeyanCompleteSaveTest`: SSA's story levels, the slot's mark from save to save (a new game drops it, another
  slot keeps its achievements), and the pending note of a slot completed and not saved yet.
- `ArkeyanGiantsCompleteSaveTest`: Giants' save bit order, each chapter's flags (its three stars), fields across words,
  the layout checks, the hats given, which save opens are a slot's.
- `ArkeyanAlchemyCompleteSaveTest`: Swap Force's zones (story, time attack, score), bonus missions, Swap Zones, arenas,
  challenges, collectibles, toys and Swap Force combinations, found by reflection names (the quests, the
  hubs and the soul gems with no ability left as they are; a second time changes nothing).
- `ArkeyanSettingsTest` (the three sources, an unknown name; `cheat_multiplier`, 1 online; `cheat_xp_lock`, off online;
  `ReviveOnArrival`), `ArkeyanGameOptionsTest` (only the offered cheats in force, the multiplier only where offered),
  `ArkeyanCheatRulesTest` (which stat changes gold keeps and fills, which the multiplier multiplies and the XP lock
  zeroes, the Giants and Trap Team award macros' writes, what Revive calls out of health).
- `TTCompleteSaveTest`: where Trap Team's story bits, stars and collection fields land in the slot's list and the
  shared header.
- In a game: `ARKEYAN_CHEATS=gold,invincible` with the scratch settings of
  [testing.md](../../getting-started/testing.md); the log says `[cheats] on: gold,invincible (the figures keep the
  gold)`. Pick up a coin or place a figure: the gold shows 65000; buy an upgrade: it stays; let an enemy hit the hero: the health stays.
