# Toy Box and figure management: UX design

> **Purpose:** how should the Toy Box and the figure screens work (screens, portal model, wheel, controls, the collection API they need), and what of it is built? · **Status:** current (2026-11-06, the 0.9.0 look) · **Tags:** [Xbox] [SSA] [Giants]

Built in the game's Toy Box and in Arkeyan Launcher's Collection page (the 2026-10-26 redesign, the UX work here and
in Arkeyan Launcher; awaiting the owner's validation from the screenshots). Section 14 says what was built,
verified and left. [V] = verified (the title's code, a run), [?] = to be checked. Wireframes: `private/ux/` (not in
git). The code and the controls as built: [figures.md](figures.md).

## 0. The model (decided 2026-10-25)

What the owner found unclear ("it is not very clear, in game or in the launcher"; "icons are missing for the adventure
packs and items"), and what the redesign answers:

| Problem (ranked, review of 2026-10-26) | Answer |
|---|---|
| 1. The same figure two or three times on one screen (On the portal, Recent, Favourites, then its element) | **The shelf**: every figure once, favourites first (a star), then recent; the portal shows what is on it |
| 2. Too many controls: Add, Manage, View, search, 7 to 9 section chips, "For: Player 1 · view: Smart"; in game a chip strip, a View menu (Y) with 6 rows | **One bar**: search and three menus (Element, Game, Type), `+ Add a figure`, the rest behind `...`; in game Y searches, no View menu |
| 3. The portal is vague: "Portal for the next session", a lower-case seat label, "Giants has no runtime yet" (false), a paragraph of help | **"Portal at the next start"** with the game's seats in a row, what each holds and its level; one line says what to do; Giants can be prepared |
| 4. The figure sheet: 11 buttons at one level (launcher), 10 lines (game); file name, "type 14" on show | **Three actions** (Put on the portal, Edit, Favourite), the rest behind `...` / More, the file and numbers behind **Details** |
| 5. Magic items and adventure packs drawn as initials ("AR", "DP") or a plain shape | **Pictures for every kind**: the disc's own, else the family's picture from the disc (SSA's potion, compass, paw), else the same mark drawn |
| 6. The two apps used different words and lines ("Lv 6" / "Level 6 · 2400 gold", "Choosing for" / "For:") | **The same card and words** on both sides (section 10) |

The model:
- **The shelf** is the launcher's Collection: browse, create, edit and back up there.
- **The portal** says who plays. In game, the Toy Box opens when the game asks for a figure, and a figure is placed or
  swapped in two steps at most (seat, figure; the wheel: hold, aim). In the launcher, the portal of the next start is
  prepared the same way (seat, figure).
- **The same cards, words and order** on both sides.
- **The level is shown for the running game**: "Level 10 (15)" in Spyro's Adventure for a figure Giants took to 15,
  "Level 15 (20)" in Giants for one Swap Force took to 20, "Level 20" in Swap Force (caps 10, 15, 20).
- **Co-op**: a Toy Box per player (Player 1, Player 2); either player opens it and drives it (section 8, "Two players").

## 1. Who uses it, and when

| Moment | Who | Device | Must take |
|---|---|---|---|
| Before playing: set up the team | the player, often a parent | launcher (mouse) or Toy Box (pad) | seat, figure: 2 inputs per seat |
| During play: swap a Skylander | player 1 or 2, mid-level | pad (TV, Xbox) or keyboard | **2 inputs** (wheel), 3 with the Toy Box |
| The game asks for a figure | the player | pad | it opens by itself on that seat: 1 input (A) |
| Tidy the collection | the owner, rarely | launcher (mouse, keyboard); Toy Box on Xbox | clear, undoable |

**The F3 menu** (volume, FPS counter, the settings a player changes in play, Report a problem) is one more screen of this overlay,
opened by F3 or View + Start: [gamemenu.md](gamemenu.md).

Gamepad first: every screen works with the d-pad, A, B, X, Y and LB/RB; nothing needs a keyboard, the mouse or a
trigger.

## 2. The screens

```
Toy Box (game, 1280x720; 0.9.0: beside the rail)          Collection (Arkeyan Launcher)
┌ rail │ ON THE PORTAL  Choose a place, then a figure   COLLECTION  14 figures       [+ Add a figure] [...]
│ Toy  │ [Player 1][Player 2][Magic item][Adventure] [+ Add] PORTAL AT THE NEXT START [Spyro's Adventure v]  Click a seat...
│ Box  │                                             [Manage][Player 1][Player 2][Magic item][Adventure]
│ ...  │ FOR PLAYER 1 · 12 FIGURES  [Search...] [Sort: Game]   [Search................] [Sort: Game v]
│      │ SKYLANDERS: GIANTS · 4                     (Choose a figure for Player 1 · Cancel)  while choosing
│      │ [card][card][card][card]                   SKYLANDERS: GIANTS  4 figures
│ PM   │ SKYLANDERS: SPYRO'S ADVENTURE · 8 ...      [card][card][card][card]   (greyed: not for this game)
└      │ A Put on Player 1  X Details  Y Search  LB RB Place  B Back
```

**The 0.9.0 look** (2026-11-06; [ingame_ui.md](ingame_ui.md)): the Toy Box is the first page beside the F3 menu's rail
(Toy Box, Achievements, Settings, Controls, Performance; [gamemenu.md](gamemenu.md)), in Arkeyan Launcher's greys with the game's
colour as the accent; six columns of cards. Every behaviour, key and row below is unchanged; B goes back to the F3 panel when
the panel opened the Toy Box, and closes it otherwise (F6, View + Y, the game's prompt). The rail's rows are click targets,
and Left from the first seat, the first column of the grid, the search field or the empty state's choices puts the pad's focus
on the rail ([gamemenu.md](gamemenu.md)); LB / RB stay the seats here.

- **The seats are on top** in both apps, one tile per seat of the game (catalogue `games[].seats`): the seat's name, the
  figure's picture, its name and level for this game; empty: a `+` and "Empty", "A: choose" / "Choose".
- **Below, the figures**: in game, those the game reads that go on the chosen seat; in the launcher, the whole shelf
  (the bar narrows it), or, while choosing for a seat, only what goes there and the game reads.
- **Two steps**: pick the seat (A, click), pick the figure (A, click). LB/RB moves to the previous/next seat.
- **An empty seat's +** (both apps, 2026-11-21): a click on the + of an empty virtual seat opens Add a figure for that
  seat (X with a pad, its hint `X  Add a figure`); the rest of the seat still chooses. A figure made there goes straight
  onto that seat and Add a figure closes; one the seat refuses stays off it, with the usual "Put it on ..." offer. Add a
  figure opened any other way puts nothing on a seat. A right click on an empty seat keeps its options. Unit check:
  `runtime/host/toybox/mouse_test.cpp` (`tools/regress/f3mouse_unit.py`).
- **Add a figure for a seat** (in game, 2026-11-22): opened from a seat's +, it lists only the sections whose toys the
  seat takes (`Seat::accepts`: a Trap seat its traps, Player 1 every character family), the subtitle reads "for Trap ·
  12". A last row, "Show all figures", lists every toy again; the seat stays the target. Every other way in lists
  everything. Unit check: `runtime/host/toybox/add_list_test.cpp`.
- **The mouse wheel** (2026-11-22): it scrolls, it never moves the focus. On the shelf, Add a figure and the wheel's
  list a tick scrolls one row of cards; in the F3 menu's Settings one row, in
  Achievements one row of cards; the panel and Controls do not scroll. The focus may leave the view: the next key press
  or the pointer moving onto a row brings the view back to it. Unit checks: `look_test.cpp` (`WheelScroll`),
  `mouse_test.cpp` (`Grid::ScrollRows`, a still pointer after a scroll); in a game:
  `tools/regress/f3mouse.sh`.
- **Drag and drop** (both apps): a card dragged onto a seat goes on it; a seat's figure dragged onto the shelf is taken
  off. In the game also: a seat's figure dragged onto an empty seat moves there, onto a taken player seat it asks "Swap
  players?". A drag starts past 6 canvas pixels, so clicks stay clicks; Escape cancels it. While dragging, the seats
  that would refuse the figure are greyed, the one under the pointer ringed, the figure's picture follows the pointer.
  A real figure, and every seat on a real portal, stays put. The refusals are `Model::PutOn`'s, one rule for the grey
  and the toast (`host/toybox/put_on.h`, `ArkeyanToyboxPutOnTest`): "Gill Grunt doesn't go on Magic item" when the game
  reads the toy on another seat, "<game> cannot read X" only when it reads no such toy. Script check:
  `ARKEYAN_TOYBOX_SCRIPT` `drag=x1/y1/x2/y2`.
- **The figure sheet** (X, F2, right click; a click in the launcher when no seat is being chosen): picture, name, the
  level for this game and its bar, gold and play time, last played, where it sits; actions below. The Toy Box's has the
  launcher's shape (issue #497, `toybox::sheet`, `ArkeyanToyboxSheetTest`): **Put on the portal** (its places, the one
  the figure sits on checked as "on it now", the others "replaces <figure>", then **Take it off**), **Edit**,
  **Favourite**, the wheel (**Add to the wheel…** picks the place, **On the wheel** takes it off), **More** (Move, Duplicate,
  Back up now, Restore, Reset, Delete), **Details** (which also lists the games whose wheel has it). The name sits between
  the cards' icons, the element's left (split for a swapper whose halves differ) and the type's right
  (`NameRow`, `name_row.h`); under it Arkeyan Launcher's badges as chips: the version, the element(s) ("Fire / Water"),
  the type or a swapper's movement (`Badges`). Edit's left panel shows the same.
- **One card** (2026-11-20; launcher issue 189): the picture in the middle, the name below it, the level line below the
  name, after the figure's type as text (`Giant · Level 15`; `Trap Master`, `SuperCharger`, `Sensei`, `Mini`,
  `Swapper`), under it the figure's gold (`1,200 gold`, `1 200 or` in French, launcher issue 875, `collection::GoldText`, every gold amount through `collection::Thousands`: a readable Skylander's,
  mini's or made crystal's, any game; a swapper's is its top's; the shelf's rows are 166 high for it); on the name's line (launcher issue 577), left of the name the element's icon from a disc (a disc in its
  colour until one is read; a swapper whose halves differ cuts it from top right to bottom left, the top's element
  above, the bottom's below, `split_icon.h`) and right of it the icon of the type that differs between figures of one
  category: a swapper's bottom movement, a Sensei's or a made crystal's battle class, a vehicle's or a SuperCharger's
  ride (Wheels, Waves, Wings), a Trap Master's T, a Giant's or a Mini's mark. The group is centred and the name cut
  with "..." to the room the icons leave; with no type icon the element's icon and the name are centred together
  (`toybox::name_row`, `ArkeyanToyboxNameRowTest`). Top right the
  badges: the seat tag or padlock, then the favourite star. No variant badge: the variant is in the name. Round the
  round portrait (cards, seats, the wheel; `CardPortrait`) a ring, under a cut-out figure so what reaches the edge (Spyro's horns) stays over it, over a picture that fills the edge (`collection::FillsEdge`; Trap Team's and Swap Force's square portraits are cut round first, `collection::RoundTile`), in the colour of the game the toy came
  with (launcher issue 878, `Catalogue::BaseColor` from `Catalogue::Origin`): Spyro's Adventure green, Giants orange, Swap
  Force blue, Trap Team red, SuperChargers engine grey, Imaginators gold; on every toy (items, traps, vehicles, crystals,
  adventure pieces too), a swapper's top's; none on a swapper's two-half picture. The Add
  screen keeps its small cards, the same corners in a row: the two icons in a column on the left, then the picture,
  the name and the type then "owned" (`Trap Master · owned ×2`, `Swapper · not owned`), the versions' count on the
  right. The icons: [game_art.md](game_art.md) (`icons`).
- **Add a figure**: the catalogue of the game (all six in the launcher), one card per character, the versions in a side
  panel, "owned x2"; the launcher's category chips became the same Type menu as the bar. A toy with versions wears a
  "+3" badge (the count leaves out the toy's own "base" entry); the side panel is titled "Versions", starts with
  **Standard** (made under the id the toy is sold with when the catalogue has one: Jet-Vac `0x1000`, the Giants'
  LightCore ones `0x1206`, Swap Force's `0x2000`; a swapper's halves too) and never lists a `base` entry as a second row
  (the toy's own name again: 85 toys have one, 22 of them Giants'; `ArkeyanCollectionTest`); each row has the version's picture (the toy's own when it has none)
  and, on a second line, its kind ("Series", "Eon's Elite", an unknown kind shows as "Other") and the game it came with
  ("Series · Giants", "Standard · Spyro's Adventure": `toybox::VersionGame`, from `Catalogue::Origin`). On a shelf card and the figure sheet the
  variant's name is the figure's name and its kind is a tag. The game's Add screen has no search (it is browsed by
  section); the shelf's search (Y) already finds a variant by its name. Menus and rows that open or unfold something
  (More, Details) end with a **drawn chevron** (`Chevron` in `toybox/draw.cpp`: two lines, no font glyph).
  **Artworks** (2026-10-26): the figure sheet's big picture and the Versions column of Add a figure take
  `collection::BestPicturePath` (a variant's own artwork, else the toy's, else the round portrait): `ArtworkPicture` in
  `toybox/draw.cpp` fits the not-square artwork into its box. The shelf's small cards keep the round portraits (an
  artwork cropped to a circle at 80 px loses the figure's silhouette). Clicking a section chip in Add a figure now
  refreshes the Versions column (it showed the previous toy's). The section chips above Add a figure and the wheel's
  list wrap onto as many rows as they need, so every section shows (Imaginators has about fourteen); the list starts
  below the last row (`toybox::strip::Wrap`, `ArkeyanToyboxStripTest`).
  A section chip (in every list) puts its section's header at the top, as LB / RB do (`Grid::ShowSection`,
  `host/toybox/grid.h`; the last sections stop where the list ends); moving the cursor scrolls the least that shows it
  (`Grid::Fix`). Checked by `ArkeyanToyboxGridTest` and `runtime/host/toybox/mouse_test.cpp`.
  **Edit** (one screen since issue #497, as Arkeyan Launcher's; `Screen::Stats`, `stats_rows.h`,
  `ArkeyanToyboxStatsRowsTest`): one list of the rows the figure has: the name in the lists, then for a character the
  nickname, level, experience, gold, hat, hero points and, in Spyro's Adventure and Giants (the only games with them,
  `figures::HasHeroicChallenges`), Heroic Challenges (play time is shown on the sheet, never edited), a trap's villain
  and evolved, a trophy's captured villains, a SuperChargers vehicle's **Gearbits** (once the game used it,
  `collection::EditsVehicle`; a vehicle never driven has its name only, and the sheet says to drive it once), then the
  upgrades inline,
  a swapper's bottom's after the top's. Numbers are typed: A, or a digit key, opens the
  on-screen keyboard on its digits; Left / Right still step (LB / RB or Shift: by 10), and held they speed up (ten, then a
  hundred steps a press, `stats_rows::Faster`). The mouse wheel walks the list. **Hat** (Giants and later) and a trap's
  **Villain**: A opens a grid of the choices, each with its picture and name ("No hat" first; the hats' icons
  `collection::HatIconPath`, the villains' Trap Team's pictures), the one worn or held ringed (`Screen::Pick`); a villain
  picked goes in at once. Spyro's Adventure's hats have no names in the catalogue, so its row stays a number.
  **Upgrades**, as the launcher's Edit: a title with the count ("4 of 11"), **All** and **None**, then group by group
  under its title (the game's word when the disc has one; a path the chosen one rules out is dim, not in SuperChargers
  and Imaginators, which keep both), each upgrade a box ticked once bought, its name, its price at the right and its
  description under it, from `collection::Upgrades` in the running game's own texts and language
  (`Model::UpgradeLanguage`). A buys or gives back. A vehicle has two rows for its shield and weapon (left / right:
  the level 0-5, with the disc's name for it), then its Mods: per kind (Performance, Specialty, Horn) a row whose left /
  right fits a mod (and unlocks it), and the kind's four mods, each a box ticked once unlocked (A; the fitted one stays
  unlocked). A made crystal has, per kind of attack, a row whose left / right picks the attack (its part name from the
  disc), a Mastered box under it (`collection::SetCrystalMastered`), then the Soul Gem. The figure sheet shows a name once and no "Last played" for a
  figure the game never wrote.
  Texts follow the same short-text rules as the launcher (one short help line, no path in running text, none when the
  label says it); the Add screen has no help paragraph, the Edit sheet no backup note (the upgrades block waits for its
  own round).
- **Manage**: trash, backups, import and export, unknown toys, tidy (the launcher's `...` menu opens it on each).
- **The wheel** (game only): hold View (Tab), aim, release (section 5).

## 3. The shelf: order, filters, search

`collection::Shelf(list, sort, game, first)` cuts the shelf (2026-11-22). **Game** (the default), **Element** and
**Category** give titled sections, each with its count and none foldable; **Recent**, **Name**, **Level** and
**Favorites** stay one untitled shelf. Inside a section, and in Recent, the order is `Group`'s
(`GroupBy::Smart, OrderBy::Recent`):

1. **favourites** (a star on the card), newest use first;
2. then the figures **this game took**, newest first (`Figure::LastUsedIn`);
3. then the rest **by element** in the menus' order (Magic, Earth, Water, Air, Fire, Life, Undead, Tech, Light, Dark),
   then by category (items, adventure packs...); a character's variants next to it (Spyro, then Legendary Spyro).

| Sort | Sections |
|---|---|
| Game | a game per section, the running (launcher: chosen) game's first, then newest to oldest; a re-release goes to the game it came out with (`Catalogue::Origin`, as the starter banner) |
| Element | the ten elements in the menus' order, then the toys without one, by family |
| Category | nine families: Skylanders (Giants, swappers, Trap Masters, SuperChargers, Senseis included), Minis, Creation Crystals, Traps, Vehicles, Magic Items, Adventure Packs, Trophies, Villains |
| Recent | none: the order above |
| Name | none: A to Z, accents ignored |
| Level | none: highest first, toys with no level last, ties by name |
| Favorites | none: favourites first, then the Recent order |
| Custom ("Perso") | none: the player's own order, one order for both apps; the cards without a place (new figures, imports) last, in the Recent order. A card dragged onto another goes just before it (onto the shelf's empty end: last); the sheet's **More > Move** picks it up for the pad and keyboard: the arrows carry it, A puts it before the card there, B cancels. Move from another sort switches to Custom first |

An empty section is not shown. A swapper is one card in every sort, placed as its top. In the Toy Box the `+ Add a
figure` card follows the last known figure.

**Every figure shows once**; what is on the portal is marked (P1, P2, "On" for the shared seats) and shown in its seat
tile, not repeated. **Unknown toys** (a type the catalogue lacks) come last. **The in-game Toy Box hides what its game
cannot read** (a Swap Force figure in Giants; 2026-10-28, `Model::BuildList`); **Arkeyan Launcher greys it in its
section**, and its **Works in** filter keeps the toys one game reads. A figure the game does not tell apart shows as the game
sees it (a LightCore Warnado in Giants is "Warnado"; [collection.md](collection.md#what-each-game-reads-compatibility-2026-10-28)).
**Add a figure**: the plain toy is one row, named as the toy is (no "Standard" row), then only the versions that game tells apart.

Filters:
- **Toy Box**: the chosen seat decides the family (a player seat shows characters, Magic item shows items...); the bar
  below.
- **Launcher**: the same bar, below.
- The View menu (group by element, game, category, series, level, name; order; show) is gone from both screens.
  `collection::GetView`/`SetView` and the `GroupBy` values stay in the library (tested, stored in `collection.json`),
  unused by the screens: the sort alone gives the sections.

### Search, filters and sort (2026-10-27; one Sort and filter button, 2026-11-22)

**One bar, the same words and order in both apps**: the search field first and wide, then one **Sort and filter**
button that says the sort and how many filters are on ("Sort: Element (2)").

| | Toy Box | Launcher |
|---|---|---|
| Field | a field with a magnifier and "Name, element, game, level..." / "Nom, élément, jeu, niveau..." (the pad's **Y** glyph, F3 on a keyboard, shown inside it); **typing on a keyboard goes straight into it**, Y or a click opens the on-screen keyboard; an x clears it | an ImGui field, same hint; Y, F3 or a click focus it |
| The button | **Start** on the pad, F4, or a click | a click or A; its tooltip "Sort and filter" |
| The panel | **Sort by**, a divider, **Show only** over **Element, Works in, Type**, then **Clear all**; Up/Down: row; Left/Right (or A, or a click on an arrow): the value, a filter's "All..." first; B or Start closes; a click outside closes | the same rows, each a drop-down; the panel closes on a click outside or B |
| Tags | under the bar, only when a search or a filter is on: one small tag per filter with an x ("Fire x", "Works in Swap Force x"); then **Clear all** and the count at the right ("12 figures", "1 figure"; French "12 figurines", "0 figurine"); no "+ Add a figure" card among results; nothing found: "No figure matches" | the same, tags are focusable (A removes) |
| Pad | Start: the panel; B clears a typed search, else closes the Toy Box; tags have no pad focus (Clear all or the panel) | tags and Clear all are in the D-pad's reach (Up from the shelf: the bar) |

**The sort is saved per app** (`collection::GetSort`/`SetSort`: `collection.json`'s `sorts`, "game" for the six Toy
Boxes, "launcher"), across restarts and openings. It is not a filter: no tag, and Clear all keeps it.

**The smart search** is `collection::SearchMatches(query, card, game)` (`search.h`, one function, unit-tested in
`ArkeyanCollectionTest`; the Toy Box and the launcher both call it). The query is words, **all** must match; case and accents
do not matter ("Étincelle" = "etincelle"). Both languages are always understood, whichever the app shows. A word matches:
- the inside of a name word: the figure's label, nickname, name, version name, edition or file name ("gill", "ill gr");
- an **element** ("fire", "feu", "lumiere", "mort vivant"), a **game** ("giants", "geants", "swap force", "ssa", "spyro"),
  a **toy type** ("item", "objet", "magic item", "objet magique", "adventure", "aventure", "pack", "mini", "sidekick",
  "trap", "piege", "trap master", "swapper", "top", "bottom"), a **version** ("legendary", "legendaire", "lightcore",
  "dark", "gold", "dore", "cristal"...), by the start of the word;
- **levels**: "level 10", "niveau 10", "lvl 10", "lv10" (a character at that level: the level the card shows in the game,
  "Level 10 (15)" counts as 10 in Spyro's Adventure, or its own, 15); "level" alone: any toy that has a level; a figure
  never played has none;
- **a typo** in a word of 5 letters or more (one letter added, missing, wrong or two swapped: "giatns", "lightcroe",
  "etincele"); shorter words must be right.
A swapper matches on either half (its top's name, the bottom's name, its toy types, both halves' versions); the card
stays one. "magic item" and "swap force" are read as the toy type and the game, not as the element Magic.

Checked: `ArkeyanCollectionTest` (`TestSearch`: ~150 EN/FR, accent, typo, level, swapper and sort cases;
`TestShelfSections`: the sections and the saved sort),
`tools/regress/search_toybox.sh` (Swap Force through the real game: typing, the panel by pad, a tag's x, Clear all, with
screenshots EN/FR; the log's "[toybox] shelf: N found for ..." lines give each step's count) and Arkeyan Launcher's
`ArkeyanLauncherTest` (the shelf's search and sort through `CollectionModel::Shelf`; screenshots `47-` to `52-`).

## 4. The portal model

### Seats per game (catalogue `games[].seats`)

| Game | Seats |
|---|---|
| Spyro's Adventure | Player 1 · Player 2 · Magic item · Adventure |
| Giants | Player 1 · Player 2 · Item or adventure (Giants has no packs of its own; SSA's share the item seat) |
| Swap Force | Player 1 (a swapper, one card of two tags, or one figure) · Player 2 (idem) · Magic item · Adventure pack |
| Trap Team | Player 1 · Player 2 · Trap · Magic item · Adventure pack |
| SuperChargers | Player 1 + Vehicle 1 · Player 2 + Vehicle 2 · Magic item / trophy · Trap |
| Imaginators | Player 1 · Player 2 (Sensei, Imaginator crystal or any older figure) · Magic item · Adventure pack · Trap · Vehicle 1 · Vehicle 2 |

How many items or packs a game reads at once and how it numbers its players are to be checked per game [?]; the seats
only describe what the menus show. The emulated portal keeps its 16 hardware slots underneath.

**Later-game accessories (issue #101)** [V] host tests, [?] play check: Trap takes traps only in Trap Team,
SuperChargers and Imaginators. Vehicle 1 and Vehicle 2 take supported vehicles only in the latter two games;
they do not take player figures, magic items or adventure pieces. The additional seats are appended so existing
seat indices and preferred slots stay stable. The layout sizes tiles from the catalogue's seat count.
Both later games' toy tables list traps and vehicles but give no required seat or hardware index. `Model::FreeSlot`
therefore keeps its ordinary allocation: reuse the seat's slot, otherwise prefer its place in seat order (two
slots per player for swap halves), otherwise find a free virtual slot. Trap is a logical seat, as in Trap Team,
without a separate portal command or a reserved hardware slot. Adventure keeps adventure pieces only.
The game receives the original toy type, variant and stored tag data through the existing portal block reads;
the host does not turn a trap into a character or a vehicle into an adventure piece. Trapped villains remain tag
data, with no new villain editor for the later games. Catalogue recognition alone does not prove a reward or race
has unlocked: follow [SuperChargers' checks](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/toybox.md#traps-issue-101) and
[Imaginators' checks](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/toybox.md#vehicles-and-traps-issue-101).

### Swappers: one card, two tags [SwapForce] (built 2026-10-27)

A Swap Force swapper is a top and a bottom, two dumps linked in `collection.json` ([collection.md](collection.md),
"Swappers"). Everywhere it is **one card**: the shelf, the seat tile, the sheet, the wheel (a place holds the card), Add a figure (one card per swapper, "Boom Jet"; creating it makes both dumps,
linked), search (either half finds it).
- **The picture** is the game's swap screen: the top's artwork above, the bottom's below, meeting at the waist, the whole
  swapper, matched or mixed, each version with its own halves (`collection::SwapperPicture`: each half cut to its visible
  pixels, both at the same width, stacked; shared with Arkeyan Launcher, [game_art.md](game_art.md), "The rule for a toy's
  picture"). Drawn on cards, seats, the sheet (with its backing, as an artwork), the wheel and Add a figure (`draw.cpp`:
  `SwapperStack`, `CardPortrait`, `HeroPortrait`). A half with no such picture (the launcher has not read the disc yet) falls
  back to the top's round portrait with the bottom small at its corner (`BottomBadge`). The log says which
  (`[toybox] swapper picture Blast Zone (top) + Blast Zone (bottom): stacked`).
- **Put on / take off.** A on a swapper's card on a player seat puts **both halves** on the emulated portal, the top in
  one hardware slot and the bottom in the next; taking it off (Delete, the seat's options, picking another card, swapping
  players, Clear the portal) removes both. A seat is "taken" when the title read both tags. Both dumps are locked and
  touched. If the portal has no room for two, nothing is placed ("The portal is full").
- **Which slots.** `FreeSlot(seat, half)`: the seat's own slots if free, else by seat order so that the title, which
  reads players in slot order [?], finds player 1 below player 2 whichever was put on first: in a game that has swappers
  **P1 = slots 0-1, P2 = 2-3, the magic item 4, the adventure pack 5**, the bottom in the slot after the top; the other
  games keep one slot per seat (the seat's index). The layout is `collection::SeatSlot` (`host/collection/seat_slots.h`),
  shared with the launcher's seats and an online session's slot owners, so the three agree on every game whose seats
  take swappers (all seven today). The first free slot is the fallback. **How the title reads two tags
  for one player** [V] (status.md, the swapper rows): it takes a top and a bottom on the portal as one character (a swapper with
  matching halves plays as that swapper, mixed halves as the mixed one; a lone half is not a character and a second
  character for the same player is "too many": `games/swap-force/swapforce/docs/status.md`); which player a pair belongs to when two
  characters are on the portal is not read from the tags but from the order [?] (only player 1 was run with a swapper).
- **Pairing what is already on the portal.** At start (`portal.txt`, `ARKEYAN_PORTAL_PLACE`) or after F7, the Toy Box gives
  each tag a seat; a top whose bottom (its collection link) is on the portal too takes both tags into one seat, and a
  bottom waits for its top. A bottom with no top on the portal, or a half that is not linked, takes a seat of its own.
- **The Figure page** of a swapper (the top's page) shows both halves ("Top: ... · bottom: ..."); the line right under Edit is
  **Swap halves** (**Changer les moitiés**; a lone half too; `sheet::Action::SwapHalves`, `ArkeyanToyboxSheetTest`), Arkeyan Launcher's carousel in the Toy Box (`Screen::Swap`, `Model::OpenSwap`,
  `draw.cpp` `DrawSwap`): the joined picture, beside it what Confirm gives (the swapper's name, its elements and the
  bottom's movement: Bounce, Climb, Dig, Rocket, Sneak, Speed, Spin, Teleport), a row for the top and one for the bottom,
  then Confirm. Up and down pick the row, left and right spin it through the 16 halves in the catalogue's order, round
  the ends (`swap_halves.h`); the next two halves either way sit small and dim beside it, and each row says how many of
  that half the player owns. It opens on the card's pair, on the bottom's row (a lone half: its matching half picked). A
  spin picks the half it opened on, else a copy of the player's on its own and free, else a new one. **X: Original
  bottom** (**Bas d'origine**, in the footer, clickable) puts back the bottom of the top's character by the same rule; it
  shows only when another bottom is picked (`swaphalves::OffersOriginalBottom`, `Model::OriginalBottom`). The side panel lists both halves' choices, the top's then the bottom's, as the
  launcher's (the focused row's side titled in gold and scrolled to). A on a row moves into its list: the player's copies ("Now with Blast Jet", "On its own"; a top's level first), greyed with the
  reason when it can't be taken (in use by another game, on a seat, an untouched starter), then "New: <version>" for each
  version the game tells apart. Nothing is written before Confirm (`collection::ApplySwap`, shared with the launcher): one
  half changed, the card keeps the other; both changed, the button reads **Create swapper** and the old one stays whole;
  a swapper left with one half is said in a warning beside the button. **A card on a seat can't be swapped** ("Take it
  off the seat first"). **Add a figure** has **Swap halves** too, under a swapper's versions (X): on the top and version
  chosen, both halves new; Confirm names it and offers a seat, as Create. Edit, Reset and Back up act on the top;
  Delete sends **both** halves to the trash ("hold A"). Edit also edits the bottom's upgrades (a bottom keeps only
  those), listed after the top's (`stats_rows.h`); Save writes each half that changed, and a card on a seat is lifted
  and its halves put back together.
- Real portal: the seats show the tags as they come, read-only, and a swapper's two tags share **one seat**, as the
  title plays them (`Model::SeatRealToys`): a half joins the seat of a lone other half, the first one found (two
  swappers' halves are put on joined, so each pair comes in one after the other). The seat shows the swapper's picture,
  its name (`SwapperName`) and the top's level; "Save a copy to My Skylanders" saves both halves, linked as one card. A
  lone half keeps a seat of its own.

### A trap's villain [TrapTeam] (built 2026-11-02)

A trap's Edit has, under its name, in Trap Team and the later games that read traps (the villains from Trap Team's
table, `Model::TrapVillainsOf`), a **Villain** row (**Méchant**) and an **Evolved** switch (**Évolué**),
the in-game twin of Arkeyan Launcher's Edit ("villain list + Evolved switch", 0.7.1).
- **The choices** are **None** (**Aucun**) first, then the villains of the trap's element from the game's own table (`Game::villains`, in its order;
  a Kaos Trap offers Kaos): `toybox::TrapVillains` (`host/toybox/trap_villain.h`), the same list the page's villain strip
  shows. Every villain of the table has a quest, so every one has the switch; with no villain held it says "choose a
  villain first".
- **None empties the trap**: every villain it holds and their evolutions, a backup first (`collection::ResetToNew`; Restore a
  backup brings them back). A trap holds up to six villains and the page shows the one it plays: when it holds others
  (`collection::HoldsHiddenVillains`), a "Hold A to empty" question says that they go too. Then the toast "The trap is
  empty". An emptied trap of the default shape with no name nor origin is an untouched starter, which the shelf does not list.
- **Keys.** On the Villain row Left / Right (the pad's d-pad and stick) step through the choices, round the ends; the
  row shows the choice with its picture, the sheet's strip rings it in gold. A opens the villains' grid; the one picked
  goes in. On Evolved, A, Left or Right flips it and writes at once. **Mouse:** the row's two arrows step, a
  click on a villain's picture in the sheet's strip puts that villain in.
- **The write** is the shared library's (`collection::SetTrapVillain`: `figures::SelectTrapVillain`, then
  `WriteTrapStats`, a backup first). A villain chosen again keeps its own record, so its evolution
  (`toybox::KeptEvolved`); the other villains stay in the trap. The Toy Box refuses a dump in use by another process.
- **On the portal.** The game reads a trap when it arrives and keeps what it read, so a trap on the emulated portal is
  lifted and put back in its slot around the write (`Model::PutVillain`, as Edit stats does): the game reads the new
  villain, LT plays it. A real portal's trap cannot be lifted by the Toy Box: while a trap of that toy is on it, the row
  says **"Take the trap off the portal first"** and writes nothing, as Arkeyan Launcher's Edit needs the trap free.
- **Proof.** `ArkeyanToyboxTrapTest` (the choices of each of the 11 traps, all 46 villains once, the step, the write, the
  switch, a villain chosen again keeping its evolution, None). `tools/regress/trapteam_villain.sh [<run>] [en|fr]`: Gusto and a
  Water Trap holding the Gulper in the tutorial, LT plays the Gulper, the trap's page goes to Chill Bill, A, and LT
  plays Chill Bill (`\character\1019_*.arc` opens); then None, A held on its question, and LT plays no villain.


### A trophy's villains [SuperChargers] (built 2026-11-25, issue #165)

A Sky, Land or Sea Trophy's Edit has, under its name, one row per villain it can capture (the
catalogue's `racing_villains`, four each): the villain's name and **"captured: races in Racing"** or **"not captured"**
(**capturé** / **pas capturé**), the in-game twin of Arkeyan Launcher's Edit switches. A, Left or Right flips the row and
writes at once (`Model::PutCaptured`: `collection::SetTrophyVillains`, the trophy lifted off the emulated portal and put
back so that the game reads it again; a real portal's trophy says **"Take the trophy off the portal first"**). The game
shows a captured villain at Racing's driver select, with its own vehicle (`games/superchargers/superchargers/docs/toybox.md`, "Racing
villains"). Add a figure never lists a racing villain or its vehicle, and the shelf never shows a dump of one
(`Toy::FromTrophy`): they are no toys. Proof: `ArkeyanCollectionTest` (the write, the list), `ArkeyanToyboxAddListTest`.
### Prepared in the launcher, live in the game

- The launcher prepares **the portal at the next start** of a game that can start with prepared seats (one with a
  runtime in the catalogue: SSA, Giants): `portal.txt` in the game's data folder (`ARKEYAN_SAVE_DIR` in tests), seat *i* in
  slot *i*. The selector next to "PORTAL AT THE NEXT START" lists those games only.
- While that game runs, the title says **"ON THE PORTAL NOW"**, the seats are read-only ("Spyro's Adventure is running:
  change them in its Toy Box") and the figures it holds read "Playing now".
- The runtime shows its own short messages through the same toast (`ToyboxNotice`, any thread): "30 FPS: 60 not held" once per
  run when `fps_limit=60` falls back to 30 ([video_vblank.md](../xbox360/video_vblank.md)). An achievement unlocked has its own
  card with the title's picture (`ToyboxAchievement`); the look and motion of both: [ingame_ui.md](ingame_ui.md).
- In game the seats are **live**: a change places the figure at once, a toast says it for 5 s ("P1: Gill Grunt → Bash").
- **The Toy Box window** (0.9.4): the launcher's Collection page in a window of its own while the game runs, its seats live
  and editable over the link to the game ([toybox_link.md](toybox_link.md)); the in-game Toy Box and the window show the same portal.

### Who plays

The emulated portal assigns seats by order, as a real portal does (first Skylander = player 1) [?] (lift player 1's
figure while player 2 plays, then place another). A swap is lift + place in the same hardware slot in one step
(`PortalPlaceFigureAt`), so the game never sees an empty portal. **Player 2** is a seat in both apps; in game it says
"needs a 2nd controller" while XAM user 1 has no device ([input.md](../xbox360/input.md); co-op design: [collection.md](collection.md#co-op-a-toy-box-per-player-design-the-code-has-one-player-today)).

### Remove or replace

- Game: on a seat, A chooses for it, X opens its options (take off, swap players, figure, clear the portal), Delete takes
  it off. Picking a figure for an occupied seat replaces it; picking the other player's figure swaps the players (one player driving it alone; see "Two players").
- Launcher: the X on a tile, Delete or the pad's X on a focused tile, the tile's right-click menu (Take it off, Choose
  another, Open its sheet), or dragging it off the tile onto the shelf. "Missing figure" for a seat whose dump is gone.

### Locks, a real portal

- A figure on a game's portal is locked (`<dump>.lock`, [collection.md](collection.md)); the launcher refuses to write it
  (Edit, Reset, Delete disabled; favourite and name stay editable); "Mark as not in use" (held) breaks a stale lock.
- A real portal: the seats show what is on it, read-only, from the title's traffic; seat options: **Save a copy to My
  Skylanders** [V] (the title reads 32 of 64 blocks, mask `88889FF88889FF8B`). A real portal with virtual seats (one
  player real, the other virtual): [portal.md](portal.md#mixed-portal-a-real-portal-and-virtual-seats) (0.9.4). Online,
  the player's real toys show the same way on their own seats ([netplay.md](netplay.md), "A real portal").

### Copies of real toys

With `[portal] keep_real_copies` (Arkeyan Launcher, Settings > Portal) every real toy has one copy
in My Skylanders ([portal.md](portal.md#copies-of-real-toys-portal-keep_real_copies)); the Toy Box
(`Model::keepRealCopies`, `host/toybox/real_copy.h`):
- **The card** carries a "Toy" tag beside the star; its sheet says it is a real toy's copy and that changes made here go
  to the toy the next time it is placed. Every action works as on another figure; Duplicate makes a plain figure, Delete
  unlinks the copy (the toy's first image in `originals/` stays). "Save a copy to My Skylanders" is not offered: the
  copy is kept already.
- **Which one to keep.** A toy played on a console and here since they last met waits off the game; the Toy Box opens
  by itself (whatever `toybox_auto_open`) and asks, one toy at a time: the level, gold and date last placed of the toy
  and of the copy, and each other field where they differ (upgrades, hero points, heroic challenges, hat, nickname, play
  time; `realcopy::Differences`), the one placed last focused (the toy when a date is missing). The side not kept is backed up (the
  last 5, Restore in the sheet). B or closing the Toy Box leaves the toy waiting; the question comes back the next time
  the Toy Box opens.
- **The setting off**: a real toy's seat options (X, or a right click) say that turning the setting on
  lets the toy's stats be changed here (`realcopy::EditHint`, Arkeyan Launcher issue #685).
- **A save that did not reach the toy** (refused, or read back different): "Saved in My Skylanders. The toy is updated
  the next time it is placed.", over the game; the game goes on. `ArkeyanToyboxRealCopyTest` checks the focus, the
  order of the questions and the notice; `ArkeyanCollectionTest` an edit reaching the toy and the swapper's card.

## 5. In-game quick swap: the wheel

By default, hold **View** (Back on a 360 pad; Tab on the keyboard) for 0.25 s; a short tap still reaches the game as View.
F3 > Commands changes the physical pad button through shared `[input] pad_wheel`; its unused tap reaches the game
on its remap target, and releasing it confirms the wheel.

```
            [pin 1]
     [pin 8]        [pin 2]
  [pin 7]   (current)   [pin 3]
     [pin 6]        [pin 4]
            [pin 5]
```

- Eight stable places around the seat's figure: pinned ones keep their figure (muscle memory), empty ones fill from the
  seat's recent figures in this game and keep them. An empty place is a dashed ring, with no words.
- Each place shows the figure's picture, name and **the card's level line** ("Level 6"), or "playing now", or "P2: swap
  players".
- The ring and what its places draw (name and level line included) are centred between the safe area's top and the hints
  bar, 40 px from each at 16:9 (`look.h` `WheelCenterY`; `ArkeyanToyboxLookTest`).
- Aim with the stick, the d-pad, the arrows or 1-8. The stick coming back to rest (under 0.3 of a tilt) aims the centre
  once, so letting it snap back cancels; a stick left at rest never clears what the d-pad or keys aimed
  (`toybox::WheelStick`, `ArkeyanToyboxWheelStickTest`). Release View/Tab, A or Enter swaps; B/Escape, the centre or
  never aiming cancels. Y/F3: the seat's full list; LB/RB: the other seats; X/F2 held
  0.6 s pins the current figure there.
- The wheel does not pause the game; the player's input is withheld from the game while it is open.
- Only a pad's own sticks and d-pad aim the wheel, never those the keyboard bindings make: a game key held when it
  opens (K, the right stick down, as the Toy Box key) would aim the bottom place every frame. The keyboard aims from
  its key events: the arrows, 1-8, and the keys bound to either stick pressed while the wheel is open
  (`toybox::WheelKeys`, `ArkeyanToyboxWheelKeysTest`; the bindings no longer see them, "One key press, one move").
  Check: `tools/regress/wheel_toybox.sh` (K held across the wheel, W aims).
- **The player's own wheel** (2026-10-28). Why "I could not load Spyro": the wheel offered only the figures the game had *taken*
  (its recents), so a figure never played in that game was never on it, and a pin was three screens deep. Now a figure's page has
  **Add to the wheel** / **On the wheel** (on the Toy Box's sheet, where Add picks the place since issue #497; Arkeyan Launcher: the sheet's `...` menu, "On the wheel: <game>", and a
  fact row listing the games). It goes on the wheel of every player seat of the game that reads it (first empty place, else
  the first place the recents filled; a swapper's card is its top); removing it keeps the recents from bringing it back
  (`views.<game>.wheel_skipped.<seat>` in `collection.json`). The wheel shows the player's figures (pinned places, stored per game and
  seat as before, so older pins stay), then fills what is left from the recents. All eight places pinned: "The wheel is full" (the launcher;
  the Toy Box's Add to the wheel… picks the place to replace). API: `OnWheel`, `SetOnWheel`, `GetWheelSkipped`
  ([collection_api.md](collection_api.md)). Check: `tools/regress/wheel_toybox.sh` (Giants: adds Spyro, holds Tab, aims 1, releases:
  "P1: Whirlwind → Spyro").
- **Three pages** (issue #688): each seat's wheel has three pages of eight places per game, for separate sets
  (favourites, completion figures...). LT / RT (Home / End on the keyboard, or a click on a dot) turn the page while
  the wheel is open; it opens on the page last used (`views.<game>.wheel_page.<seat>`). Only page 1 fills from the
  recents; pages 2 and 3 hold what the player pins (X held on a place, or Add to the wheel…, whose place picker turns
  its page with LB / RB or Page Up / Down). Adding from a figure's page takes the first empty place of any page, then a
  place page 1's recents filled. The page dots under the centre and the LT / RT hint show only once page 2 or 3 holds a
  figure. Page 1 stays `views.<game>.wheel`, so an older build keeps reading it; pages 2 and 3 are `wheel_2`,
  `wheel_3`. A trigger already held when the wheel opens does not turn the page.

## 6. Collection management

| Task | Toy Box | Launcher |
|---|---|---|
| Create | Add a figure: character, version, name (optional), "Put it on Player 1" | Add a figure (six games, Type menu, search) |
| Edit | Figure → **Edit**: one list, the name in the lists, nickname, level, XP, gold, hat (a grid), hero points, Heroic Challenges, a trap's villain, a trophy's captures, Swap halves, the upgrades | sheet → **Edit**: the name in the lists and the same stats, in two columns |
| Rename (the label) | in Edit | in Edit |
| Favourite | Figure → Favourite | sheet → Favourite |
| Duplicate, back up, restore | Figure → More | sheet → `...` (Restore a backup: a submenu with date, level, gold) |
| Reset to new, delete | Figure → More, hold A | sheet → `...` → a red bar with **Hold to reset / Hold to delete** |
| On the wheel | Figure → **Add to the wheel…** (picks the place) / **On the wheel** (takes it off); Details lists the games | sheet → `...` → **On the wheel: <game>** |
| Trash, backups, import, export, unknown toys, tidy | Manage | `...` → each one |

Every write the menus make backs the dump up first (the newest 10 kept); Delete goes to the trash for 30 days; the 37
never-played starters older builds made are not the player's (tidied once, "Put them back").

**The starter pack** (both apps, 2026-11-22): while the player has no character that first came with the game, a banner
above the figures says "No Swap Force Skylanders yet", what that game's box holds, and has **Create starter pack**
(`collection::OffersStarterPack`; the game chosen in the launcher, the running game here). A character is what one of
the game's player seats takes, vehicles and a swapper's bottom alone left out: a sidekick is none in the first three games, a creation
crystal is one. Not shown with a real portal (alone or with the virtual seats beside it). It makes only the figures the
player lacks and puts nothing on the portal; the focus goes to the figures.

**Empty states**: "My Skylanders is empty" (Add a figure, Import figure files, Start with the game's own starter pack,
named figure by figure); a seat nothing goes on: the `+ Add a figure` card and "None yet: N exist for this game" (game), "Nothing for this
seat yet" with `+ Add a figure` (launcher); a search that finds nothing: "No figure matches" with "Clear the search and
the filters".

## 7. A picture for every kind of toy

`collection::PortraitPath(game, toy, variant, large)` ([game_art.md](game_art.md#the-rule-for-a-toys-picture)), the
same in both apps:

1. the toy's own picture from the disc of the game being viewed (its variant's if it has one: Giants' Series 2,
   LightCore, Legendary decos);
2. else from another game's disc (Jet-Vac on SSA's page shows Giants' portrait; SSA's Anvil Rain shows Giants' item art);
3. else **its family's picture** from the discs (catalogue `games[].kind_pictures`, SSA's `uigameimage.str`):
   `elementiconmagicitem` (a potion) for magic items, `elementiconlocation` (a compass) for adventure packs,
   `elementiconpet` (a paw) for minis and sidekicks [V: the SSA disc alone now gives every toy it reads a picture:
   `ArkeyanArtTest`];
4. else the **drawn icon**: the category's shape in the element's colour, with the variant's badge, and for those three
   families the same mark drawn (`collection::KindGlyph`: potion, compass, paw); characters get their initials in the
   launcher. Never an empty square.

| Kind | SSA disc only | With Giants' disc too | No disc |
|---|---|---|---|
| Characters, Legendary, Dark | 37 `toy_*_hud` / `*_vs` | Giants' portraits for its own and the variant decos | coloured shape, initials, badge |
| LightCore (Giants) | the character's, with the LightCore badge | `<name>_lightcore` | shape and badge |
| Magic items | 4 own (potion, swords, shield, boots), else the potion family icon | every item's own (`magicitem_*`) | the potion mark |
| Adventure packs | the compass family icon (no per-pack picture on SSA's disc) | every pack's own | the compass mark |
| Sidekicks (minis) | their counterpart's (Terrabite shows Terrafin: catalogue `names`); Giants' own four: the paw family icon | Giants' `*_sidekick` | the paw mark |

## 8. Controls

Same verbs everywhere: **A** choose, **B** back, **X** the figure (or a seat's options), **Y** search, **LB/RB** the other
seat (Edit stats: by 10), **View** hold = wheel, **View + Y** = Toy Box.

| Screen | Gamepad | Keyboard | Mouse |
|---|---|---|---|
| In game | hold View: wheel; View + Y: Toy Box | hold Tab: wheel; F6 (or tap Tab): Toy Box; F7: add the folder's next figure; F8: clear the portal (the three are editable, below) | — |
| Toy Box: seats (top row) | left/right: seat (it is chosen at once), then Add a figure and Manage (one above the other: up/down between them); A: choose for it; X: options, on an empty seat Add a figure for it; down: the starter pack's banner when it shows, else the bar; B: close | arrows, Enter, Delete: take off, Tab / Shift+Tab: next / previous row, Escape | click a seat; click an empty seat's +: Add a figure for it; double click: take its figure off (as Delete; not a real toy), an empty one: choose for it; right click: options; drag its figure onto the shelf or another seat |
| Toy Box: starter pack's banner | A: create the pack; up: the seats; down: the bar; LB/RB: other seat; B: close | arrows, Enter, Tab, Escape | click the button |
| Toy Box: bar (search, Sort and filter) | left/right: the search field, Sort and filter; A: the on-screen keyboard / the panel; up: the banner when it shows, else the seats; down: the figures; LB/RB: other seat; B: clear the search, else close | arrows, Enter, Tab, Escape; typing goes into the field from any row | click the field, Sort and filter, a tag's x |
| Toy Box: figures | d-pad: move (left/right stay in the row; up/down keep the column); up from the first row: the bar; A: put on the seat; X: the figure; LB/RB: other seat; Y: search; Start: Sort and filter; B: close | arrows, Enter, F2, Page Up/Down, F3, F4: Sort and filter, Tab, type: search, Escape: clear / close | click: focus; double click: place; drag onto a seat: place there; right click: the figure; wheel: scroll |
| Toy Box: the hints at the bottom | each hint is the pad's button | the key it names | a click or a tap runs it, as the button does (A, B, X, Y, Start; LB/RB: the left half goes back a section, the right half forward; `HintCommand` in `draw.cpp`) |
| Figure | up/down: action; A: do it; B: back (out of More first); LB/RB: previous/next figure | arrows, Enter, Escape | click |
| Wheel | either stick: aim; release or A: swap; B: cancel; Y: list; LB/RB: other seat; LT/RT: other page; hold X: pin | arrows, the keys bound to either stick (WASD, IJKL) or 1-8; release Tab or Enter; Escape; Home/End: other page | point, click; a page dot |
| Launcher Collection | d-pad (down from a seat to the shelf, up from its first row to the seats, the bar's search, Sort and filter and tags on the way), A, B: stop choosing / clear the search, X: the sheet (on a seat: take it off; an empty seat: Add a figure for it), Y: the search, LB/RB: choose for the other seat | Tab, arrows, Enter, Delete (seat), F2, F3, Page Up/Down, Escape | click, click an empty seat's +: Add a figure for it, right click, drag a card onto a seat or a seat onto the shelf |

- **Mouse everywhere in the Toy Box and the F3 menu** (2026-11-02): every card, seat, button, row and field is a click target, and
  the one under the pointer gets a soft outline. The wheel scrolls the lists without moving the focus (Edit stats:
  steps), see "The mouse wheel" above.
  Script checks: `ARKEYAN_TOYBOX_SCRIPT` `move=x/y`, `wheel=up|down`, `drag=x1/y1/x2/y2` beside `click=x/y` (`tools/regress/f3mouse.sh`;
  [gamemenu.md](gamemenu.md)).
- **No system on-screen keyboard** (#17): opening the Toy Box or the F3 menu starts SDL's text input so a real
  keyboard types into the search. Unset, `SDL_HINT_ENABLE_SCREEN_KEYBOARD` makes SDL also show Steam's keyboard when
  `SteamDeck=1` (Steam's Game Mode); `sdlhints::ApplyStartup` (`runtime/host/sdl_hints.cpp`) sets it to `0`. A pad uses
  the Toy Box's own keyboard. Checked by `ArkeyanSdlHintsTest`.

### Two players (2026-12-06, issue #356)

- **Both gamepads open them**, with the same buttons (hold View, View + Y, View + Start); the keys open them for the
  keyboard's player. The Toy Box and the wheel open on the opener's first seat: Player 2's for Player 2.
- **Whose seat**: the one of the Skylander that pad plays. The game may make Player 1 of the second gamepad (the one that
  pressed Start at the title), so its adapter says which player a pad's user plays (`game::Adapter::PlayerOfUser`, kept in
  `Owner::plays`): Spyro's Adventure ([players.md](../../engines/lux/players.md), "Who is Player 1") and Giants
  ([boot.md](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/boot.md)). The others take Player 1 for the first gamepad, which is wrong there
  too when the second one starts Swap Force or Trap Team [?]. Online, the seats are the computers'.
- **Whose figure** (2027-01-01): a game may give its players the figures in the order it reads them, whatever their
  slots. Its adapter then says who plays the figure of each slot (`game::Adapter::PlayerOfSlot`), and every refresh moves
  the figures to their players' seats (`Model::FollowPlayers`), which the wheel, the lock and the prompts all read.
  Spyro's Adventure ([players.md](../../engines/lux/players.md), "Which figure is whose") and Giants
  ([boot.md](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/boot.md)); the other games show the seats as the Toy Box filled them, wrong in Trap
  Team when Player 2 places the first figure on an empty portal [V], the rest [?]. "Swap
  players" takes both figures off and puts them back one at a time where two at once can go either way
  (`game::Adapter::swapInTurn`, Spyro's Adventure); it closes the Toy Box, which pauses the game. Unit check:
  `ArkeyanToyboxLibraryTest`.
- **The player who opened it drives it** until it closes: their pad, and their keys and mouse when the keyboard is theirs
  (`host/toybox/owner.h`, `ArkeyanToyboxOwnerTest`). The other player keeps playing (nothing pauses); their shortcuts do
  nothing meanwhile and stay away from the game. With the keyboard as a player, a pad's menu leaves the keys and the
  mouse to the game, and a keyboard's menu leaves the pad to it.
- **Each player's seats are their own** while the other player has a pad or the keyboard (`Owner::MayChange`): the
  driver cannot pick, drag, take off or replace the other player's figure ("Player 1 is playing it"), nor swap the
  players; that seat shows LOCKED, and the pad, LB/RB (the wheel's too) and the pointer pass over it. With one player,
  when it opened by itself, and from the launcher's window, every seat.
- **The Add button offers the opener's own seat** ("Put it on Player 2 now", `Model::OpenerSeat`), whatever seat was
  crossed on the way; a toy that seat does not take (a trap, a vehicle), the first seat that takes it and that the opener
  may change; none, no question (`puton::OfferedSeat`). An Add card in the list offers the seat the list is for. The
  names suggested are the opener's only ("Player 2's ..."), Player 1's and Player 2's when it opened by itself. The Toy
  Box reached from the F3 menu opens on the opener's seat too.
- **Opened by the game** for a player's figure: that player drives it when they have a pad or the keyboard. Online,
  without either, or for a real toy's question: the keyboard and the first gamepad, as with one player.
- **Button pictures**: the second gamepad's while it drives it (`glyphs::SetMenuPad`); the game's own keep the last
  device used.
- Scripts: `ARKEYAN_TOYBOX_SCRIPT`'s `pad2=` presses the other player's pad as `pad=` presses the first gamepad.
- **Players 3 and 4** (a game whose adapter says it takes four, `game::Adapter::LocalPlayers`: Spyro's Adventure with
  `[ssa] four_players`, Trap Team with `[trapteam] four_players`): two more seats like Player 2's, after it ("needs a 3rd controller" while there is none).
  Their own gamepads open and drive the Toy Box and the wheel on their seat, as Player 2's does, and the game asking
  them for a figure opens it on their seat.

### Navigation (2026-11-02, the owner's Xbox-style spec)

- **Rows, top to bottom**: the seats (then Add a figure and Manage); the starter pack's banner, while it is offered
  (`Row::Banner`); the bar (the search field, Sort and filter); the grid. The Toy Box still opens on the grid. Up and Down
  change row; each row **remembers its place** (`Model::column`, `barColumn`, `list.cursor`) and is entered there; a row not
  visited yet, or the grid rebuilt for another seat while the focus was above it, takes the thing **nearest under the focus**
  (the drawing records each row's x extents: `seatSpans`, `barSpans`, `gridSpans`). In the grid Left and Right stay in the row,
  Up and Down keep the column through a short last row (`Grid::keep`). LB/RB change seat from any row and never wrap round the
  end; Left/Right never wrap either. Tab / Shift+Tab: the next / previous row, round the end (the Toy Box's open key still
  closes it). The logic is `runtime/host/toybox/nav.h` (pure, checked by `ArkeyanToyboxLookTest`); `RunHome`, `RunBar`,
  `HomeStep` in `model.cpp` apply it.
- **One focus style** (0.9.0): a 2 px ring in the game's accent on the element's own edge (`FocusRing`), drawn after the grid's
  clip so the top row's ring is whole; the focused element takes the raised grey. The chosen seat is raised with its name in the
  accent; the pointer's hover is a thin grey line just outside the element.
- **The pointer moves the focus only while it moves**: moving onto a card, a button, the bar, a row of a list or a dialog's button
  focuses it (`Hit::focus`, `Pointer` in `draw.cpp`); a still pointer never takes the focus back from the keys, and moving within
  the same element does not either. The seats and Manage's sections are choices: the pointer only outlines them (a click chooses).
  On Add a figure, once a click opens a toy's versions, the other cards neither light up nor take the focus under the pointer
  (#10: crossing them to reach the versions closed them); a click still picks another (`AddCardHit`).
- **One key press, one move** (2026-11-15): while the Toy Box, the wheel or the F3 menu is open, a key acts through its own key
  event only (the Keyboard column of section 8). The game's keyboard bindings do not see it, so Down does not move again as the
  d-pad, Space does not accept again as A, and typed letters (W, X, C, V...) are not the stick or a button. A key pressed there
  stays away from the game until it is released, even once the overlay closed (Escape closing the Toy Box gives the game no
  Back); a key held before it opened stays the game's (Backspace held for the wheel: its release swaps). `toybox::KeyMask`
  (`runtime/host/toybox/key_mask.h`, checked by `ArkeyanToyboxKeyMaskTest`), applied by `ToyboxKeyboardState`. The key is
  taken at its key event (`KeyMask::Take` in `ToyboxHandleEvent`), since the events run before the keyboard is read: the
  press that closes the overlay is otherwise first seen closed (#546).
- **Buttons whole**: "+ Add" and "Manage" are as wide as their longer label in the game's language; the seats share the rest
  (five in Trap Team: a smaller picture). **Two seat rows** (launcher #190) when the widest seat label would be cut on one
  (SuperChargers, Imaginators; a long French label too): the players' seats first (players and vehicles), then the
  shared ones (item, adventure, trap), every seat as wide as on the first row so that they line up; Add a figure and Manage
  stay at the first row's end and the shelf starts under the second row. Measured in the game's language, never keyed to a
  game (`runtime/host/toybox/seat_rows.h`). Only the drawing order changes: seat indices, LB/RB and the session file keep
  the game's order. With a pad Left and Right stay in a seat row (Right from the first row's end goes to the buttons),
  Up and Down move between the two rows on the seat nearest under the focus, then on to the bar. On Add a figure the "+N" versions badge sits on the card's second line, so the name keeps the card's width.
- Proof: `ArkeyanToyboxLookTest` (the moves), `tools/regress/toybox_nav.sh` (the real game: 32 focus checks, a held key among them, and 12 shots; its
  places follow the 0.9.0 layout, six columns); the before/after screens in English and French: `private/toybox-pass/`
  (`INDEX.md`, not in git); the 0.9.0 screens: `private/runs/overlay/` (not in git).
- **The Toy Box's keys are editable** (F3 > Commands, and Arkeyan Launcher's key page): `[input] key_toybox` (F6; while it is not set Tab
  also opens it, tap, and opens the wheel, hold; once set, that key does both), `key_toybox_add` (F7), `key_toybox_clear` (F8),
  `key_toybox_takeoff` (F9: takes only the keyboard player's Skylander off, `Model::TakeOff` on their `p1`/`p2` seat;
  the other figures, real figures and an empty seat are left alone), every game (`ToyboxSetKeys`, `PortalSetHotkeys`).

The pad shortcuts are editable in **F3 > Commands** too: `[input] pad_wheel=back`,
`pad_toybox=back+y`, `pad_menu=back+start` are the defaults. Each uses physical buttons, so a game's
`pad_<button>` remapping does not move a shortcut. Hold the wheel button for 0.25 s and release to choose;
an unused tap reaches the game on release for 0.12 s, on that physical button's remap target. For a
combination, hold its first button and then press its second. The first stays hidden while held, and
its unused tap is returned on release; the second stays hidden while the first is down. Opening any
shortcut consumes the tap. The Toy Box combination closes it too; the F3 combination closes a menu
screen. Y and Start still do their usual jobs inside the Toy Box.

`[input] pad_toybox_add`, `pad_toybox_clear` and `pad_toybox_takeoff` are three more combinations, `none` (not bound)
by default: they place the folder's next figure, clear the portal and take off the pressing pad's player's Skylander,
as F7, F8 and F9 do, only while the game plays (never
with the wheel or an overlay open). An unbound shortcut reserves no button. In F3 > Commands, X on one of
these three rows unbinds it.

Every shortcut but the wheel can also be **one button alone** (`pad_toybox=y`): it fires when pressed and the game no
longer gets that button. When the button is also the wheel's or the first of a combination, it fires on release instead,
unless the wheel or a combination took that press; it then has no tap to give back. A combination ending with the same
button wins. Inside the Toy Box, a lone button its screens read (A, B, X, Y, Start, LB, RB, the D-pad, after remapping)
keeps that job there and B closes; any other one closes it.

**Home** (`home`: the Xbox, PS or Home button) works for the six shortcuts, alone or in a combination. It is
`Button::Home` in the physical state only: no remap moves it and `SetHostGamepad` drops it, so no game gets it. The Xbox
console's host never receives it. The system may react to it too, so choosing it shows a notice.

The wheel row captures one button; the other rows capture two in order, with a release between
presses, and the same button twice means that button alone. The sixteen pad button names and `home` are accepted,
including triggers pressed past 30 of 255.
Missing or invalid lines use the defaults. These settings are shared by every game, ignore per-game
overrides, apply immediately and survive a game's Reset. A red row with an "Also used by" notice means
one of its buttons also does a job in the game (the D-pad and stick clicks too). View for the wheel
or first of two, Y in View+Y and Start in View+Start are exempt. The timed logic is independent of SDL
and covered by `ArkeyanToyboxPadBindingsTest`; shared settings and warnings by `ArkeyanCommandsTest`.

## 9. Mapping to the collection API (`collection_api.md`)

Seats (`Game::seats`), ownership and the tidy (`UntouchedStarter`, `Tidy`), recents (`Touch`, `Recent`,
`LastUsedIn`), the shelf (`Shelf`, `GetSort`/`SetSort`), the card's level (`LevelText`, `HasProgress`), trash,
duplicate, reset, kept backups, import, export, the wheel's places (`GetWheel`/`SetWheel`), pictures (`PortraitPath`,
`GameKindPicturePath`, `KindGlyph`, `GeneratedIcon`), the portal at a glance (`PortalOverview`). The launcher's own
model adds `ShelfFilter` and `CollectionModel::Shelf` (the bar's filters and "choosing for a seat", tested by
`ArkeyanLauncherTest`).

Runtime only (not the library): seat ↔ hardware slot, "waiting for the game" (title reads), the wheel, the toast,
input routing, the on-screen keyboard.

## 10. The same card and words

| | Toy Box | Launcher |
|---|---|---|
| Card | picture, name, level line, star (favourite), seat tag (P1, P2, "On"), lock | the same, plus the variant badge's name |
| Name | the label, else the toy's name with the nickname the game shows: "Gill Grunt (Splash)" | the same |
| Level line | "Level 6", "Level 10 (15)", "New", "Unreadable"; nothing for items and packs | the same (`collection::LevelText`) |
| Seats | Player 1, Player 2, Magic item, Adventure (Giants: Item or adventure) | the same |
| Placing | "Put on Player 1"; "Choose for Player 1" | "Put on the portal"; "Choose a figure for Player 1" |
| A game has it | "in use by Arkeyan Launcher" (another program) | "Playing now" (the game's portal) |
| Main actions | Put on, Edit, Favourite; More…; Details | Put on the portal, Edit, Swap halves (a swapper), Favourite; `...`; Details |

French in game: "Niveau 10 (15)", "Joueur 1", "Objet magique", "Aventure", "Choisir pour", "Plus…", "Détails".

**Languages (2026-10-26)** [V]: the game's Toy Box follows the game's text language (`ARKEYAN_LANGUAGE`, `[ssa] language`): every
text is `L(english, french)` in `runtime/host/toybox/` and the redesigned screens are fully French (screenshots checked);
another language shows English, and adding one would mean turning `L` into a table lookup. The launcher's Collection page
goes through `Tr` (Arkeyan Launcher's translations page), with the library's French asked for by a flag (`LevelText`,
`SeatTag`, `PortalOverview`). Toy and version names from the catalogue, Giants' hat names and a figure's own label stay as
the data has them.

## 11. What others do, and what we take

- **Skylanders games**: the toy on the portal is the choice; lifting one and placing another swaps at once. Taken: the
  swap is immediate and per player; the catalogue belongs in its own screen.
- **Switch Imaginators/SuperChargers**: owned characters picked in an in-game menu. Taken: the picker, sorted.
- **Character and weapon wheels** (LEGO games, shooters): hold, aim, release; stable places. Taken: the wheel and pins.
- **Disney Infinity base, LEGO Dimensions pad**: zones with a meaning. Taken: seats instead of numbered slots.
- **Nintendo's amiibo settings, Tagmo**: owner nickname, erase behind a confirmation; a library separate from the
  database of every toy. Taken: reset behind a hold, nickname separate from the label, the shelf vs Add a figure.
- **Dolphin and RPCS3 portal windows** (read only): numbered slots and file pickers, which do not work on a TV: left behind.

## 12. To verify in the game

1. Player numbers: who becomes player 1/2 on lift and place, in SSA (and later per game).
2. Two figures of the same character for both players.
3. How many magic items and adventure packs SSA reads at once; adventure packs outside the hub.
4. Whether sending Start before the Toy Box pauses safely, and resumes on close.
[V] already: a figure placed during a cutscene is read at once (0.1 s); the title reads 32 of 64 blocks of a real toy.

## 13. Open questions for the owner (2026-10-26)

The questions of this redesign, each with its recommendation: `private/ux/README.md` (not in git). The 2026-10-24 answers stand: a figure the player created counts as theirs; hold View (Tab) for the wheel,
which does not pause; one card per figure; a real portal is read-only with "Save a copy"; Player 2 designed in.

## 14. The build (2026-10-26): what was done, verified, left

| Part | Where |
|---|---|
| The shelf, the card's level, the family pictures and marks | `common/host/collection/search.*` (`Shelf`), `collection.*` (`Group` Smart, `LevelText`, `HasProgress`), `icons.*` (`GameKindPicturePath`, `KindGlyph`), `catalogue.*` (`kind_pictures`), `common/resources/collection/catalogue.json` (SSA's family pictures; Giants' runtime), `art/game_art.cpp` (extracts them) |
| Toy Box logic | `runtime/host/toybox/model.*`: the top row (seats, Add a figure, Manage), the grid (the sort's titled sections, or one untitled shelf), LB/RB = other seat, Y = search (`OpenSearch`), the Figure page's main actions, More, Details |
| Toy Box look | `runtime/host/toybox/draw.cpp`: the seats row, `Card` (the shared card), the empty states, the wheel's level lines |
| Launcher | Arkeyan Launcher `docs/collection_ui.md` |

Verified:
- `ArkeyanCollectionTest` (the shelf: no figure twice, favourites then recent; `LevelText`; the marks), `ArkeyanArtTest` (the
  family tier; with the SSA disc every toy SSA reads has a picture), Arkeyan Launcher's `ArkeyanLauncherTest` (the bar's filters,
  choosing for a seat, Giants' seats, the marks).
- Screenshots of both screens in every state, by `ARKEYAN_TOYBOX_SCRIPT` and `ARKEYAN_LAUNCHER_TEST_COLLECTION`
  (`private/ux/`, not committed).

Left:
- **Player 2** opens and drives the Toy Box with their own pad since 2026-12-06 (section 8, "Two players").
- The launcher shows Player 2 as a seat; the game says "needs a 2nd controller".
- Not built: the "visiting Skylander" toast; "changed elsewhere: keep mine / take theirs";
  pause on opening; USB import/export on the Xbox; unknown toys named take effect at the next start; locks record only
  the game id.
- Not run on the console (UWP build only).

## Out of health [Xbox] [SSA] [Giants] [SwapForce] (2026-10-28)

When a player's Skylander runs out of health the game asks that player for a figure again (it says the Skylander must be
swapped), so the Toy Box, which already opens by itself at the game's prompt (below), opens on that seat, and **the figure
that ran out shows a red cross** on its card and on its seat until it can play again, as the game lets it: **the next level**.
It stays pickable (the game decides what to do with it), the cross is only information; a toast says "Eruptor is out of
health: pick another one." / "Eruptor n'a plus de vie : choisis-en un autre." (5 s).
- **What marks a figure** (`FollowPrompt`, `Model::MarkOutOfHealth`, `host/toybox.cpp`): a prompt episode for player N starts
  (the tracker's `Appeared`, steady for 3 polls) and **either** the adapter says the Skylander died (`Prompt::defeated`:
  **Swap Force's CMagicMoment state 13 "Dead"**, whose reason 5 is PlayerDeath, [V] in the code and the public notes, not
  reached in play) **or** the seat holds a figure that the game had already taken (`SeatState::waiting` false): the game
  only asks for a seat that has a figure when that figure is no use to it. A figure placed a moment ago (the title has not
  read it yet) is never marked by the second rule. A swapper marks both halves. A real portal is not followed (no seats).
  Spyro's Adventure and Giants have no death state of their own to read: Spyro's Adventure's portal texts hold the same
  "Player N: Please put a Skylander on the Portal of Power" and Giants' portal script (`Portal Control`, every state and
  `NNN_PortalError_` key listed from memory on 2026-10-28) has no death state either, so they use the second rule [?]: the
  prompt a death shows was **not reached in play** (no way found to defeat a hero in these runs: the idle hero of Giants'
  `level_203_the_machine` and Chomp-Down, Swap Force's survival arenas fault in this build before any wave). Spyro's
  Adventure's was reached on 2026-12-26 with the game's damage function (cheats.md, Revive): the second rule marked the
  figure.
- **What clears them** (`game::LevelStarted`, `runtime/game.cpp`): a level started, or a Skylander revived by the
  Revive on the portal cheat (`ToyboxRevived`; [cheats.md](cheats.md)). Spyro's Adventure: the title opens
  `\levels\<name>\mission.str` (the front end's too) [V] (`[level] frontend starts`); Giants: `\level\<name>.arc`; Swap
  Force: the zone lookup (`engines/alchemy/zone.cpp`, once for each change of zone name, [?] a lookup of a neighbouring zone
  would clear early). Once per change of name, logged `[level] <name> starts`.
- **Only after the figure played in the level** (0.9.4, `toybox::InPlay`, `host/toybox/in_play.h`): the game also asks for a
  seat with its figure on it when an adventure or a level starts (seen: Swap Force asks for Player 1 right after a new
  adventure's save, Spyro marked by mistake). Either rule above marks a figure only once it has **played 20 s in a row in the
  current level**: taken by the title, its seat not asked for, not in one of the game's menu levels (`menuLevels`), no movie
  (`ultrawide::MoviePlaying`). A level start and a portal reset (`R`, `PortalResets`: the game sends it while it loads) start
  every seat over, so does a figure placed, swapped or put back. Otherwise the log says `player N's figure has not played in
  this level yet: not out of health`. A death in a level's first 20 s gets no cross (the game still asks). [V] Swap Force, a new
  game from the title with Eruptor on the portal: the tutorial's ask at its start logs that line, no cross
  (`ArkeyanToyboxInPlayTest` checks each case: seat filled before the level, level change, portal reset, menus and movies, another
  figure, two seats).
- **Not with a real toy on a mixed portal** (launcher issue #528): the game numbers its players by the order the figures
  reached it, and the Toy Box seats the virtual figures first and a real toy on the first free seat, so the game's Player 1
  may be the Toy Box's Player 2. Seen: a real figure taken off, the game asked for its player, and the virtual swapper on
  the Toy Box's Player 1 got the cross while it still played. Once a real toy has been on a player seat in the level
  (`InPlay::RealToy`, from `FollowPrompt`), no ask marks a figure until the next level; the log says `player N: a real toy
  is in this level, the game's players may not be the seats: not out of health`. The cross is only information, so the
  Toy Box leaves it out where it cannot tell whose it is.
- **The test** (`tools/regress/out_of_health.sh <game> <disc>`, in `tools/test_all.sh`, [V] on the three games): the
  Toy Box's own script has two test aids, `prompt=1d` (the game asks player 1 for 3 s and says its Skylander died; `prompt=2`
  without the d) and `level` (a level starts): an Eruptor on Player 1, `level` at 30 s, `prompt=1d` at 32 s (too early: `has not
  played in this level yet`), `prompt=1d` again at 58 s (the Toy Box opens, the log says `player 1's figure is out of health`),
  a shot, `level` at 66 s, a shot: the first has the Toy Box's danger red (0xF85149) in quantity (the cross, about 1700 pixels),
  the second none.

## Opens by itself, and the overview (smart portal)

When the game asks for a figure (`[portal] toybox_auto_open`, on by default, emulated portal only) the Toy Box opens on
that player's seat and closes when the prompt goes away. Delete (or X, then A) takes a figure off a seat, Delete on a
card takes that figure off its seat, the Figure page has a "Take off" line. [portal.md](portal.md).

### Pause

Offline, the Toy Box drawn over the game pauses it while the player picks a figure (opened with a key, a pad combination
or touch), always, with no setting; closing it resumes the game. It does not pause while the game asks for a figure
(its "place a Skylander" prompt, whoever opened the Toy Box): the game is already waiting, its portal sounds go on, and
in co-op the other player keeps playing. Online never pauses, nor do the F3 menu's pages or the launcher's Toy Box
window (the link). A figure put on the Skylander seat of the player who opened it (the prompt's player when the prompt
opened it) closes it (`puton::Closes`, `Model::ownSeat`); a vehicle, trap, magic item or the other player's seat leaves
it open.

`host/pause.h`: the host loop sets the pause each frame (`ToyboxPausesGame()`). While it is set, the interrupt thread
delivers no vertical blank (graphics interrupts still go through), the audio driver calls no client and outputs
silence, and the guest's clocks stand still: `ppc_mftb`, `KeQuerySystemTime` and the timestamp bundle read the raw time
less the time spent paused (`hostpause::Clock`, `ArkeyanPauseTest`), so the first frame after a resume sees no long
step. The log says `[pause] the game is paused` and `[pause] the game resumes`.

### Swapping without an empty portal (0.9.6, issue #40)

The wheel, the in-game Toy Box and the window's link `put` all use `Model::PutOn`; player swaps use `SwapPlayers`.
Previously these removed the old card before `PlaceCard` loaded and placed the new one, with a separate operation for
each swapper half. A game thread could read an empty portal between them, for as many reads as loading took. Its
adapter then reported a real figure prompt: after three stable polls, `FollowPrompt` opened the Toy Box. The
`has not played in this level yet: not out of health` check only prevented a health mark; it did not prevent opening.

`Model::ReplaceCards` now plans the affected slots together. `PortalReplaceFigures` loads and locks every replacement
before committing the whole batch through `PortalSlots::Replace`. The status and block commands use that same slot
mutex: they see the old card or the new card, including both swapper halves, never an intermediate empty portal.
Replacements set the changed bit so the game rereads them; since issue #17 an occupied slot is shown empty for one
status report first (below). A single figure replacing a swapper
also removes the unused bottom in that commit. A full portal can replace occupied slots; invalid slots, real slots,
an unreadable replacement or a failed lock leave the old figures and seats intact. The same boundary covers player
swaps, changing a swapper half in the Toy Box, and the next-figure hotkey. This is shared host code for Lux and Alchemy,
including the virtual seats of a mixed portal. Prompt detection is unchanged: an explicit take-off or Clear portal
still allows the game to ask and the Toy Box to open.

Verification:
- `ArkeyanToyboxSwapTest` (registered with `arkeyan_add_tests` and `tools/test_all.sh --quick`) uses only synthetic markers
  in memory: single and two-half replacements, player swaps, a full portal, rejected batches, concurrent status reads
  and an actual removal followed by a stable prompt. `ArkeyanToyboxInPlayTest` checks the existing health eligibility.
- With dependencies available: build those two targets and run
  `ctest --test-dir <build> -R 'ArkeyanToybox(Swap|InPlay)Test' --output-on-failure`.
- Play check still required: in each game, swap from the wheel, F6 Toy Box and separate Toy Box window, with Player 1
  alone and with Player 2 present; include swapper-to-swapper, single-to-swapper and swapper-to-single where supported.
  The log must show the replacement's `placed` and `P1: ... on slot ...` lines (both slots for a swapper), then
  `the game took ...`, without a new `prompt for player 1` / automatic `open` episode caused by the swap. A link `put`
  must finish with `put P1: done`. With portal traffic logging, the occupied player's presence bits must never all be
  zero during the swap; the replacement is reported present and changed. Finally take the figure off explicitly:
  the game's prompt and the Toy Box's automatic opening should still occur. No game or launcher was run for this fix.

### A quick swap the game missed (issue #17, launcher #95)

Imaginators, emulated portal: a wheel swap made while the previous figure's arrival was still loading (its
`MagicMoment Loading Thread` just started) was never read. The slot went from `11` (present, changed) straight to
`01`, with no `the game took` line; the game asked for a Skylander while the Toy Box kept the figure on its seat and
refused it again ("is already there"). A real portal never changes a toy in place: a hand lifts it first.

- `PortalSlots::Replace` (`runtime/host/portal_slots.h`): when any slot of the batch is occupied, the old figures leave
  at once and every new one waits (`Slot::pending`). The next status report shows those slots `10` (removed), the one
  after `11` with the new figures; block reads in between fail as on an empty slot, so no write reaches the new figure
  for the old one. A swapper's halves and a player swap still arrive in the same report. A batch onto empty slots only
  is placed at once. The host side (`Holds`, `SlotPath`, `SlotOfSerial`, `Place`) counts a waiting figure as on the
  portal, so its lock and slot stay taken. The gap is one report: the Toy Box only opens after three stable polls of
  the game's prompt, unlike the load-long gap of #40.
- `Model::PutOn`: putting the same figure on its own seat places it again (a new removal and arrival) instead of
  answering "is already there", taken by the game or not; its `previous` figure is kept. It is the way out of the case
  below that no portal traffic shows.
- `Model::Retake` (`host/toybox/retake.h`): a figure the game still has not read 1 s after a swap is put on again,
  then after 2 s and 4 s (three times at most; the player's next change starts over). Giants shows such a figure as
  loading for good when it arrives while `tfbLoadThread` loads the previous one, Imaginators often leaves it unread
  during its `MagicMoment Loading Thread`; putting it on again by hand always recovered. Log:
  `[toybox] P1: the game has not taken <name>: put on again (1 of 3)`.
- Held swaps (`host/toybox/arrival.h`, `Model::PutOn`, `Model::ReleaseHeld`): while the game brings a figure in
  (`game::FigureArriving`), or for 1 s after the Toy Box put one on that the game has not taken yet, a new pick for a
  seat waits instead of going on. One per seat, the last pick wins; it goes on as soon as the arrival ends, after 5 s at
  most. The player sees a toast with the figure's card, "P1 next: Spyro (once the game is ready)". Putting the seat's
  own figure on again is never held, and it drops a held pick for that seat. The re-place waits for the arrival too.
  Log: `[toybox] P1: Spyro held: the game brings a figure in`, then `[toybox] P1: held 1.8 s, put on now`.
- The arrival per game (`games/*/<id>/adapter.cpp`, from what the prompt already reads; the classifiers are in
  `ArkeyanPortalTest`):

  | Game | Arriving while |
  |---|---|
  | Giants | the "Portal Control" state is `Magic Moment - 1` to `- 4 - Show Minion` (not `- Z - Canceled`) |
  | Swap Force, Imaginators | `CMagicMoment` in Activating, SpawnOutLevel, ConfirmRegister, IdleOutro, Load, SpawnShapeshifter, PlayIntro, TransitionOut, SpawnInLevel (1, 2, 6 to 12), Imaginators' TakeHudPortrait (21) |
  | SuperChargers | the same states in its numbers, with FirstVehicleSequence (1, 2, 6 to 13) |
  | Spyro's Adventure | the prompt object's mode is 4 (a figure comes in) |
  | Trap Team | never (its portal state is not read): only the 1 s after a placement |

  The names come from each disc's `EMagicMomentState` table; Giants' window is the one the traces showed
  (2026-11-14: swaps made in `Magic Moment - 2` to `- 4` were dropped or cancelled, those made in `In Game - 0 - Idle`
  came in). Not checked in play yet for Swap Force, SuperChargers, Imaginators and Spyro's Adventure.
- Taken means the title read the new figure's block 0 (`PortalSlotSeen::headRead`, `retake::Taken`): a fresh read
  always starts there (Giants: `0 1 8 24 11 2D ...`). With `ARKEYAN_PORTAL_LOG=1`, each stuck Giants swap showed one read
  of another block (`31`, `3`, `25`), the tail of the previous figure's read, then `Magic Moment - Z - Canceled` and
  `Loading_Text` for good; counting any read as taken had logged `the game took ... 0.0 s` and skipped the re-place.
- The swap's prompt (forge #29, launcher #97). Swap Force answers the removal's report with its `CMagicMoment` prompt,
  steady for the tracker, and leaves the figure that arrives in the next report unread until a re-place: every wheel
  swap showed the prompt and opened the Toy Box for one to two seconds. `retake::PromptGate`
  (`host/toybox/retake.h`, used by `FollowPrompt`): a prompt for a seat whose figure the Toy Box put on, not read yet,
  a re-place still to come (`retake::Holds`), keeps the banner but does not open the Toy Box. Once the hold ends with the
  prompt still up for 1 s (the last re-place done, the figure taken yet asked again, the seat emptied), it opens as for
  any prompt. While the game asks for that seat the first re-place comes after 0.3 s instead of 1 s
  (`retake::AskedWaitNs`, `Model::askedSeat`). Log: `[toybox] prompt for player 1: the figure just put on is not read
  yet, no Toy Box`, then `put on again (1 of 3)` and `the game took`.
- Proof: `ArkeyanToyboxSwapTest` (each replacement's `10` then `11`, a second swap before the removal's report, a
  take-off during it, a full portal, pairs never torn under concurrent reads, the re-place schedule, the prompt gate). Played
  (2026-11-14, macOS, emulated portal), before `Retake`: Imaginators (Europe) and Giants take fast wheel swaps far more
  often than with 0.9.6, and putting a missed figure on again works in both.
- Left: Giants can read a figure in full and never start its arrival (no `Magic Moment - 1` state, no
  `tfbLoadThread`, `Loading_Text` for good), seen once on a swap made right after a re-place. Its traffic is the same
  as a figure taken; only the game's own state shows it, so it is left to the player: putting the figure on again
  recovers. Imaginators' `took ... 0.0 s` then `prompt for player 1` is likely the stray read above; not traced there.
  Each swap now shows the game's `203_PortalError_TagTypeNotOnPortal` state for a moment (the removal's report); a
  prompt it raises no longer opens the Toy Box while the new figure waits (the swap's prompt, above).
