# Players 3 and 4 in Trap Team

> **Purpose:** how Trap Team gets two more local players, what works and what is left · **Status:** current (2026-12-29) · **Tags:** [Alchemy] [TrapTeam] [V] [?]

Code: [`games/trap-team/trapteam/extra_players.cpp`](../extra_players.cpp) (the hooks and the per-frame step),
[`games/trap-team/trapteam/extra_players.h`](../extra_players.h) (the rules, checked by `TTPlayersTest`), addresses in
[`games/trap-team/trapteam/addresses.h`](../addresses.h). Setting: `[trapteam] four_players` (off by default, ignored online;
`ARKEYAN_FOUR_PLAYERS`, `--four-players`): [settings.md](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/settings.md). The SSA side:
[../../../docs/engines/lux/players.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/lux/players.md).

[V]: seen in scripted four-player runs on macOS (2026-12-21, `level_313_tutorial`, frames and logs). [?]: read in the
script or tested by the unit test only.

## What the player gets
- A third and a fourth controller press A: the game's own portal screen asks that player for a Skylander, and the figure
  put on comes into the level as theirs [V]. B on that screen ("Unjoin Game") drops the player, a figure taken off asks
  again, and the player can join again [V].
- That screen says "PLAYER THREE" or "PLAYER FOUR" in the game's own 3D letters and its text language, where Players
  1 and 2's screens say "PLAYER ONE" or "TWO" (see "Portal screen" below) [V] (English and French; the other
  languages' words are ours, not seen on a disc [?]).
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
- No one walks more than 80 units away from Player 3 or 4, nor they from anyone: the one walking away stops there, as
  the game's tether stops Players 1 and 2 [?]. From 50 apart, the game's link line joins any two players, as it joins
  Players 1 and 2 [V]. Player 3 or 4 left 120 across or 150 up or down from Player 1 is put
  back by Player 1 [V].
- The marker at a character's feet: Player 3's is green with a 3, Player 4's yellow with a 4 [V].
- Chapter Select (pause menu, Player 3's controller) reloads the level, and the four come back together with their
  panels and markers [V].
- Talking to characters: the dialogue's speaker is whoever of 'players playing' pressed the button ('Dialogue Internal
  - Init Dialogue UI'), and closing it takes controllers 3 and 4 (see Menus) [?].
- Difficulty does not follow the number of players: the script's difficulty ('DifficultyTrackerbot', 'Set Segment
  Difficulty') never reads 'players playing', so there is nothing to extend [?].
- A Trap Master's power moment lights Players 3 and 4's Trap Master weapons too [V].
- A scene or a teleporter that puts Players 1 and 2 somewhere else takes Players 3 and 4 along, next to Player 1 [V].
- A purple bounce pad ('JumpPad_Long') throws all four at once; a blue one ('PvP_JumpPad_NORMAL') only whoever is on
  it, as with two players [V].
- A hat's or a soul gem's report, and its confirmation, take any player's A and B [V].
- The launcher's portal screen shows the seats the game's Toy Box sends, Players 3 and 4's included.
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
  A chest that opens fills its 'Controllers' (the pads whose presses open it, 'Player - Gesture - Start Gesture
  Manager') the same way with 'controller 1' and 'controller 2': the hook adds 'controller 3' and '4' there too.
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
  right like the panels. It fades in and out every few seconds, as the game's own does with two players.
- **Markers.** 'Minion - Create Player Marker' (run for each of 'players playing' when more than one plays) checks
  'player num' against 0 then 1 and makes `PlayerMarkerP1` (blue) or `PlayermarkerP2` (red), none else. In the 'check
  value' hook, for 'player num' 2 the first check is made to pass and for 3 the second (the script's program counter,
  `0x8284E2F4`, put back where the check would have jumped from), so Players 3 and 4 get Player 1's and Player 2's
  marker. The next 'set value' on 'C_Scratch 1' (the colour) gets green or yellow (`MarkerColour`), and the third
  'clone' after it (`sub_82270EB0`, the clone at +0x1C) is the number. The marker's parts share one 128x128 picture
  holding the 1 and the 2; the renderer gives the draws standing within 1.6 of Players 3 and 4's numbers (vertex
  constant 4, `d3d/place_swap.h`) a copy of it with a 3 and a 4 drawn over the 1 and the 2
  (`trapteam::markers`, made once from the picture in memory, never shipped) [V].
- **Tether.** 'Camera - Tether - Update' holds the placements 'Minion - Player 1' and 'Minion - Player 2' together
  ('tether horiz dist' 80, 'tether horiz dist warp' 120, 'warp vert dist ground' 150, as Giants). The step holds
  Players 3 and 4's characters ('minion data'.'minion', the object at +0x1C, its place at +0x3C, three floats, y up) to
  Player 1's the same way (`trapteam::Leash`); 'minion data' is a reference, followed to its 'minion'. Player 1 far
  below them (falling, or being put back by the game) pulls no one. Each step, any player whose own walk took them
  past 80 across from Player 3 or 4 (or Player 3 or 4 past 80 from anyone) goes back to their last place
  (`trapteam::HeldBy`); not a move of the game's (`Jumped`), a pad's flight (`Flying`), a character in for less than
  2 s, nor next to a player already out of reach (past 120 across or 150 up or down).
- **The link line** [V] (2026-12-29, scripted runs in level_313). 'Camera - Tether - Update' (once a frame, from
  'Camera - System - Update') draws a line between the characters behind 'Minion - Player 1' and '2' from 'tether horiz
  dist warn' (50) across, and keeps its objects ('tether', 'CoOp connector minion 1', '2' and their glows, 'warning
  mark', 'container') and timers in the camera control, and each player's 'player tether state' and 'player airborn
  state' in its record's 'player cam control data ref'. With Player 3 or 4 in, the macro runs first once for each other
  pair (1-3, 2-3, 1-4, 2-4, 3-4; `trapteam::LinePairs`): the pair in the two placements, its own objects, timers and
  states swapped in, and the game's put back after. A macro returns past its 'use macro' block (`sub_82267B10`: the
  return entry's pc, plus that op's block, plus one); a pair's entry (on the stack at `0x8288CAE4`, 12 bytes: script,
  pc, op) is moved back to an op whose block ends right before the 'use macro', so the script runs it again for the
  next pair; the game's own run comes last. A pair's run skips the macro's warp, rumble, words and icon shutdown
  (`trapteam::LineSkips`): the tether above keeps those distances. While the camera is off, 'Camera - System - Update'
  removes the game's line objects; each pair's go with them (the 'remove' run, `sub_8226EB00`, again with the pair's
  object in the member). A pair one of whose players left runs with Player 1 in both placements until its objects are
  gone. Seen: the three lines to a Player 3 55 from the others, the game's look and timing (its own line is respawned
  about once a second there too), none during a menu; after Player 3 left, the 2-3 and 3-4 objects gone within a second and the 1-4 line kept; the game's own run behaves as with two players.
- **Falls.** A fall ('Portal - Warp Player to Location', then 'Portal - Warp Management') takes the character out of
  the world and brings it back once the delay is over and 'Minions'.count is at most 1, the other player's character
  with two players. With four the count stayed above 1 and Player 1 or 2 never came back, panel gone. In the 'check
  value' hook, the 'Minions'.count check right after the 'combat control data'.'game timer' check sees 1 while two or
  three characters are in (`WarpEntryMinions`) [V].
- **Warps in a row.** The tutorial's first escalator (a ramp that carries a character down) warps a rider who reaches
  its foot back to its top until no one rides it. With two players the tether moves the other player off and it stops;
  with four someone always rides, so all four went round for minutes, the camera jumping. A warp the game asks for a
  player back from one less than 4 s ago (`WarpHeld`) is taken out of 'portal entry control'.'player warp controls'
  before the 'use macro' of 'Portal - Warp Management' that follows it: the rider stays at the foot, as with two
  players. The game's own respawns are otherwise unchanged [V].
- **Prompts** (a chest, a cannon). 'Prompt Internal - Update' goes through 'Minions' near the prompt: it sets the
  placement 'Actor Scratch G1' to one, then 'controller ref' to 'controller 1' for Player 1's character, else
  'controller 2', and reads the button there. The 'set reference' hook (`sub_8227B2F8`; the left path at +0x1C, the
  right at +0x20, each with its items at +0x14) runs the 'controller 2' set with 'controller 3' or '4' when the
  character just set is Player 3's or 4's. The button picture ('Prompt Internal - Set Prompt Visible/Invisible')
  still picks between Players 1 and 2's pads only.
- **Trap Master power.** 'Minion - Guardian Crystal Power - Switch' turns the power on for the characters behind the
  placements 'Minion - Player 1' and 'Minion - Player 2' only; the Trap Master's 'Guardian Crystal Power - Manage' then
  checks its own 'master switch'. When that check fails right after a switch, that switch's next run has Players 3 and
  4's characters in the two placements (+0x1C), put back at the check (`ExtraSwitchCharacters`,
  `NextSwitchForExtras`).
- **Following Player 1.** Player 1 warped by the game (not back from bad ground), or put more than 5 units away in one
  frame by a scene, is followed by Players 3 and 4 once Player 1 has kept its height: each is moved as far as Player 1
  was, at most 6 units from it (`Along`, `Jumped`, `Settled`).
- **Bounce pads.** A pad's 'Movement - Set Velocity' throws two characters at a time. After one, the first character
  rising from within 30 units of a purple pad (objects of vtable `0x820F0430` named 'JumpPad_Long...', found by a heap
  scan) carries the others standing within 30 units of it once it has risen 10 (`OnPadWith`, `RideOffset`); the
  others' own throw is left alone.
- **Portal screen.** The screen's text is a model per player (`3D_Font_Msg_<language>_P1` and `_P2`, Players 1 and
  2 only); Player 3's and 4's clone them. On their screen, the 'use macro' of 'mmsky4 - Handle Unjoin' in 'mmsky4 -
  need toy - update' becomes, once, the menu script's 'mmsky4 - update villain name' (the one that spells a
  Skylander's name with 'UI - Text - 3d - String Create'), given that screen's 'mm seq data' and "PLAYER THREE" or
  "PLAYER FOUR" in the game's text language (+12 of its language object; `PlayerLine`: "JOUEUR TROIS" in French, as
  its "JOUEUR UN") as its name; its letters are made at 'mm text prompt' (the caption) instead of 'mm skylander
  name'. Every op used is checked by name, else the text is a flat panel of ours (`ToyboxSetCaption`). Each frame the
  letters are put on the caption's first line, centred, each its own width (the game's offset of it from the letter
  before) after the one before, grown from the game's size (25) to ours (40): an offset is not scaled with its letter,
  and the first letter's, in the caption's unit, is as much smaller [V] (2026-12-29, "JOUEUR TROIS" and "JOUEUR
  QUATRE"); that line's triangles ("PLAYER ONE" or "TWO", above the widest gap
  in the heights of the first part's mesh, `TopLineFloor`) are folded in the index buffer of each of the caption's
  parts (the lod's +0xB8: the first lines' faces, 24-byte vertices with the height at +8, their dark sides, 28 bytes
  and +12, then the yellow line's), put back when the screen goes (`portal_caption.cpp`).
- **Reports.** From 'UI - Theatrical Report - <what> - Create' to the next 'Camera - Layer - Fade Out', the pad read
  for Player 1 also gets the other players' A and B (`ReportButtons`).

## Not done
- **The save links** 'Assign Object to Player' writes for player 0 and for any other player (`#800000a2`, three
  references each): Players 3 and 4 write over Player 2's [?]. They are read only to clear them when that tag is taken
  off; each figure still saves its own progress [V].
- **The last purple pad** of the first level did not throw the four together in a play test; why is not known.
- Not checked: a respawn after a
  Skylander is knocked out, the rest of the first level (a scripted run does not get
  past its first area), the shared trap for villains, carried items. Doom Challenge: its arena does not start through
  `ARKEYAN_LEVEL` (the loading screen stays), so it was not reached.
- Online: local players only.
