# Lux: local players

> **Purpose:** how Lux finds its local players, and what stands between SSA and a 3rd and 4th player (#599) · **Status:** current (2026-12-14), static analysis only, not checked in a run · **Tags:** [Lux] [SSA]

## How the engine finds a player [Lux]
- **Player i's character**: `sub_82821220` (out r3, index r4) calls `sub_828210D8`, which walks the character list
  (head `0x82AB9C94`) and returns the first character whose controller (+396) is a player's
  (`Character_IsPlayer`, `sub_82206618`) and whose controller's slot 13 returns i. There is no player table and no
  upper bound.
- **The controller**: a human player's is a `PlayerPad` (vtable `0x820B331C`); slot 13 (`sub_822611C0`) returns the
  index at +28. `AIPad` and `RemotePad` return -1 there. The controller factory `sub_826EF920` gives a new `PlayerPad`
  the index the level manager holds at +128 (`LevelManager_Get`, `sub_82808C60`), kept only if it is 0 to 3.
- **That index** is written by `sub_827166A8` (index in r4) before a player's character is built; its retry
  `sub_827190B0` passes the index kept at +156 of the same object. Where the first index comes from (which pad, which
  figure) is not found yet.
- **Joining** [V] (2026-12-15, three pads): any pad joins as the next free player. Pad 3 (XAM user 2) pressed A, the
  game asked Player 2 for a figure, and pad 3 played Player 2; a pad pressed once two play gets nothing. The game's
  player number is not the pad's user index.
- **Pads and profiles**: `sub_828989E0` polls four pads (`PadButtons`, `PadCount` in `games/ssa/addresses.h`); four
  `lux::LocalPlayer` records of 80 bytes (+4816 of the object `sub_82800640` returns) hold the signed-in users.

## Where SSA stops at two [SSA]
From a scan of every call to `sub_82821220` (about 930 calls in 312 functions). The scan reads the instruction that sets
r4 and the compares made on that register, so the counts are close, not exact:
- 162 calls in 76 functions loop over the players and stop at 2: `PlayerInvincibleTrigger` (`sub_827902A8`), the
  elemental gates (`sub_82754D20`), and so on.
- 511 calls in 137 functions ask for player 0 or 1 by number.
- 7 calls in 6 functions ask for "the other player", `(i + 1) % 2` or `1 - i` (`sub_827EC4A0`).
- `lux::PlayerCentroid` (vtable `0x820AB908`): the point between the players and the line drawn between them when they
  drift apart. Its setup `sub_827F15F8` builds `PlayerLink_%d_Instance` and `PlayerIdentifier_%d_Instance` for two.
- The portal prompt knows Player 1 and Player 2 only ([ssa_portal_prompt.h](../../../games/ssa/ssa_portal_prompt.h)).

## What a 3rd and 4th player would take
- **Host**: done. The third and fourth gamepads (or scripted presses) are users 2 and 3, and sign in as "Player 3" and
  "Player 4" ([xbox360/input.md](../../runtime/xbox360/input.md)).
- **Engine**: nothing in the lookup; the controller factory already takes 0 to 3.
- **Game**: each of the 76 loops raised to 4 once its body is checked for two-entry arrays (a `[[midasm_hook]]` with
  `jump_address_on_true` on the loop's branch does it without porting the function by hand), the "other player"
  sites, the link line and its HUD, the portal prompt and how a 3rd figure is taken, the camera framing.
- **Open**: the join code that gives a pad the next free player and stops at two (it runs on A from a pad with no
  player, before "Player 2" is asked for a figure).

## Verdict
Possible in principle: the engine's lookup and controllers take four players, the game wires in two. Large: about 80
functions to review one by one, plus the HUD, the camera and the portal, and nothing a player can use until all of them
hold.
