# Lux: local players

> **Purpose:** how Lux finds its local players, and how SSA takes a 3rd and 4th player (#599) · **Status:** current (2026-12-28), static analysis and scripted runs; keys and presents for Players 3 and 4 not tried in a run · **Tags:** [Lux] [SSA]

## How the engine finds a player [Lux]
- **Player i's character**: `sub_82821220` (out r3, index r4) calls `sub_828210D8`, which walks the character list
  (head `0x82AB9C94`) and returns the first character whose controller (+396) is a player's
  (`Character_IsPlayer`, `sub_82206618`) and whose controller's slot 13 returns i. There is no player table and no
  upper bound.
- **The controller**: a human player's is a `PlayerPad` (vtable `0x820B331C`); slot 13 (`sub_822611C0`) returns the
  index at +28. `AIPad` and `RemotePad` return -1 there. The controller factory `sub_826EF920` gives a new `PlayerPad`
  the index the level manager holds at +128 (`LevelManager_Get`, `sub_82808C60`), kept only if it is 0 to 3.
- **That index** is written by `sub_827166A8` (index in r4) before a player's character is built; its retry
  `sub_827190B0` passes the index kept at +156 of the same object.
- **Pads**: four pad records of 252 bytes from `0x82BC8DE8` (`PadButtons` - 148 in `games/spyros-adventure/ssa/addresses.h`); record
  i reads the controller at its +4, set to i at start (`sub_828545B8`). A `PlayerPad` with index p reads record p.
  `sub_82854808` (a r3, b r4, force r5) swaps records a and b, so a pad that joins moves into its player's record: the
  game's player number is not the pad's controller.
- **Who is Player 1** [V] (2027-01-01): at the title, `sub_82805AB0` takes the first pad that presses and swaps its
  record into record 0. With only the second pad pressing, the users of records 0 to 3 went from 0, 1, 2, 3 to 1, 0, 2, 3
  until the end. The Toy Box asks for the player of a pad's user (`game::Adapter::PlayerOfUser`, `games/spyros-adventure/ssa/player_pads.h`).
- **Which figure is whose** [V] (2027-01-01): the order the game reads the figures in, not their slots. The portal
  update `sub_8264A2D0` keeps four slots of its own in the portal object (`0x82C5E980`), each pointing to one of sixteen
  records, one per slot of the portal (1060 bytes each from `0x82C4EFB4`). A figure it has read takes the first free of
  two places (+5032, +5036); the player of a place is at +40 and +44 of the portal manager. With figures on slots 0 and
  1 at the start, slot 1's is read first and is Player 1's. A figure taken off frees its place alone, so the other
  player keeps theirs; two put on at once can go either way. The Toy Box seats each figure with its player
  (`game::Adapter::PlayerOfSlot`, `games/spyros-adventure/ssa/player_pads.h`).
- **Joining** [V] (2026-12-15, three pads): `sub_827E9780` (the portal update, called by `sub_827EB1D8`) looks at the
  four pads; for one with A held it takes the first free player slot of **two** (`cmpwi r30,8` at `0x827E9828`), sets
  that player's bit in the figure table's word at +8 (2 for Player 1, 4 for Player 2) and swaps the pad's record into
  the slot. In a run, pad 3 pressed A, the game asked Player 2 for a figure and pad 3 played Player 2; a pad pressed
  once two play gets nothing.
- **Leaving** [V] (2026-12-15): a player's figure taken off asks that player for a figure again; the question closed
  without one drops the player (`sub_827EE4B8` (table, player, 0) clears the bit). In the run, a third pad then
  pressed A and was swapped into Player 2's record (`sub_82854808` (2, 1, 0)).
- **Spawning**: `sub_827F38F8` first has the figure's character loaded (`sub_827F2E40`: a figure whose character is not
  in the loaded list asks `sub_827DC430` for it and waits in the table's one pending slot, +140 to +152; once loaded,
  `sub_827F3378` writes the figure into the player's word). It queues the player on the table's list at +124 (a node:
  player at +8, a 48-byte place at +12, a byte at +60). `sub_827F3378` (from `sub_827EB1D8`) takes the queue and calls
  `sub_827F2A68` (table r3, player r4, place r5, replace r6). That function needs the figure in the loaded list, keeps
  the player at +136 of the table while it runs, and builds the character with `sub_828220E8`, the player passed down. A
  `PlayerPad` is made with index 0; slot 16 of its vtable (`sub_82251A38`) then writes the player (seen for Player 2:
  index 1, from `0x8281F1B0`: `sub_8281F158` (character, player), the player read from the character's +388, where
  the character build (`sub_8282AB90`) keeps it). The character comes out hidden (`sub_82822738` sets +420 bit 0x200, +424 bit 8 and its
  model's flags); the portal's arrival (`sub_827E5078`, the portal manager's mode 4) plays its effect and shows it at
  the end (`sub_828238A0` clears them). A spawn with player 3 (the figure loaded by hand, table word 3 set for the call)
  builds a character whose `PlayerPad` gets index 3 [V].
- **Pad locks** [V] (2026-12-15): `sub_827F6218` sets a byte per pad record at `0x82B80828` each frame: records 0 and
  1 are locked once their player's figure is in and not queued, records 2 and 3 are always unlocked. While record 0 or
  1 is locked, the pad poll `sub_828989E0` copies an unlocked record to `PadButtons`' copies (`0x82BB6050`, 44 bytes
  each, what joining reads) and then clears its held buttons and sticks, so a controller reading that record sees
  nothing. A record is filled by `sub_82854A20` from the user's pad, each axis through a filter at +16 (set up by
  `sub_82854210` when the pad connects); held buttons at +144, pressed +148, released +152, left stick +156/+160.
- **Players 3 and 4** [V] (2026-12-15, scripted runs; `games/spyros-adventure/ssa/extra_players*.cpp`): indices 2 and 3, pad records 2
  and 3. A pad on an unlocked record 2 or 3 pressing A (its copy at `0x82BB6050`) joins **through Player 2's slot**:
  Player 2's figure word (ft+4), place (ft+60), block (ft+189) and the portal manager's +36/+188 are set aside, Player
  2's controller reads the joining pad's record and the joining pad takes record 1. The game then asks "Player 2" for a
  figure by itself (the portal screen, the game waiting) and Player 2's line is changed to Player 3's or 4's
  (`player_text.h`). The next figure that no place holds (`sub_82645278`; Players 3 and 4's slots masked through the
  portal object's +5060 word so a later figure is seen) is reported placed on place 1 (`sub_827E2768` (pm, place,
  figure): its key is the held slot's; `sub_827E24E8` (pm, place, figure, key pointer) reports one taken off): the game
  loads it, spawns it as player 1 and plays the whole arrival (about 5 s). Then the character's `PlayerPad` (+28) and
  its own player number (+388, 1 from the spawn: Player 2's attacks reached Player 3, #674) get the player's index,
  and Player 2 everything back. A figure taken off (its portal slot empty) is reported taken off from
  place 1 with the character back on index 1: the game hides it and asks again; a new figure replaces the character,
  backing out (pad bit 0x80, the right stick's click) drops the player. The arrival effect's per-player record
  (`0x82C59660` + 17120 + 32p) holds lists the arrival links into: restoring it byte for byte crashed the next figure
  change (`sub_828F3FD0` clears it for every new figure). A character's position is at +556 (x, y, z). After a
  level change a player whose character is gone (`sub_82821220` no longer finds it) has its figure reported placed
  again the same way, once the game lets the players move [V] (2026-12-16): during the new level's opening talk Player
  2's character is not where Player 2 starts, so a respawn then came in far from the others. The game holds the players
  while the level manager's +80 is set or its +116 is above 0 (what the controllers check before reading a stick).
- **The camera** [V] (2026-12-15): it follows `lux::PlayerCentroid`'s entity (`0x82C4D8B4`; its component `0x82C4D8BC`),
  whose targets are a list (component +60/+64, the count at +132) with no bound: every character built with a
  `PlayerPad` joins it (`sub_8282AB90` calls `sub_827ECE28` when `Character_IsPlayer`). In a run the count went 1, 2, 3,
  4 as Players 2 to 4 came in and the zoom (`0x82AD4020`) widened from about 4.5 to 10 as they spread: Players 3 and 4
  are framed with no change. Two targets get a weighted point (`0x827EDAD4`), more the plain mean. The pull back when
  players drift apart (`sub_827EF120`, from `0x828266A8`) and the link line (`sub_827EEA08`) take players 0 and 1 by
  number (below, the co-op pull and the tether); the P1/P2 markers and links are instances made for two (`sub_827F15F8`, handles in 16-byte tables at
  `0x82C4D8C4`, `0x82C4D8D4`, `0x82C4D8E4`, side by side).
- **The HUD** [V] (2026-12-16, scripted runs): the UI library has no widget copy (`UIForm`, vtable
  `0x820B8778`, holds lists pointing into itself). The UI manager (`0x82C590B0`) has nine scene slots at +368;
  `sub_82684878` (manager, slot) builds a slot's scene from the UI file, so building scene 0's file node into the free
  slot 1 (a midasm hook on the id compare at `0x82684968`) gives a second HUD. A widget is drawn because its group is
  active in a visible scene (`sub_826807F0`); a group's matrix (+48, translation +96/+100, used when +43 is set) moves
  the whole group, and the game never sets it on the HUD. `sub_826D2070` (the panel update) cannot take player 2 or 3
  (its arrays overlap), but can run with slot 0 or 1 on a scratch copy of `UIHUDMenu`'s state, `sub_82821220` redirected
  to the real player during the call and the figure table's word and 32-byte nickname for that slot swapped in. Done
  so: right after the game builds its HUD in slot 0, a second build becomes the game's and the first stays in slot 1,
  its two panel groups moved up 290. The game never updates the spare's animated widgets: the coin animation it plays
  there when gold is taken (`sub_826BBBE0` plays `0x3A57B2C5` and `0xA35EE37F` on Players 1 and 2's panels) is moved
  on by calling the widget update (`sub_826810A0`) for each of its widgets whose time (+640) stood still.
- **HUD position** (`[ssa] hud_edge`, `games/spyros-adventure/ssa/hud_edge.h`): every HUD update writes each panel group's translation,
  its place (Players 3 and 4's raised 290) moved toward its corner by the slider, only when it differs. The panels'
  edges at their place [V] (2026-12-19, their widgets' model boxes): Player 1's left -335.7, Player 2's right 336.5,
  bottom -193.6, top -91.6, in units of a 480-high screen (frame edges +-426.7, +-240); the group matrices are identity
  and their dirty flag clear in play. Off (0) in online play: the matrices sit in the guest heap both computers hash.
- **The level manager's figures** (`sub_82808C60`, `0x82CA3700`): every figure the game knows (from the save, not only
  those on the portal; a list at +40, the id at +20 of a node) and the figures whose character is loaded (a list at +64,
  the id at +8). The figure arriving on the portal is at +68 of the portal manager.
- **A third figure** [V] (2026-12-15): `sub_82645278` (the portal object `0x82C5E980`) returns a figure on the portal
  that none of its three held places (+5032, +5036, +5040) holds, 0 when there is none. The portal update keeps it at
  +228 of the portal manager; the same answer the next frame shows "too many figures" (a HUD message, text hash
  `0xCE3BDD24`), which stays until the figure is taken off.
- **The figure table** (`sub_82206F48`, `0x82C58DB0`): Player 1's figure at +0, Player 2's at +4, the players' bits at
  +8, then a 48-byte block per player from +12 (Player 2's ends at +108, where two lists start): there is no room for a
  third player. `sub_827F38F8` (table r3, player r4, figure r5) sets a player's figure; player 2 there is the magic
  item (`sub_827F7480`, next to the loader of `global\magicitemsetting.lxb`), not a third player.
- **The portal manager** (the prompt object `0x82C569B0`, updated by `sub_827E9780`): the player of each of the two
  figure positions at +40 and +44 (0 or 1; the other position gets the other player), the player asked for a figure at
  +72 (-1: none), two bytes per player at +192 and +194; index 2 is the magic item all through. The HUD (+3260 of
  `sub_82204058`'s object) has one panel per player at +96 and +100.
- **Pads and profiles**: `sub_828989E0` polls four pads (`PadButtons`, `PadCount` in `games/spyros-adventure/ssa/addresses.h`); four
  `lux::LocalPlayer` records of 80 bytes (+4816 of the object `sub_82800640` returns) hold the signed-in users.

## What else reads two players [SSA]
Each handled in `games/spyros-adventure/ssa/extra_players*.cpp` (join and play; `_hud`, `_rings`, `_figure`) [V] (2026-12-16, scripted runs unless said):
- **46 loops** over the players that stop at 2 run on for Players 3 and 4 (`[[midasm_hook]] SsaPlayersLoop` on each
  loop's closing branch, `config/SSA.toml`): those whose index only feeds `sub_82821220`. Loops keeping a record per
  player (`sub_828EEA78`: two positions some effects read) are left at two: raising it overran the record.
- **The pause menu and the stats screen** (Start, Back): opened by `sub_826D8448`, the in-play input, which loops over
  pad records 0 and 1 (the record's index is the player it looks up), then opens the menu for the pad `1 << index`.
  One of the 46 loops; the UI's own button actions (a page's +1256 list, read for the pads in its +1324 mask) do not
  open them. The menu keeps the player at +8800 (+8872 for the Skylander screen) of the game object and reads the
  figure table and the figure models (`sub_8220FBF0`, a model list per slot at +17124 + 32 * slot), both for Players 1
  and 2 only; player 2 there is the magic item. While a function reading +8800 or +8872 runs for Player 3 or 4
  (`games/spyros-adventure/ssa/extra_players_menu.cpp`), the player is the slot whose model list holds its character's model (slot 1,
  the one they join through, when neither does: a paused game loads no model), with its figure, nickname and
  character standing in. [V] (2026-12-17, scripted runs: Player 3's Start and Back open the menus read by Player 3's
  pad, B closes them, and the Skylander screen shows Player 3's Skylander, name and model; Player 1's unchanged).
- **The action button** (talk, cannons): `sub_8278AFD0` keeps the two players' positions in a two-entry buffer, so
  while it runs `sub_82821220` answers players 0 and 1 with whichever of Players 1 and 3 (and 2 and 4) presses the
  button within reach, else the nearer.
- **Dialogs** (a soul gem, a treasure, a hat found): their "Continue" reads Players 1 and 2's records only; while the
  game holds the players, Players 3 and 4's pressed buttons are added to those records after the pad poll.
- **Their own figures**: a character's data handler (`lux::SpyroPlayerDataHandler`) loads and saves through its
  player's portal place (+40/+44 of the portal manager, place 0 for none), so Players 3 and 4 had Player 2's figure.
  While a handler of theirs runs, the toy accessors (`sub_82645800`, `sub_826456D8`, `sub_82649D58`, `sub_82649F30`)
  take place 0 as their figure's slot.
- **Rings**: two more `PlayerIdentifier_<n>_Instance` prefabs, made and placed as the game's (`sub_827F15F8`,
  `sub_827F0540`), drawn with a texture of their own (green 3, yellow 4; `games/spyros-adventure/ssa/player_ring.h`) swapped into the
  shared material for their draws only.
- **Keys and presents** (static analysis only): the carried item's reach check `sub_8272FD38` asks Players 3 and 4
  after 1 and 2; a present's two places take Player 3 as Player 1 and Player 4 as Player 2.
- **Shared pickups** (`share_pickups`, on by default): the game gives a coin, a food or an experience orb
  (`sub_8273B3D8`: type +448, amount +452) to the player who takes it only, in two-player games too. Every other player
  gets the same amount (gold `sub_8275A440`, experience `sub_8275A550`, health `sub_82826C20`), as from Swap Force on.
- **Difficulty** does not change with the number of players: no code found reads it for enemies or damage. The only
  two-player events, `EventTransfer1Pto2P`, `EventTransfer2Pto1P` and `EventBorn2P`, move the HUD and place Player
  2's character.

## Where SSA stops at two [SSA]
From a scan of every call to `sub_82821220` (about 930 calls in 312 functions). The scan reads the instruction that sets
r4 and the compares made on that register, so the counts are close, not exact:
- 162 calls in 76 functions loop over the players and stop at 2: `PlayerInvincibleTrigger` (`sub_827902A8`), the
  elemental gates (`sub_82754D20`), and so on.
- 511 calls in 137 functions ask for player 0 or 1 by number.
- "The other player", `(i + 1) % 2` or `1 - i`: 4 calls in 3 functions (`sub_82943C08` twice, `sub_8297A678` near the
  cannon's reticle, `sub_82782090`), and `sub_827EC4A0` (the place a new figure's character comes in, from the figure
  setter `sub_827F38F8`, which Players 3 and 4 reach through Player 2's slot). `sub_82821220` finds a player by its
  controller's index: -1 matches only a player character with no controller, -2 none, so for Players 3 and 4 these
  find no other player [V] (2026-12-17, static analysis).
- `lux::PlayerCentroid` (vtable `0x820AB908`): the point between the players and the line drawn between them when they
  drift apart. Its setup `sub_827F15F8` builds `PlayerLink_%d_Instance` and `PlayerIdentifier_%d_Instance` for two.
- The portal prompt knows Player 1 and Player 2 only ([ssa_portal_prompt.h](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/ssa_portal_prompt.h)).

## The co-op pull, and the tether [SSA]
`sub_827EF120` (each frame, dt f1, from `0x828266A8`) keeps the level's `SpyroCoopTeleport` points (a list at
`0x82AC7BBC`) and pulls Players 1 and 2 together: when they are farther apart across (x, y of the character's node
+52) than the camera's reach (`0x82C4DAA8` +384) plus a margin (26.5 in level_027), or more than 15 apart in height
(z), it picks one (`sub_827EBFD0`) and sets its character's state `0xE23ED288` (`sub_82205E20`), which brings it back
towards the other. Not in a cinematic (`sub_828084C0`), not paused, and not with +424's 0x40000000 or +428's bit 0
set on either. It never looks at Players 3 and 4. Across, the camera's edge stops a walker some 24 from the others in
level_027 [V] (2026-12-28: Player 4 walking away stopped 24.3 from Player 1, the zoom at 20), so its height test is
the one that acts there.

The link line (`sub_827EEA08`, each frame, r3 the `PlayerCentroid` component) is drawn immediately on each call (a
4-vertex primitive, `sub_82903290` to `sub_82903910`), from 18 across (`0x82C4DAA8` +396), fading in to 22 (+412,
+416), with a glow at both players' feet from 18 (+388, +392). Its end then sets the fade of the two `PlayerLink`
instances made by `sub_827F15F8` (the table at `0x82C4D8D4`). With Player 3 or 4 in, it is called again first for
every other pair (1-3, 2-3, 1-4, 2-4, 3-4), the two standing in for Players 1 and 2, then the game's own call, so the
instances keep Players 1 and 2's fade. Every pair has the game's distances: its line starts at 18 and is fully drawn
at 22, before the tether holds the two at 23. [V] (2026-12-29, a scripted run in level_027: Player 4 walking away
stopped 23.1 from Player 3 and 21.3 from Player 2 with a line to each, none to Player 1, 18.0 away.)

With Player 3 or 4 in, a tether holds the four together without pulling anyone along (as Swap Force's;
[tether.h](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/tether.h), run after `sub_827EF120`); with two players nothing changes:
- A player's own move that takes them past 23 across from another (any pair with Player 3 or 4) is undone: the last x
  and y written back to the node, the body stopped (`sub_82146E08`), as the edge guard does. Moving closer is never
  held. Players 1 and 2 keep the game's pull between them. [V] (2026-12-28, scripted runs in level_027, the
  stop then at 20: Player 4 walking away stopped 20.0 from Player 2, Player 1 walking away from Player 4 stopped 20.2
  from it; nobody else moved)
- Player 3 or 4 farther than 40 across, or 15 up or down, from everyone is put 1.5 from the nearest player, 1 above
  [V] (2026-12-28: Player 3 moved 60 away by a test hook was put back by Player 2 the next frame); so is one whose pad
  sat idle 5 s while holding someone back [V] (2026-12-28: idle Player 4 holding Player 1 put by Player 1, who walked
  on).
- A move of the game's (a step over 3 and faster than 60 a second: a warp, a respawn, a scene) is never held, and
  Player 3 or 4 it leaves past 23 from Players 1 and 2 follows them; a hero more than 6 above where it last moved
  slowly up or down flies (a launch) until level for 0.25 s, neither held nor holding [?] (not reached by script).
- Not for 1 s after a character appears, nor while it is hidden (+420 0x200, its arrival), on its way back, or its
  movement given to something else (+1082 of +408 at 0); not in a cinematic, paused (the menus) or while the game
  holds the players (the level manager's +80 or +116), and 1 s after.
- The camera frames the four as before [V] (2026-12-28: the zoom went from 6 to 14 and back as Player 4 and Player 1
  moved apart and were put together).

## The edge guard, and a trapped hero [SSA]
`sub_826EC840` and `sub_826EC180` (r3: the movement component, character +408) keep a hero from walking off an edge.
Each casts a ray down from the hero; when it finds no ground the hero may stand on, it writes the last allowed x and y
(+836, +840) back into the entity (+52, +56), keeps the current z, and stops the body. +832 is 1 on such a step, +908
is the height above the ground found. +1082 at 0 turns the guard off (a ride, a script).

A hero that sank between a wall and a steep slope is below the ground there: the ray finds none, or one far below, at
the last allowed place too, so every step is undone whatever the stick does. The original has this at 30 as well; the
shorter physics step at 60 FPS gets there from more places (#728; `level_006`, near (-127.7, 153.2, 8.6): +836 and +840
frozen and +908 near 169 for 8 s).

[trapped_hero.cpp](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/trapped_hero.cpp) looks after each physics step (`sub_8283FF28`). When the guard
has undone steps for 1 s with the stick held, 0.4 s of it the other way, the hero within 1 unit and touching scenery
only, it puts the hero back at the last place on flat ground it walked away from (by 1 unit), and logs `[players]
Player N was stuck at ...`. It uses guest state and the step's dt only, so both sides of an online game do it on the
same step.

## Left
- The loops not raised (per-player records).
