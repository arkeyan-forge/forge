# Players 3 and 4 in Swap Force

> **Purpose:** how Swap Force gets two more local players, what works and what is left · **Status:** current (2026-12-23) · **Tags:** [Alchemy] [SwapForce] [V] [?]

Code: [`games/swapforce/extra_players.cpp`](../extra_players.cpp) (the hooks and the per-frame step),
[`games/swapforce/extra_players.h`](../extra_players.h) (the rules, checked by `SFPlayersTest`), addresses in
[`games/swapforce/addresses.h`](../addresses.h); the panels: [`runtime/host/player_panels.h`](../../../runtime/host/player_panels.h)
(checked by `ArkeyanPlayerPanelsTest`) drawn by the Toy Box overlay. Setting: `[swapforce] four_players` (off by
default, ignored online; `ARKEYAN_FOUR_PLAYERS`, `--four-players`): [settings.md](../../../docs/getting-started/settings.md).
The SSA side: [../../../docs/engines/lux/players.md](../../../docs/engines/lux/players.md).

[V]: seen in scripted four-player runs on macOS (2026-12-22, `barrens/brn1`, frames and logs). [?]: read in the code
only, or tested with a call made by hand.

## What the player gets
- A third or fourth controller presses A while Players 1 and 2 play: the game's own portal screen opens for that
  player, "Player 3: PLEASE PLACE YOUR SKYLANDER on the PORTAL OF POWER" (or 4), the Toy Box opens on their seat,
  driven by their controller; the figure put on gets the game's arrival (its name and intro) and comes in by Player 1
  [V] (2026-12-23: Jade Fire Bomb for Player 3, Trap Rise for Player 4). Their X ("Unjoin Game") or B on that screen
  cancels the join, and they can join again [V]; Player 2's X does not close it [V]. Lifting the figure takes their Skylander out and opens their
  portal screen again; another figure brings them back [V]. Lifted during their own magic moment, the moment
  ends first, then their portal screen opens [V] (2026-12-26: it crashed the game before). Swappers are allowed, with their panel showing the swapper's name [V].
- Each player's own Skylander loads, plays and is written back to its figure: its experience and gold load into the
  player's own counters, and the figure is saved as Players 1 and 2's are [V] (the portal writes slot 2; 2026-12-26:
  experience and gold gained in the level reach the figure, level 1 to 3 on Player 3's, written with the next portal
  change as Players 1 and 2's).
- A Skylander of Player 3 or 4 out of health (no "alive" flag at +0x2A1, health at +0x324 at 0 or less, the game's
  test for Players 1 and 2 in `sub_829C2888`) lies 3 s, then is taken out and their portal screen asks for a figure
  again [V] (health set to 0 by hand: the game's damage path was not reached by script).
- A level change drops Players 3 and 4 with the others and spawns them again at the next level's start [V]; their
  Skylander's attacks work in the next zone [V] (2026-12-27: Player 3's Trigger Happy firing in the tutorial's second
  zone crashed the game before).
- Player 3 or 4 fallen off the level comes back as Players 1 and 2 do, by the game's own respawn on their last safe
  ground [V] (2026-12-27: Player 3 pushed off the tutorial's island, back on it 3 s later, no put-back); put back by
  the nearest player only when that respawn does not bring them back.
- The game's own HUD for each: Player 3's at the top left (laid out as Player 1's), Player 4's at the top right (as
  Player 2's), with that player's portrait, element icons, name, health, level and gold [V] (2026-12-22: Jade Fire
  Bomb and Trap Rise beside Blast Jet and Stink Kraken; 2026-12-26: the level their own, read through `sub_8298D2E8`,
  not Player 1's; 2026-12-27: still theirs after a zone change, and the experience bar theirs, 60 % at level 3).
  A hit shakes only the hit player's HUD [?] (the copies no longer get Players 1 and 2's shakes; not seen on screen). While a controller is free, the game's blinking "(A) JOIN" where that player's
  HUD comes [V]; while waiting for a figure, a panel of ours, "Place a Skylander on the portal" [V]. Hidden in
  cutscenes and menus [?] (the HUD copies; the panel [V]).
- The pause menu (Start) and the Skylander screen (Back) open from Players 3 and 4's controllers, the Skylander screen
  and its Stats with that player's own Skylander; the menus answer that controller [V].
- Talking to characters and using objects: Player 3 or 4 near one, with Players 1 and 2 out of its reach, gets it;
  the game records them as the player who used it [V] (one object in `brn1`; its effect on screen not checked).
- Players 3 and 4 pick up experience orbs, gold and food themselves [V] (2026-12-23: in `brn1`, gold Player 4 picked up
  reached all four counters).
- Experience orbs, gold and food: Players 1 and 2 each get the whole value (the game's own share); Players 3 and 4,
  alive, get it too (experience [V], an award made by hand: Player 3 got the 500 Player 1 got; gold [V], the
  tutorial: Players 2, 3 and 4 at 34 each; food [?]).
- Players 3 and 4 stand upright and turn as they walk, swappers and two players' crossed halves too (Jade Fire Bomb and
  Stink Kraken) [V] (2026-12-23: their rotation stays level in `brn1` and the tutorial).
- Players 3 and 4 arrive behind Player 1 on its floor, the tutorial ship's moving deck too [V].
- A tether holds the four together without pulling anyone along: a player walking 900 units away across from Player 3
  or 4 (or Player 3 or 4 from anyone) stops there [?] (2026-12-26: widened from 450 [V], not measured again). Players 1 and 2
  keep the game's own tether between them. Player 3 or 4 is put back by the nearest player only when lost (past 1300
  across or 1000 up or down from everyone: a fall, a lift that took the others; a flying Player 1 hovers some 400 up)
  [V], or when their controller sat idle 5 s while holding someone back [V] (2026-12-25: idle Player 3 brought to
  Player 1 after 5 s). The game's own co-op tether also puts a far-off Player 3 back by Player 1 [V]. A move the game
  makes (a scene, a warp, a respawn) is never held, and Player 3 or 4 it leaves past 900 from Players 1 and 2 follows
  [V] (2026-12-25: Players 1 and 2 moved 500 along the tutorial ship's deck by a test hook, Player 3 put by Player 1;
  no scene reached by script). A jump is held as a walk [V] (2026-12-25: Player 1 jumping while walking off stopped
  at 461); a hero carried well above a jump (a launch pad) is left alone until it lands [?] (no pad reached). The
  tether waits while a menu is open, and a second after.
- Story mode only: in Battle Mode and the other arena modes, the Swap Zones and the lock puzzles (the game mode's
  flags, `ModeTakesFour`), no one joins and Players 3 and 4 do not spawn; they come back in Story mode [?].
- The Toy Box gives Players 3 and 4 their seats (the adapter's `LocalPlayers`: 4).
- A ring at each player's feet while Player 3 or 4 plays: Player 3's green, Player 4's yellow, beside Player 1's blue
  and Player 2's red [V] (2026-12-24, four Trigger Happy), with the numbers 3 and 4 [V] (2026-12-25: the 4 read on
  screen; the 3 checked on the ring's model taken from a run, too small to read in a screenshot). A ring goes to the
  nearest of the four heroes across, so it stays its player's under a jump or a fast walk [?] (2026-12-26: the four
  rings right in a run; the doubled 1 and 2 the owner saw were not reproduced).
- Players 3 and 4 wear their figure's hat in the level, as Players 1 and 2 [V] (2026-12-26: the Springtime hat
  for Players 3 and 4, and Player 2 without one keeps none); the Skylander screen's Hats page is theirs [V].
- The Skylander screen's Upgrades page of Player 3 or 4 shows their own Skylander's, a swapper's two halves too [V]
  (2026-12-26: Stink Shift's Skunk-Fu Stars and Ethereal Shift for Player 3 beside Player 1's Blast Jet).
- A Swap Zone opened by Player 3 or 4 starts its challenge [V] (2026-12-26: Player 3's Blast Jet at `brn1`'s Rocket
  zone, where it stopped the game before). Players 1 and 2 are not held during it as the other player is in two-player
  play (see "Not done").
- Players 3 and 4 jump and land as Players 1 and 2 do [V] (2026-12-24: Player 3 rises and lands with Player 1, no put
  back after the jump).
- Four swappers and a fifth figure no longer run out of memory [V] (2026-12-24: a swap of Player 1's figure, then the
  tutorial's second part and the Turbo Zones loaded).
- Objects the game gives players only: the tutorial's cannon takes Player 3's presses (RT) with Player 1 400 away [V];
  a chest mashed open by Player 3 or 4 [V] (2026-12-27: the tutorial's chest by Player 3, its gold to all four), a
  crank turned by Player 3 or 4 [?] (`brn1`'s cranks start for Player 3 by script, their turn could not be told
  from a screenshot, Player 2's neither) and an elemental gate [?] were not reached. While a chest opens, all four
  are held, as Players 1 and 2 are [V].

## How it works
The game knows two players: its player system (`0x83209B18`) keeps two hero handles (+0x94, +0x98), and most per-player
code checks `0 <= player < 2`. Player numbers 2 and 3 are Players 3 and 4.
- **Portal screen.** The game's CMagicMoment (`0x83131BE0`) is asked for a player through `sub_829B8970` (mm, reason,
  player), which sets the player (+0x148) and starts its states. It keeps per-player arrays of two (positions at
  +0xB8, facings at +0xD0, bytes at +0x15, words at +0x38...): asked for player 2, it wrote over its reason, an event
  handle and a pointer, and crashed. So it is asked for Player 2's index (1), and while it runs for Player 3 or 4
  (`ScreenFor`), its functions' calls that pass that player on (`ScreenCode`, the return address in one of its
  functions) get 2 or 3: the portal and player lookups, the join manager (which refuses 2 and 3, so Player 2's seat is
  not touched), set-character (ours: the claimed entry spawned as below) and the hero lookup. Its "Player N" label
  (`sub_82B07BE8`, "Player 1" or "Player 2" only) is written again with the localized "Player %d". Its "Unjoin Game"
  listens to Player 2's controller: the step runs it (`sub_829C8AE0`) on Player 3 or 4's X or B, the press from
  Player 2's controller is turned away, and the player it keeps to ask back next (+0x21C, Player 2's index) is
  cleared. The adapter reports the screen's prompt as Player 3's or 4's (`sfplayers::ScreenPlayer`).
- **Join and spawn.** The step (after the controller manager's poll, `sub_8251FCC8`) reads every controller. A join
  opens the portal screen (above); the figure's entry comes with its owner set to 2 or 3, loads the character into a
  character manager slot of the player's own, and spawns it as set-character spawns a figure swapped in
  (`sub_829BB940`): the game's spawn (`sub_829B6D88`) at its place and rotation, the activation (`sub_82A755D0`), the
  hero's placement (vtable +0x7C, `sub_82988E38`: position through +0x54, rotation through +0x78) and its end
  (`sub_82A83278`). The place is 40 units behind Player 1 and 150 up (`sfplayers::Behind`; the game holds Player 2's
  arriving hero as high), the rotation level with Player 1's facing. Placed through +0x78 alone, which is the rotation
  setter, a hero got its position as angles: it lay on its side at the world's origin, under the level, its moves
  thrown upward or downward. On the tutorial ship the new hero still falls through the deck into the hold, 500 below,
  once the portal screen lets it go; standing there, 300 or more below the lower of Players 1 and 2, it is placed
  behind Player 1 again, where it stays (`CheckLanding`, twice at most in its first 20 s). At a level's start it
  spawns from the step instead, behind Player 1 (the level start runs on the loading thread, where a placement
  crashed). The spawn leaves a hero hidden (`sub_829612B8`, hero, 0): the portal screen shows its own when it ends
  (`sub_829B1D88`), the level start Players 1 and 2's; one spawned without the portal screen (a level's start, a
  figure placed while waiting) is shown by the step (2026-12-24: after the tutorial's second zone, Players 3 and 4
  were in play but not drawn). The handle is kept
  here; the game's per-player lookups (controller, heroes, name) answer for 2 and 3.
- **Swappers.** A swapper's halves come one tag at a time, and the game pairs them (`sub_82A9EBB8`, inside the tag
  change `sub_82AA5608`) from the portal's tags that are in no listed entry, only while the list holds fewer than two
  entries. While a join waits, the other players' entries are taken out of the list and their tags out of the tag list
  with them: with the tags left in, the game paired Player 1's halves again into an entry of nobody's, its check of
  each entry's toys (`sub_82A97480`) then took Player 1's entry from them, and the game said Player 1 had too many
  Skylanders. The figure is claimed once no tag changed for 1 s (`ClaimSettle`), so both halves are in its entry. A
  swapper's entry is named "Shapeshifter": its panel takes the name from the halves' toy types (tag +8, +0xC).
- **Memory.** Players 3 and 4's character sounds go to MP_SOUND (heap 0x33, 3.5 MB; Players 1 and 2 have sound heaps of
  their own); three swappers and a figure ran it out (the game's green out-of-memory screen). With four players it is
  made 3.5 MB larger, and so is the main pool it comes from (`sub_82B0AA30` sets its 170 MB): the console's system
  reserve is free here. Their figures' art goes to the physical pool (pool 10, 247 MB, made at boot by `sub_82426790`
  from XPhysicalAlloc): four swappers and a fifth figure ran it out at a level change (19 KB free, a 92 KB block asked).
  With four players it is made 32 MB larger (`ExtraPoolBytes`); the console's 512 MB of physical memory then peaks at
  492 MB with four swappers in.
- **Players' heaps.** Players 3 and 4's heroes live in heaps of their own (0x2C, 0x2D), and the game tells a player's
  hero by its heap: the heap id of the hero's memory pool (`sub_82B0CF70`) within the players' heaps, 0x42 to 0x4B
  (three tests, at `0x829973F0`, `0x82A1CC38` and `0x82C4CF3C`, a native the scripts call). Elsewhere a hero is not a
  player's: its behaviour handlers marked `_playerOnly` are left out when it is made (`sub_82A1C988` passes the test
  to `sub_82AAEB70`): the ground detection (CDetectGroundHandler, whose air step `sub_82AB5838` ends a fall), the
  take-hit logic and immunity, the respawn history, a button listener. Without the ground detection a jump never
  ended: the stuck-falling check (`sub_82A4A828`) lifted the hero 150 and dropped it again. At those three tests only,
  Players 3 and 4's hero heaps answer as Player 2's (0x43) and their halves' heaps as the slot ids they stand for.
- **Counters.** The game state holds four per-player counter blocks and fills two; Players 3 and 4 get zeroed blocks of
  their own (0x3E0 bytes) at their spawn.
- **Figures.** A figure's update (`sub_82AA67B0`) loads its stats and asks for its saves only when its player (+0x618)
  is 0 or 1. For 2 and 3 the hook runs the same steps after it (`sub_82A9F050`, `sub_82AA3F10`, `sub_82A9F6A0`, the save
  states at +0x78 and `sub_82AA56C8`). A stat change reaches the figure through three listeners (`sub_82A970C0`,
  `sub_82A97158`, `sub_82A971F0`: stat, player), which mark it changed but set its save request (+0x611) for players 0
  and 1 only; the hooks set it for 2 and 3.
- **A figure lifted during a magic moment.** The moment's figure check (`sub_829BF6E8`, states 7, 9, 10) asks for the
  figure again and, in states 9 and 10, reads its hero's +728 without a null check; Player 3's or 4's hero taken out at
  once crashed there. While their own moment runs the check is skipped; once it is over the step takes the hero out and
  opens their portal screen.
- **Menus.** The controller-to-seat table (`0x832B1CC0`) gives Players 3 and 4's controllers seats 2 and 3; the seat's
  controller lookups (`sub_82B068C8`, `sub_82B06900`) answer for them. The menus ask for "controller 1" and for their own
  seat (code 15, the seats' +0x28; `sub_82BCD1E0`, `sub_82BCD2D8`): when Player 3 or 4's Start or Back opened the menu,
  both stand for that player.
- **Interaction.** An interaction component keeps a flag per player at +0x51 (two bytes) set by its range check
  (`sub_82A1A9D0`) from the all-heroes list (`sub_829927E8`, two entries) and read by its use and press checks
  (`sub_82A0EA78`, `sub_82A0EB48`, which stores the user's player at +0x28). The range check runs again with Players 3
  and 4's heroes in the list; the pair whose nearest hero is nearer keeps the component's flags, and the other checks
  run with that pair. When a check fails for that pair, it runs again with the other pair's flags (a gate that refuses
  the nearer pair's heroes). An object held or mashed asks whether a hero of Players 1 and 2 holds its button
  (`sub_82A154C8`, the hero's input +0x45C, held bits at +12 of its +12); Players 3 and 4's held buttons count too.
- **Rings.** The players' system shows the rings (`sub_829B7158`) in co-op only when heroes 0 and 1 look alike or flag
  0x40 of its +1124 asks: the flag is set while Player 3 or 4 plays. A hero's ring (`sub_82992D20`) is Player 2's
  (Player2RingEffect) for player 1 and Player 1's for anyone else: Player 4's is made as player 1's. A ring is a model,
  its number part of the shape, coloured by a 16x16 picture of one colour (light blue, Player 2's dark red), drawn with
  its place in vertex shader constant 4. The renderer gives the draws whose nearest hero across (within 60; up, z, left
  out) is Player 3 or 4 a copy of that picture in green or yellow (`sfplayers::RepaintRing`, `d3d/place_swap.h`, made from the picture in memory).
  The number is a block about 4 above the flat band (model y up; it reads with x to its right, z down it), inside a
  second outline model that lies lower; the renderer gives the ring model drawn at Player 3's or 4's place a reshaped
  copy, written once to guest memory of its own (`sfplayers::ReshapeRing`): the old number's triangles out, a 3 or 4
  of blocks in its box, as high, with the old number's top and side normals.
- **Experience, gold, food.** The pickups' attract step gives what it took in to every living hero of the all-heroes
  list (the stat change at `0x829819C0`, stat 11); a pickup's effect (`sub_82985028`) gives gold (`sub_829A2B20`,
  stat 13) and healing (`sub_8296D8F0`) to each living hero of the same list. With Player 1's (or else Player 2's)
  share, Players 3 and 4 alive get the same.
- **HUD.** The game opens two HUD Juice projects, "Player1Hud" and "Player2Hud" (`sub_82BD2828`, through
  `sub_82BD0618`), and a "Join" project with Player 1's and Player 2's prompts (`sub_829BA250`). The step opens copies
  of them for Players 3 and 4 (Player 1's HUD for Player 3, Player 2's for Player 4; closed with `sub_82BD1F80`), kept
  through the game's own handles, so a copy the game ends with the level is opened again. Each HUD behaviour
  (CJuiceBehaviorPlayerHud*) keeps its player at +8 and finds its hero through the player lookups, which answer for 2
  and 3; at its start it keeps that player only when it is 0 or 1. So while a copy opens or runs
  (`Players_HudElement`, a placeable's frame), the copied player stands for Player 3 or 4, and +8 is set to 2 or 3
  after: the portrait and element icons, set at the start from the hero, are theirs. The project's load event comes
  inside the open: the name (from the player's portal entry, `sub_82A90E80`) and the counters (`sub_8298D410`) asked
  then for the copied player answer for Player 3 or 4. The join prompt (+0x18 its seat)
  closes its project while two players play and joins its seat on a press; its "seat taken" flag (+0x20) is set on
  the copies, which loop its blink (+0xC) instead. Each copy's root placeable is moved 495 units up, to the top of
  the screen (and Player 3's prompt 903 to the left), and hidden with the HUD (its `_hidden` bit); a changed
  placeable is marked `_dirty`, or its final visibility stays as it was.
- **HUD events.** A UI event goes to every open project at once (`sub_82BCF4F8`, then `Players_HudEvent` on each
  placeable). A level text's show message (a level change) sets its player from the project's seat, 0 or 1, when it
  holds another: every event handed to a copy runs as its frames do, for Player 3 or 4 (`t_hudFor`). A hit hero's HUD
  shake (`sub_828454D8`, its player at +8, sent by `sub_82976258`) goes only to the hit player's HUD, the copy's for
  Players 3 and 4, its player shown as the copied one meanwhile. An experience change (its player at +8, sent by
  `sub_82A18848`) refreshes the experience bar of that player's HUD only: one for Player 3 or 4 is shown to their copy
  as the copied player.
- **Spawn pools.** A spawned object (a projectile) is taken from a pool kept by name and by the heap the spawner's
  character sits in (`sub_8295D940`: Player 1's 0x42, Player 2's 0x43, Player 3's 0x2C, Player 4's 0x2D). The hero's
  drop releases the pools made in its player's heap (`Players_PoolDrop`, its call in the drop); Player 3's or 4's
  drop runs as Player 2's, so it is run again with their own heap. Left over, the pool gave the next zone's hero an
  object the level's end had destroyed.
- **Scripts.** A treasure chest's script locks and guards Players 1 and 2's heroes in turn (natives `sub_82716378`,
  `sub_82886808`); after Player 2's (or Player 1's alone) Players 3 and 4's get the same. It takes the current
  player's hero as its opener (native `sub_82917310`, `Players_ScriptPlayerHero`), the players' current player,
  0 or 1, and counts that hero's mash: for 20 s after Player 3 or 4 used an interaction, that hero is theirs.
- **Falls.** A hero below the level's height (+0x450 of the players' system) is respawned by the game
  (`sub_829B0998`, every hero); where none is set (-50000) the level catches falls itself. Player 3 or 4 fallen 1000
  below the others gets 2 s to be caught, then the game's fall respawn (`sub_82A4A5D0`, mode 3) is started for them,
  and 4 s more before the tether's put-back.
- **Pickups.** The collectible manager's scan (`sub_82985420`) gives each pickup to the nearest of Players 1 and 2
  (Players_AllHeroes' list, two entries) within its reach, through the pickup's effect (`sub_82985028`). It runs again
  with Players 3 and 4's heroes in the list; their pickup's effect then gets Players 1 and 2's list, so it is shared
  as theirs (above), and flies to the hero who took it.
- **Loading screen.** The controller manager's poll also runs on the loading screen's render thread, which lacks the
  game's per-thread context (thread-local slot 1, read by a hero's move): a hero placed from there crashed at the
  tutorial's second zone. The step runs only on a thread that has it.
- **Camera.** The camera targeting system (vtable `0x8201B934`, its cached aim at +0x10) aims at the average place of
  the heroes it is given, a list of two from `sub_829927E8`; the average is made in `sub_82A023F0` (out, heroes,
  average, count), which leaves out a hero in state 13 (`sub_8298B288`), and returns the average over the count. Players
  3 and 4 in play are added to that average and count, kept in the same form, while within the tether's reach (750
  across, 1000 up or down) [V] (2026-12-23: Player 3 walked off to the left stays on screen, off it without; on the
  tutorial ship the view is the two-player one). Counted at the origin after a spawn, or in the ship's hold, they
  swung the camera away and down.
- **Hats.** The game keeps a pending hat (`sub_829A3630`, at the hats' +36 + 4 * player) and a hat record (+8, 12
  bytes each) for players 0 and 1; its step (`sub_829C22E0`) puts a pending hat on (`sub_829BD580`, which refuses 2 and
  up). Players 3 and 4's pending hats are kept here and put on by that function as player 0 or 1 (`t_hudFor`), in a
  hats object of their own, their hat heap an id of their own (`sub_8298D6A0`); the per-player stat calls made
  meanwhile (`sub_8299DB48`, `sub_829A2A48`, stat 10) go to their player, and the counter block it stamps (+336) is put
  back.
- **Required figures.** A Swap Zone's challenge keeps both players' figures required (`sub_829AA220` with players 0
  and 1, let go by `sub_829A3C18`): records at the portal screen's +268, 20 bytes apart, for two players. Player 3 or 4
  opening one asks for itself and -1: theirs goes in the record of player 0 or 1 (P3: 0, P4: 1) with their own figure;
  -1, which the game itself would read through nothing, is left out.
- **Tether.** The camera does not zoom out for Players 3 and 4, so the four are held together (`sfplayers::HeldBy`):
  each step, a hero whose own move took it past 900 across from another (a pair with Player 3 or 4) goes back to its
  last place; a hero that only moved closer is left. Not for 2 s after a spawn (the hero is still at the origin) nor
  while the game holds any hero (+0x478 above 0: cutscenes, some flying states), nor while a menu is open
  (`juicemenu::MenuOpen`) and a second after. The step runs 30 times a second; a walk covers at most some 15 units a
  step, a jump rises some 135 at up to 800 a second. A step over 60 across at over 1500 a second is the game's move
  (`sfplayers::Warped`): that hero is neither held nor holding, and Player 3 or 4 it took more than 60 farther away,
  past 900 from Players 1 and 2, is put by it (`FollowWarp`). A hero more than 250 above where it last moved slowly
  up or down flies (`Flying`: a launch pad, not a jump) until it stays level 0.25 s (4 s at most): it is neither held
  nor holding, and no one is put back as lost meanwhile.

## Not done
- **The camera** aims at all four but does not zoom out for Players 3 and 4; the tether keeps them close.
- **The link line** joins Players 1 and 2 only.
- **Elemental gates** were not reached by script: the interaction checks they go through take Players 3 and 4 (the
  tutorial's cannon, `brn1`'s Rocket Swap Zone), but no elemental gate was found in `brn1`'s first part.
- **Cranks**: Player 3's press starts `brn1`'s cranks and both its hero's held buttons and stick reach the game during
  them, as Player 2's; whether the crank turns for either could not be told by script, and the owner sees Players 3
  and 4 start but not turn [?]. A crank's script may take its turner as a chest takes its opener (the current
  player's hero, now Player 3's or 4's after their press) [?].
- **The hat in the arrival scene**: Players 3 and 4 get their hat in the level, not in their portal screen's arrival
  scene. Put on in the portal screen's own hats step (`sub_829C22E0`, its state 8, as Players 1 and 2's), the game
  took it (returned 0) but the scene showed none, and the level then kept none.
- **Swap Zone by Player 3 or 4**: the challenge's script names the other player from a pair (-1 for Player 3 or 4), so
  Players 1 and 2 are not set aside as the other player is; a run saw Player 1's Skylander out of health and Player 2
  asked for a figure while Player 3's challenge ran [?].
- **Sounds of Players 3 and 4's swappers** (Stink Shift's, the owner) do not play right; not looked at.
- **The arrival scene** of Player 3's or 4's portal screen plays on Player 2's hero (held 150 up, then dropped); theirs
  just appears behind Player 1.
- Not checked: a Skylander knocked out by an enemy (only by hand), the first level past the tutorial's start, carried
  items, food picked up with Players 3 and 4 in play, a real Battle Mode or Swap Zone with four controllers.
- **Difficulty**: the game's tuning holds one co-op scale for enemy health and one for enemy damage
  (`_enemyHealthCoopScale` +0x84, `_enemyDamageCoopScale` +0x80), so it scales for two players; where they apply was
  not traced, and three or four players get the two-player scale [?].
- **The launcher's start portal** (the Collection page) keeps two player seats: a third Skylander on the portal at the
  start would meet the game's two-player portal; Players 3 and 4 join in play.
- Online: local players only.
