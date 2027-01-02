# Skipping spoken lines in the Alchemy games

> **Purpose:** how an Alchemy game plays a spoken line inside a cutscene, and how the port lets the skip button skip the lines the game keeps unskippable · **Status:** current (2026-12-29) · **Tags:** [Alchemy] [TrapTeam] [SwapForce]

Code: [`engines/alchemy/dialogue_skip.cpp`](https://github.com/arkeyan-forge/alchemy/blob/main/dialogue_skip.cpp) (the hooks),
[`engines/alchemy/dialogue_skip.h`](https://github.com/arkeyan-forge/alchemy/blob/main/dialogue_skip.h) (the rules, checked by
`ArkeyanAlchemyDialogueSkipTest`), addresses in [`games/trap-team/trapteam/addresses.h`](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/addresses.h).
Swap Force: [`engines/alchemy/cutscene_skip.cpp`](https://github.com/arkeyan-forge/alchemy/blob/main/cutscene_skip.cpp) (below, "Swap Force").
The Lux side (SSA): [../lux/dialogue_skip.md](../lux/dialogue_skip.md).

## What the player gets

While a cutscene the game does not let the player skip holds the player, Y (V on the keyboard, the button that skips
cutscenes) stops the line being spoken and goes on to the next one. Each press skips one line, and only after the line
has spoken for half a second, so tapping goes line by line. A cutscene the game skips itself (Y ends it whole) is left
to the game. While the player is in control, Y does what the game does. No setting: a player who presses nothing gets
the original game.

| Game | State |
|---|---|
| Trap Team | done: Buzz's talk and Sheep Creep's introduction in `level_313_tutorial` checked on a Mac |
| Giants | not needed: no unskippable cutscene found (the tutorial's narration skips with Y) |
| Swap Force | done another way: Y ends a cutscene seen for the first time whole, as on a replay ("Swap Force" below) [?] |
| SuperChargers, Imaginators | to check: their cutscenes are Swap Force's kind, not Trap Team's (same classes in the executable) |

## How the game plays a line [V] (Trap Team, 2026-11-27)

- **The cutscene**: script variables of the cutscene system, found by name as the scripts write them
  (`GAME_HOOK_ScriptValue_Set`, a `ValueInfo`: name at +8, integer at +0x20): `cutscene hid player ui` is 1 while a
  cutscene holds the player, `cs is skipping` once the game skips it itself, and `skippable` / `cs skippable`, written
  within half a second of the hold's start, say whether the game's skip may end it. Its steps run on a clock that
  follows the game's logic clock scaled by `_gameLogicScale` (`game::GameLogicScale`).
  A flag's record can be freed and its memory used again while the cutscene still runs: a kept record counts only while
  its name pointer is the one it was written with, and that pointer is never followed (a reused word, 0x29, crashed the
  game on a press: #803).
- **The line**: a sound of a voice category (`alchemy::IsSpokenLine`: "Voice/", the enemies' and NPCs' "Dialog",
  "Voice/Enemy/", "Voice/NPC/", the announcer). The category is bits 1-5 of the sound's properties word; the list of
  names is the same in every game ("Voice/" 12, "Voice/NPC/Dialog" 21, "Music" 28).
- **The sound's update**: `GAME_HOOK_Sound_Play` runs **every frame for every playing sound**, not once per start. A
  line starts when a sound is first seen with a new playback, or again after a silence; a line not updated for
  0.25 s has ended (it may end without a call to the stop).
- **The layout differs per game**: Trap Team's `tfbSoundInfoImpl` holds its properties at +0x30 (its category getter
  `sub_82221DC0`) and its playback at +0x54; Giants' at +0x54 and +0x78 (`sub_822152D8`). Reading Giants' offsets in
  Trap Team takes the playback pointer for the properties: the categories are noise. `game::SoundProperties` and
  `game::SoundPlayback` carry them.

## Why the skip plays the cutscene fast

The lines are voices the cutscene starts on its own clock, not steps it waits on: stopping the voice alone leaves the
player watching the rest of the line's time. So after a press the hook stops the voice with the game's own stop
(`GAME_HOOK_Sound_Stop`) and sets `_gameLogicScale` to 16 until the next line starts, the hold ends, the game skips
itself, or 3 s pass. Every step of the cutscene still runs, only sooner; nothing is cut, so nothing can soft-lock. The
game gets 0.15 s after a press to start its own skip before the hook acts.

The log says `[dialogue] line skipped at <s> s, the cutscene plays fast` and `[dialogue] the cutscene is back to its
pace at <s> s`.

## Online [V] (Trap Team, 2026-11-29)

In an online session both games must skip the same line on the same frame. The hook reads the pads the game reads
(`netplay::ReadPad`: both players' from the session, so either player's Y skips on both computers) and counts guest
time (`netplay::TimerSeconds`: the virtual clock, which a slow computer does not stretch), not the host's own pad and
wall clock. Before, the host's Y skipped a line in its own game only: in a session of
`tools/regress/netplay_matrix.sh`'s `slow` case, the host skipped three lines from 152 s in, and at the next check 210
blocks of the two games' memory differed, too many to repair, so the session ended
([netplay.md](../../runtime/host/netplay.md), "Trap Team"). After, the hook's steps (a cutscene's hold, its lines, the
presses) came at the same guest times on both computers, to the millisecond.

## Swap Force: the first viewing skips as a replay does [SwapForce] (2026-12-24)

Swap Force has none of Trap Team's sound and script functions (no `tfbSound*`, no `_gameLogicScale`, no cutscene script
variables in its executable): its cutscenes are `CCutsceneManager` timelines driven by the scripts' bindings
(`CutscenePlay_Internal`, `CutsceneSkipIsAllowed_Internal`, ...). Its rule for the skip button, `sub_829BB800`, says yes
once the save has gone past the cutscene's zone or has the cutscene in its list of viewed ones
(`LogPreviouslyViewedCutscene_Internal`), so **every cutscene is unskippable the first time** and skippable on a replay.
`GAME_HOOK_CutsceneSkipAllowed` answers yes always: Y ends a first viewing through the game's own skip, the path a replay
takes, so nothing new can soft-lock, and both computers give the same answer online. Chosen over Trap Team's line by
line, which would need Swap Force's voice, clock and timeline found from scratch. The log says
`[cutscene] first viewing: the skip button may end it` once per run of first viewings. The Wii U edition's rule is the
same one, answered the same way (`games/swap-force/swapforce_wiiu/cutscene_skip.cpp`).

## Porting it to another Alchemy game

1. Find a cutscene the game does not let the player skip (Y does nothing) with spoken lines. A game with
   `CCutsceneManager` in its executable (SuperChargers, Imaginators) is Swap Force's kind: find its `sub_829BB800`.
2. Match Trap Team's `Sound_Play`, `Sound_Stop` and `ScriptValue_Set` and the writer of `_gameLogicScale` with
   `tools/xmatch.py`.
3. Read the sound's category getter (`lwz rX,<offset>(r3)` then `rlwinm rY,rX,31,27,31`) for `SoundProperties`, and the
   update for the playback pointer (`lwz r11,<offset>(r31)` then `lwz r30,36(r11)`, the voice).
4. Check the setter's argument convention (`ScriptArgumentsByReference`) and where the name pointer points
   (`ScriptNameOffset`).
