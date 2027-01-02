# The Wii U host's system: threads, files, saves, pads

> **Purpose:** what does the host answer for the console's system libraries, and where are a player's saves? · **Status:** current (2026-12-25) · **Tags:** [V]

## Threads, memory, time (`consoles/wiiu/coreinit/`)
- Each of the game's threads is a thread of the host, and they run at the same time: the console's rule of one running thread per core is not kept.
- `ARKEYAN_WIIU_THREADS=<seconds>` prints what each of the game's threads waits for.
- The time stops while the Toy Box pauses the game.

## Files (`consoles/wiiu/system/`, `runtime/disc/wiiu_title.h`)
- `/vol/content` is the game's folder, with the update's files over it when the player has added the update. Both folders are only read.
- The game's folder has `code/`, `content/` and `meta/`. A `.wua` holds the same and is read in place ([title_archive.md](title_archive.md)). A wrong folder, or an update alone, is refused with its reason.
- The network, the console's shop and the friends are answered as on a console without a connection.

## Saves
The game marks a save as damaged when another version wrote it, and offers to delete it. So each version has its own folder in the game's saves:

| Folder | Whose |
|---|---|
| `v1` | the game without its update |
| `v97` | the game with it; starts as a copy of `v1` the first time |

Nothing is copied back: what is played with the update stays there. A file is written whole, then put in place, with the backups of the other games.

## Pads and portal (`consoles/wiiu/input/`)
- Player 1 is the GamePad (keyboard, mouse, first pad); players 2 to 4 are Pro Controllers.
- Buttons go by their place. In the menus the bottom button accepts (`menu_buttons.cpp`, the engine's or the game's).
- The GamePad's touch screen: a game with `Adapter::menuPointer` gets a click on the TV's picture as a touch there while a menu is up
  (`input::MenuTakesTouches`); elsewhere the mouse stays the pad's.
- SuperChargers' and Imaginators' prompts in the levels hold their buttons in geometry, not in a texture: `prompts.cpp` folds the letters away as the model loads and
  gives the button a texture of ours, registered with the fonts' pages, for the glyphs to redraw (`over`: on an opaque picture).
- The portal is the console's USB one, answered by the host's: a real portal or the Toy Box. Its model is the one the game asks for
  (`LocalPortalModel`): Trap Team refuses a portal without a trap's place. A trap's voice goes to it as sound blocks (`HIDWrite`),
  [portal.md](../host/portal.md#the-speaker-trapteam-v-2026-11-02).

## Tests
`ArkeyanWiiuCoreinitTest`, `ArkeyanWiiuSystemTest`, `ArkeyanWiiuInputTest`, `ArkeyanWiiuTitleTest`: no game data.
