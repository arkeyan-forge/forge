# Players 3 and 4 in Trap Team

> **Purpose:** how Trap Team gets two more local players, what works and what is left · **Status:** current (2026-12-21) · **Tags:** [Alchemy] [TrapTeam] [V] [?]

Code: [`games/trapteam/extra_players.cpp`](../extra_players.cpp) (the hooks and the per-frame step),
[`games/trapteam/extra_players.h`](../extra_players.h) (the rules, checked by `TTPlayersTest`), addresses in
[`games/trapteam/addresses.h`](../addresses.h). Setting: `[trapteam] four_players` (off by default, ignored online;
`ARKEYAN_FOUR_PLAYERS`, `--four-players`): [settings.md](../../../docs/getting-started/settings.md). The SSA side:
[../../../docs/engines/lux/players.md](../../../docs/engines/lux/players.md).

[V]: seen in scripted four-player runs on macOS (2026-12-21, `level_313_tutorial`, frames and logs). [?]: read in the
script or tested by the unit test only.

## What the player gets
- A third and a fourth controller press A: the game's own portal screen asks that player for a Skylander, and the figure
  put on comes into the level as theirs [V]. B on that screen ("Unjoin Game") drops the player, a figure taken off asks
  again, and the player can join again [V].
- Each player's figure is loaded and written back [V] (the game saves per figure: 'portal save control'.'toys').
- Panels: Player 3's above Player 1's (bottom left), Player 4's above Player 2's (bottom right) [V].
- The pause menu (Start) and Skylander Stats (Back) open from any player's controller, Skylander Stats with that
  player's own Skylander [V].
- Gold is shared: the script gives a pickup to every player playing ('Level - Loot - Player Award Loot' loops over
  'players playing'), so Trap Team needs no `share_pickups` [?].
- Players 3 and 4 are held near Player 1 as the tether holds Players 1 and 2: they stop 80 units away and are put back
  by Player 1 when left 120 across or 150 up or down [?] (the scripted runs never got that far apart).
- The Toy Box gives Players 3 and 4 their seats (the adapter's `LocalPlayers`: 4).

## How it works
The game's logic is the global level script over a list of player records ('portal player interface'.'players',
'Portal - Player Data'). Nothing is translated or patched.
- **Records.** `/character/init_setup.bld` sets the list's count to the shared constant 2, then gives each record its
  number, tint and controller: its branches already cover controllers 3 and 4 (pads 2 to 4 are `A0076C08`,
  `A0076E2C`, `A0077050`, 0x224 apart), and the sets keep room for four. The list resize (`sub_822775D8`, r3 where the
  count is, r4 the list) is asked for 4 when it makes 'Portal - Player Data' records in an empty list; the constant is
  put back after. 'Portal - Player Interface - Join/Unjoin Player' then takes the first free record for a pad that
  presses A, so a player's number is the order of joining [V].
- **Characters.** The portal takes as many characters as players playing, capped by the mode's 'operation params'.'max
  minion tags' (2 in the story; 'Portal - Manager - Tag Manager - Update'): past it the third figure is refused as "too
  many". The step (after each user's pad read, `sub_82591450`, on the game thread) makes that 2 a 4. 'portal player
  interface' is found once by a heap scan on a thread of its own.
- **Panels.** 'UI - HUD - Player HUD - Create' picks the panel's corner from the record's 'player': 6 (bottom left),
  8 (bottom right) for 1, so Players 3 and 4's are made at Player 1's place. The panel's root sprite ('hud data'.'hud
  main container', its object at +0x1C, vtable `0x820F1F78`) has its corner at `+0xAA` (`0x66` bottom left, `0x88`
  bottom right) and its height above it at `+0xC0` (a float). The step raises Players 3 and 4's by 150 and moves
  Player 4's to the bottom right, which also lays its parts out as Player 2's; it moves a panel again whenever its
  height is not the one it set (the game laid it out again).
- **Tether.** 'Camera - Tether - Update' holds the placements 'Minion - Player 1' and 'Minion - Player 2' together
  ('tether horiz dist' 80, 'tether horiz dist warp' 120, 'warp vert dist ground' 150, as Giants). The step holds
  Players 3 and 4's characters ('minion data'.'minion', the object at +0x1C, its place at +0x3C, three floats, y up) to
  Player 1's the same way (`trapteam::Leash`).

## Not done
- **Badges.** The "1P"/"2P" badge over a character is made by 'Minion - Create Player Marker' for 'player num' 0
  (`PlayerMarkerP1`, blue) or 1 (`PlayermarkerP2`, red), none else: Players 3 and 4 have no badge. The parameter is
  not read through `ScriptVariable_Get` (macro parameters and member paths are resolved elsewhere), and the macro's
  variables that are read through it come after the choice; a green 3 and a yellow 4 also need their own texture.
- **The portal screen's text**: "PLAYER ONE" for Player 3 and "PLAYER TWO" for Player 4.
- **"Press A to join"** for Players 3 and 4 (the game shows none of its own for them).
- **A figure's first-time nickname dialog** for Player 4's figure is closed by Player 1's A only, not Player 4's.
- **The save links** 'Assign Object to Player' writes for player 0 and for any other player (`#800000a2`, three
  references each): Players 3 and 4 write over Player 2's [?]. Each figure still saves its own progress [V].
- Not checked: a level change and respawn with four players, the rest of the first level, the shared trap for villains,
  Doom Challenge, the link line between Players 3 or 4 and the others, the camera when the players spread out.
- Online: local players only.
