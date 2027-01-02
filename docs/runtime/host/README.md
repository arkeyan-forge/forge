# Host: portal, figures, collection, Toy Box, art, the runtime's launcher window

> **Purpose:** what does the host side of the runtime add on top of the console (portal, figures, the shared collection, the Toy Box, the disc's pictures, the `--launcher` window), and which page answers what? · **Status:** current (2026-10-26) · **Tags:** [Xbox] [Lux] [Alchemy] [SSA] [Giants]

## What it is

Everything the player touches that the Xbox 360 did not provide by itself: a Portal of Power (real through HID or USB,
or emulated from figure dumps), the figure tag library, one figure collection shared by every game and Arkeyan Launcher,
the in-game Toy Box (figure manager and quick-swap wheel), each game's pictures read from the player's disc, and the
runtime's own first-run window. The window, input and audio output are covered in [xbox360/](../xbox360/README.md).

## Where the code is

| Code | What |
|---|---|
| `consoles/xbox360/kernel/portal.cpp`, `runtime/host/portal*.cpp`, `consoles/xbox360/host/uwp/portal_backends.cpp` | the portal: xam ordinals, backends (emulated, HID, USB, async, stall), identity, prompt watcher, probe |
| `games/*/<id>/<id>_portal_prompt.*`, `games/*/<id>/adapter.cpp` | each game's prompt reader |
| `runtime/host/figures/` | the tag library: crypto, tag, data, catalogue, `figure_test.cpp` |
| `runtime/host/collection/` | the shared collection: catalogue, collection, icons, json, datadir, save backups; the achievements' XDBF reader and cache (`achievements`), the unlocks and play time (`progress`) |
| `runtime/host/toybox.cpp`, `runtime/host/toybox/{model,draw}.*`, `runtime/host/imgui_software.cpp` | the Toy Box |
| `common/host/toybox_link.*`, `toybox_socket.*`, `toybox_remote.*` | the link to the launcher's Toy Box window ([toybox_link.md](toybox_link.md)) |
| `runtime/host/room_link.*`, `room_client.*`, `toybox/room_rows.h` | the online room in F3, kept by the launcher ([netplay.md](netplay.md#the-room-in-the-games-menu-xbox)) |
| `runtime/netplay/` | online play in input lockstep, the deterministic netplay mode, rooms ([netplay.md](netplay.md)) |
| `runtime/host/art/` | the disc's pictures (Lux `strm`/APKF, Alchemy IGA/IGZ, Xenos texture decoding, the PNG cache) |
| `runtime/host/profiles.*`, `consoles/xbox360/kernel/xam_user.cpp` | the player profiles (name, picture, XUID) served as the console's gamer profiles |
| `common/host/cheats.h`, `engines/alchemy/cheats.cpp` | the cheats each game offers ([cheats.md](cheats.md)) |
| `runtime/host/launcher*.cpp` | the disc check, and what a game opened on its own reads |
| `common/resources/collection/catalogue.json` | every toy of the six games (271), seats and accepts per game |

## How to test it

- Unit tests, all in `tools/test_all.sh` ([testing.md](../../getting-started/testing.md)): `ArkeyanPortalTest`,
  `ArkeyanPortalAsyncTest`, `ArkeyanFigureTest`, `ArkeyanCollectionTest`, `ArkeyanDatadirTest`, `ArkeyanSavesTest`, `ArkeyanProgressTest`, `ArkeyanAchievementsKernelTest`, `ArkeyanArtTest`,
  `ArkeyanRuntimeLauncherTest`, `ArkeyanProfilesTest`.
- A game run with a figure: `ARKEYAN_PORTAL=emulated`, a scratch `ARKEYAN_COLLECTION`, `ARKEYAN_PORTAL_PLACE=<dump>.sky`,
  `ARKEYAN_PORTAL_LOG=1`; `ARKEYAN_TOYBOX_SCRIPT` drives the Toy Box ([figures.md](figures.md#tests)).
- `--portal-probe` for real hardware ([portal_probe.md](portal_probe.md)); `--portal-toys`, a real portal's toys while no
  game runs ([portal_toys.md](portal_toys.md)).

## Gotchas

- The default portal mode is `auto`: a real portal plugged in at launch wins, else the emulated one
  ([portal.md](portal.md#backends-xbox)).
- Real portal I/O never runs on the title's threads (`AsyncPortal`): a blocking HID write froze Windows games.
- Never point a test at the user's real collection: always a scratch `ARKEYAN_COLLECTION`.
- A figure keeps every byte a game does not know; Spyro's Adventure never touches Giants' extra areas
  ([figures.md](figures.md#data-rules-one-figure-every-game-lux-alchemy)).

## Pages

| Page | Answers |
|---|---|
| [portal.md](portal.md) | The portal protocol, the backends and the default mode, the portal light, the portal's identity, the prompt watcher, the overview |
| [portal_probe.md](portal_probe.md) | `--portal-probe`: is a real portal reachable (the canonical JSON contract)? |
| [portal_toys.md](portal_toys.md) | `--portal-toys`: read and write a real portal's toys for the launcher, no game (the JSON contract) |
| [figures.md](figures.md) | The tag format, crypto, progress fields, levels, Giants' areas, the toys each game accepts, portraits, the Toy Box controls, tests |
| [collection.md](collection.md) | The shared collection: one folder for every game (format, locks, backups, migration) |
| [collection_api.md](collection_api.md) | The collection library's API for a UI (launcher, Toy Box) |
| [toybox_ux.md](toybox_ux.md) | The Toy Box and figure management UX design (screens 1 to 12, what is built, what is design) |
| [second_screen.md](second_screen.md) | The 3DS's bottom screen and the GamePad's: in a corner, swapped, hidden or in a window of their own |
| [ingame_ui.md](ingame_ui.md) | The in-game interface's one design: type, spacing, palette, motion, focus, TV safe area; the toast and achievement card, the F3 sheet |
| [profiles.md](profiles.md) | The player profiles a game shows: `ARKEYAN_PLAYER_*` / `ARKEYAN_PLAYER2_*` (name, picture, XUID), the names the fonts draw, the gamer picture, where each game shows them |
| [gamemenu.md](gamemenu.md) | The F3 menu (volume, FPS counter, live settings), the problem report file, and how a crash names the guest function |
| [game_music.md](game_music.md) | Each game's main menu theme from the disc (Wwise, FMOD) decoded by Arkeyan-Builder for Arkeyan Launcher's game page |
| [game_art.md](game_art.md) | Each game's logo, background and portraits from the disc: the provider, the cache, the rule for a toy's picture |
| [game_data.md](game_data.md) | Copying the disc's files into the game folder (no disc image needed afterwards): the copy, its manifest, the reader's folder mode |
| [runtime_launcher.md](runtime_launcher.md) | How a game finds and checks its disc image or copied game data, and a game opened on its own (not Arkeyan Launcher) |

Related: [games/spyros-adventure/lux/portal_title_side.md](../../engines/lux/portal_title_side.md) (what the title's portal driver
expects), [release/launcher/](../../release/launcher/README.md) (Arkeyan Launcher).
