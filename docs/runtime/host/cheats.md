# Cheats

> **Purpose:** which cheats each game offers, how a cheat changes the game without touching its save, and where each hook is · **Status:** current (2026-12-13) · **Tags:** [Alchemy] [SwapForce] [SuperChargers] [Imaginators]

## What the player gets

Arkeyan Launcher's Game tab has a Cheats section with one switch per cheat the game offers; the F3 menu has the same
switches under Cheats, and they apply at once. A cheat changes what the game reads while it is on, never what it
writes: turn it off and the game is as it was. Online, the host's cheats go to both games through the lobby and the
F3 switches are locked ("Set by the host").

| Cheat | `[<game>] cheats` | What it does |
|---|---|---|
| Infinite gold | `gold` | a purchase costs nothing; gold picked up still counts |
| Invincible | `invincible` | the heroes take no damage, enemies still do; a fall out of the level still counts |
| Every level open | `levels` | every level of the map can be chosen |
| Every gate open | `gates` | an elemental gate opens for any figure |

The figure keeps the gold it really has (a purchase took none of it), and an upgrade bought for free stays bought.

## Which game has which

| Game | Gold | Invincible | Levels | Gates |
|---|---|---|---|---|
| Spyro's Adventure | yes | yes | yes (chapter select) | yes |
| Giants | | | | |
| Swap Force | yes | yes | | |
| Trap Team | | | | |
| SuperChargers | yes | yes | | yes |
| Imaginators | yes | yes | | yes |

A cheat a game does not offer is ignored, with a line in the log (`<game> has no cheat <name> yet`). Giants and Trap Team
keep gold, health and gates in the disc's scripts, which no hook reaches yet.

## How it works

- `runtime/host/cheats.h`: the four cheats, their names in `launcher.ini` (`gold,invincible,levels,gates`, `none`) and
  the set in force, an atomic the hooks read; `runtime/host/settings.cpp` reads `[<game>] cheats`, `ARKEYAN_CHEATS`
  and `--cheats` (an unknown name: the whole value is ignored, with a warning); `runtime/host/game_options.cpp` keeps
  the cheats the game's adapter offers (`game::Adapter::cheats`) and, online, takes the host's from `ARKEYAN_CHEATS`.
- F3: `runtime/host/toybox/menu.cpp` (one row per offered cheat), `runtime/host/gamemenu.cpp` (`SetCheat`: in force at
  once, written to `[<game>] cheats`).
- Alchemy hooks, `engines/alchemy/cheats.cpp`, each one compiled in when the game's `addresses.h` names it:
  - `GodModeDamageFilter`: the damage check of the game's debug god mode ("Damage reduced when in God-Mode"), which
    zeroes a hit on a hero when its flag byte (`game::GodModeFlag`) is set. The hook sets the byte from the cheat
    before each check: the option the game registers at start writes 0 there.
  - `PlayerStatChange` (and `PlayerStatChangeCapped`): every player stat change, gains and purchases alike; a negative
    add to the gold stat (`game::GoldStat`, 13) becomes 0 (`engines/alchemy/cheat_rules.h`, `ArkeyanCheatRulesTest`).
  - `TestSkylanderElement`: the script native an elemental gate asks; it answers "matches" after the game's own test.
    The native code's element bonuses do not use it.
- Arkeyan Launcher: the Game tab's switches, the lobby's settings (protocol 5), `ARKEYAN_CHEATS` for an online game.

## Tests

- `ArkeyanSettingsTest` (the three sources, an unknown name), `ArkeyanGameOptionsTest` (only the offered cheats in
  force), `ArkeyanCheatRulesTest` (which stat changes gold keeps).
- In a game: `ARKEYAN_CHEATS=gold,invincible` with the scratch settings of
  [testing.md](../../getting-started/testing.md); the log says `[cheats] on: gold,invincible (the saves are not
  changed)`. Buy an upgrade: the gold stays; let an enemy hit the hero: the health stays.
