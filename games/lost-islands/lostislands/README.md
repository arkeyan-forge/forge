# games/lost-islands/lostislands/: Skylanders Lost Islands (Android)

> **Purpose:** what is in Lost Islands' game folder, how it is translated and started, and what works · **Status:** current (2026-12-19) · **Tags:** [Android]

The mobile game, from the player's own Android copy: version 2.0.2 (code 2551671), `armeabi-v7a` library, Alchemy. The
player kit builds it; it is not one of `ARKEYAN_GAME`'s.

**Status:** the library translates whole and runs at 30 or 60 FPS on Windows, from the title screen to the introduction, the
age question and the tutorial on the island. The game saves, and starts again from its save. macOS and Linux untried.

| File | What |
|---|---|
| `game.txt` | its name, its version and the player's files Arkeyan-Builder accepts ([Android games](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/arkeyan-builder.md#android-games)) |
| `hooks.cpp` | the package, the answers to the game's Java methods (screen, language, version, keyboard), the portal |
| `frame_rate.cpp`, `frame_rate.h` | 60 FPS: the main loop's wait, and what the game counts in frames |
| `art.json` | its logo and background in the data file, for the launcher |

The publisher's online library and the saves are the ones of
[Battlegrounds](https://github.com/arkeyan-forge/battlegrounds/blob/main/battlegrounds/README.md) (`bedrock.cpp`, `offline.cpp`): the two games call the same functions. The
host itself: [docs/runtime/android_guest/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/README.md).

## Figures
The game reads the figures of a portal, through its own portal screen: a click on the village's portal, from village
level 2 on, as on a device. A figure unlocks its Skylander with its Magic Moment, and the game writes in it that it was
used there. It takes the characters of the first four games and the sidekicks (137 in its table, and the Swappers' bottom
halves), no magic item, trap or vehicle. Dark Spyro and the four Legendary toys of Spyro's Adventure are known by variant
0 only: `hooks.cpp` gives that for the `0x0402` and `0x0403` they carry. How it is wired:
[portal.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/portal.md).

## Install it
```sh
Arkeyan-Builder --iso <the .xapk, or the .apk with its .obb beside it> --out <game folder> --kit <kit folder>
```
Only the original 2.0.2 is accepted. The program then starts without arguments; its saves are in the game's saves folder
(`device/`), or in `ARKEYAN_SAVE_DIR`. It speaks English, French, German, Spanish and Italian
([settings](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/README.md#settings)).

## Build and run from the source
The library is `lib/armeabi-v7a/libLostIslands.so` of the APK, `<assets>` is the APK's `assets/` folder, and the OBB is
the `main.2551671...obb` file. All of it stays in `private/`.
```sh
ninja -C build ArkeyanArmRecomp
build/tools/recompilers/armrecomp/ArkeyanArmRecomp <libLostIslands.so> private/lostislands/arm
cmake -S . -B build -DARKEYAN_LOSTISLANDS_ARM_DIR=$PWD/private/lostislands/arm
ninja -C build -j4 ArkeyanLostIslands
build/ArkeyanLostIslands private/lostislands/arm/image.bin <OBB> <assets> <empty data folder> 20
```
The last argument is a duration in seconds; without it the game runs until its window is closed.

The left button is a finger, the wheel zooms, and the keyboard types into the game's own text field (Enter ends).

## What the game expects
- `getFakeMAC()` gives a text: the start waits for it.
- The title screen goes on only once every check of `ActivateHelper.readyToLoad` is over. Two of them wait for the
  library's event 5 (the content's download is complete): one for the download the library starts by itself after the
  sign-in, one for the download the game asks for. Event 6 (failed) opens a message that asks for a connection.
- `brGetMakeGoodReward` answers an error: a 0 makes the game read a reward nobody wrote.
- The main loop (`igMain`) sleeps until a 30th of a second has passed. Most of the game is given the time since the last
  frame, and its physics has a fixed step of its own, so a shorter wait is enough at 60. Counted in frames, and adjusted
  by `frame_rate.cpp`: the menus' scrolling lists, the camera's recentring, a character's fade, the counters at the top.
- The age question opens the keyboard (`AndroidKeyboardInterface`), reads its text at each frame and draws it.
- The shop's products are known by name (`gempack1`...). Each purchase is given once, then cleared. It is
  ready one second after the request: the game opens its waiting window meanwhile, and an earlier answer is lost.
- The shop asks for a player signed in (status 3 or 4) and gives up after ten seconds otherwise: `hooks.cpp` answers 3
  to the game, while the library stays offline.
- The launcher's page plays the title's theme, `MU_Title_01` ([game_music.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/game_music.md)).
