# Skylanders: Giants (giants)

> **Purpose:** which disc Giants needs, where the port stands, where to start, and the dated news of the port · **Status:** current (2026-11-29) · **Tags:** [Giants] [Alchemy]

## At a glance

- **Played on:** macOS (the test suite, the owner); Windows (a 0.9.6 tester, 2026-11-12); Linux with a real portal (issue #20).
- **Known limits:** 6 of the 45 Heroic Challenges not yet checked: the game's select does not offer them.

(The source of the README's game table: `python3 -I tools/game_status.py` writes it from this section and `game.txt`.)

## Disc
| | |
|---|---|
| Release | 2012, Toys for Bob; Xbox 360 only (no Xbox One version); Redump "Skylanders - Giants (USA, Europe) (En,Fr,De,Es,It,Nl,Pt,Sv,No,Da,Fi)", XGD3, 8.74 GB |
| Title ID, media ID, version | `415608DA`, `52FFE94B`, 2 (`games/giants/giants/info.cpp`) |
| `default.xex` SHA-256 | `12d1e29e...` (full value: `games/giants/giants/game.txt`, `games/giants/giants/info.cpp`) |
| Engine | **Alchemy** (not Lux: proven by the boot, 2026-10-25), XDK 2.0.21076 ([docs/engines/alchemy/README.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/README.md)) |

The user's disc stays outside git (`private/discs/` or the path in `GIANTS_ISO`); everything derived from it goes to
`private/giants/`.

## Status
Giants plays from the title to Chapter 1 and through the level tour (78 of 91 levels play to the end; the other 13 are
challenge levels the tour starts without their set-up; started the game's way, through Cali's select, 39 of the 45
Heroic Challenges play with no fault on macOS and Windows: [STATUS.md](https://github.com/arkeyan-forge/forge/blob/main/docs/status/STATUS.md)). Every toy type and variant the disc defines works (level 15,
hats, LightCore, the smart portal, Player 2 with scripted presses). Bink 2 movies are drawn; ultrawide (Hor+), fps
limit 30/60 and HD texture packs work; shaders come from the disc (Arkeyan-Builder); the baseline is 2363 pipelines. It
installs through Arkeyan Launcher (macOS tested) and plays online, two players each on their own computer
([netplay.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/netplay.md), "Giants"). The dated entries, with the numbers: [history.md](history.md).
Feature by feature against SSA: [parity.md](parity.md); what is left: [100.md](100.md).

## Where to start
- The engine: [docs/engines/alchemy/README.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/README.md); the boot findings:
  [boot.md](boot.md); every problem and its fix: [problem_catalogue.md](https://github.com/arkeyan-forge/forge/blob/main/docs/porting/problem_catalogue.md).
- How the port was started (the worked example of a new game): [day1.md](https://github.com/arkeyan-forge/forge/blob/main/docs/porting/day1.md),
  and its step-by-step form.
- Runs: `tools/test_all.sh --only giants` ([testing.md](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/testing.md), "The regression
  harness"); the tour: `tools/pipelines/tour_giants.sh`.

## Open problems
- Started alone by the tour, without their base mesh, some challenge levels fault (not a runtime bug: [history.md](history.md),
  "Challenge levels in the tour"); the coverage starts them through Cali's select with a save that unlocks them all, and
  that select does not offer 6 of them (003, 010, 018, 026, 030, 031): those are not tested.
- Giants on a real Windows PC and a real Linux PC (the kits build and start it in tests: Wine, a container); the Windows and Linux icons are implemented but need a real desktop check ([100.md](100.md)).
- Player 2 works with scripted presses; a real second pad is untried ([figures.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/figures.md), "Player 2").
- `XMsgStartIORequest(0xFB, 0x000B0006)` is refused, about 2 per second; the `ARKEYAN_D3D_CAPTURE` log prints
  Resolve/DrawIndexed arguments with SSA's layout ([boot.md](boot.md)).
- Real portals and a real LightCore with Giants; a full playthrough by people ([playtest.md](playtest.md)).

## Level flight (2026-12-22) [Giants] [V]
A player's Skylander that takes off from a slope turns back to level in the air (`flight_level.cpp`, an improvement on the
original). The flight scripts turn the actor's "tilts with ground" property off (movement parameters +0x44), and the
game then leaves the lean as it is until the landing. The scripts of Warnado, Gill Grunt, Drobot, Cynder, Jet-Vac and
Swarm set the pitch and the roll to 0 at take-off themselves; those of Spyro, Whirlwind, Sonic Boom and Sunburn do not.
The hook on the movement update takes 120 degrees a second off the lean, the game's own limit for turning with the
ground, while the property is off, the actor is a player's and its move type (+0x40) is 1, a flight. A lean of 7.6
degrees is gone in 0.07 s at 30 and 60 FPS; the heading does not change. Everything else with the property off keeps
its angle: objects, enemies, Stealth Elf's lunge, Gill Grunt's jet pack (move type 2, level from its script). Test:
`ArkeyanGiantsFlightLevelTest`.

## Online (2026-11-29) [Giants] [V]
Two players, each on their own computer, play one Giants game through Arkeyan Launcher's Online tab, with no code of
Giants' own (version 0.9.0). Two instances on one Mac kept every checkpoint equal while both played, at 30 and 60 FPS,
on a slow network, through cuts, against an x86-64 build: [netplay.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/netplay.md), "Giants".

## The mouse in the game's menus (2026-11-25) [Giants] [V]
The pointer works in the game's own menus whatever the mouse switch says: the title screens, the notices, CHOOSE PLAY,
the save slots, the difficulty, the pause menu and its pages. Hover moves the focus (not in the pause carousel), a
click picks the item; the focus moves by d-pad presses since the game's script takes no other request. How the menus
are read: [input.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/xbox360/input.md), "Script menus". Test:
`tools/regress/giants_menu_mouse.sh <disc>`. Not tried: Battle Mode's menus, the collection pages' grids, shops.

## Difficulty (2026-10-28) [Giants] [V]
A new game's difficulty screen has three choices (Easy, "Cyclops Crusher (Medium)" the default, "Heavy Hitter (Hard)"), all open on a
new save: Giants has no locked difficulty and no Nightmare, so `nightmare_from_start` does nothing here (the runtime says so in the
log). Swap Force's Nightmare is the one that is locked: [Swap Force history](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/history.md), "Nightmare difficulty".
