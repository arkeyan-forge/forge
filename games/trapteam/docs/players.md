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
- Panels: Player 3's at the top left, laid out as Player 1's, Player 4's at the top right, as Player 2's [V].
- "Join Game": while Players 1 and 2 play and a controller is free, the game's prompt blinks where the next player's
  panel will be (top left for Player 3, top right for Player 4) [V].
- A figure's first-time nickname dialog, and every menu the game shows for any player, takes Players 3 and 4's
  buttons too [V].
- A fourth Skylander, or a first-time figure's welcome, no longer pushes Player 1's Skylander and panel out to load
  them again [V].
- The camera keeps all four in view: it follows the players' characters, Players 3 and 4's included [V].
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
- **Panels.** The HUD's macros ('UI - HUD - ...', `trapteam::HudMacro`) lay a panel out by the record's 'player' (0
  or 1). The script's 'check value' (`sub_82285C88`, the op in r3, its path at +0x1C) is hooked: inside those macros
  a check on 'player' 2 or 3 sees 0 or 1 (`HudPlayer`), so Player 3's panel is Player 1's and Player 4's is Player
  2's. The panel's root sprite ('hud data'.'hud main container', its object at +0x1C, vtable `0x820F1F78`) has its
  anchor at `+0xAA` (`0x66` bottom left, `0x88` bottom right; screen point and panel point, a nibble each) and its
  height above it at `+0xC0` (a float). The step moves Players 3 and 4's to the top row (`TopAnchor`) and turns the
  height above into a height below (`TopHeight`); it does so again whenever the game lays the panel out again.
- **Menus.** 'Menu - Draw Menu Page' gives a page shown for no controller in particular the active controllers
  'controller 1' and 'controller 2' (an 'add to set' op, `sub_82278A58`: the set at +0x1C, the item at +0x24). With
  four players the hook runs that op twice more with 'controller 3' and 'controller 4' (the script's controllers, vtable
  `0x821094C0`, 0x1C bytes each, in a row), so Players 3 and 4 can close the nickname dialog and the other menus.
- **Streams.** The engine's stream types (made by `sub_82292CD8`; each has its name at +8 and its slots at +0x24) give
  'character' 4 slots, and the script's 'stream load area - char'.'slots available' says the same. With four players
  a fifth Skylander (a first-time figure's welcome) took Player 1's slot and Player 1's Skylander and panel were loaded
  again; both become 6 (`CharacterSlots`). Raising one side only is not enough: the engine's 6 alone still reloads
  Player 1, the script's 6 alone never loads Player 4's [V].
- **Join prompt.** 'Portal UI - Join Prompt - Check Visibility' then 'Portal - Player Interface - Check if Join
  Allowed' shows "Join Game" when the count of 'players playing' is 1 and a connected controller has no record. The
  'use macro' run (`sub_82268AF8`) follows those two macros; the next 'players playing' count check then sees 1 while
  one to three play (`JoinPromptPlayers`). A macro's body runs after its 'use macro' returns, so the hook tracks the
  order of calls instead of a flag around the call. The prompt's place is set by 'set value' (`sub_82284A08`) on
  'portal ui'.'join prompt'.'prompt': after it, while Players 1 and 2 play, the sprite goes to the top left or top
  right like the panels.
- **Tether.** 'Camera - Tether - Update' holds the placements 'Minion - Player 1' and 'Minion - Player 2' together
  ('tether horiz dist' 80, 'tether horiz dist warp' 120, 'warp vert dist ground' 150, as Giants). The step holds
  Players 3 and 4's characters ('minion data'.'minion', the object at +0x1C, its place at +0x3C, three floats, y up) to
  Player 1's the same way (`trapteam::Leash`).

## Not done
- **Badges.** The badge at a character's feet is made by 'Minion - Create Player Marker' for 'player num' 0
  (`PlayerMarkerP1`, blue) or 1 (`PlayermarkerP2`, red), none else: Players 3 and 4 have none. The two are separate
  models with the number in their art; a 3 and a 4 need models or textures of their own.
- **The portal screen's text**: "PLAYER ONE" for Player 3 and "PLAYER TWO" for Player 4 (the game's text has "Player
  1" and "Player 2" only).
- **The save links** 'Assign Object to Player' writes for player 0 and for any other player (`#800000a2`, three
  references each): Players 3 and 4 write over Player 2's [?]. Each figure still saves its own progress [V].
- Not checked: a level change and respawn with four players, the rest of the first level, the shared trap for villains,
  the link line between Players 3 or 4 and the others, difficulty by player count. Doom Challenge: its arena does not
  start through `ARKEYAN_LEVEL` (the loading screen stays), so it was not reached.
- Online: local players only.
