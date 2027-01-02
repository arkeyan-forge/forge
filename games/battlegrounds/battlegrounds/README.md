# games/battlegrounds/battlegrounds/: Skylanders Battlegrounds (Android)

> **Purpose:** what is in Battlegrounds' game folder, how it is translated and started, and what works · **Status:** current (2026-12-19) · **Tags:** [Android]

The mobile game, from the player's own Android copy: version 1.3.3, `armeabi-v7a` library, Alchemy 7.11. The player kit
builds it; it is not one of `ARKEYAN_GAME`'s.

**Status:** the library translates whole, starts, initializes the engine, the scripts and the sound, and runs its frame
loop at 60 FPS (30 on a device). The tutorial plays with the mouse or a controller on Windows. Saves are kept,
the shop is free and the sound plays. On macOS and Linux it starts and draws its first scene; the rest there is untried.
On Android (an x86-64 emulator) it plays the tutorial full screen and sideways, with the fingers.

| File | What |
|---|---|
| `game.txt` | its name, its version and the player's files Arkeyan-Builder accepts ([Android games](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/arkeyan-builder.md#android-games)) |
| `hooks.cpp` | the package, the answers to the game's Java methods (screen, language, version code), the fix to the scripts' numbering, 60 FPS, the portal |
| `bedrock.cpp` | the publisher's online library, answered as it is without a network; [Lost Islands](https://github.com/arkeyan-forge/lost-islands/blob/main/lostislands/README.md) uses it too |
| `art.json` | its logo and background in the data file, for the launcher |
| `offline.cpp` | what its servers kept, kept here: the saves and the purchases (`ArkeyanBattlegroundsOfflineTest`) |

## 60 FPS
The main loop sleeps to 1/30 s; `hooks.cpp` paces it to 1/60 s instead (`PaceFrame`), whatever the display's rate. The
game keeps its speed: the loop measures the time that really went by, which the scripts, the animations and the menus
take, the physics has steps of 1/60 s and `FixedUpdateSystem` of 1/15 s, both fed with it. Only the scripts'
`YieldFrames` counts frames: more than one is doubled. `ComponentUpdateBalancer`, which updates some components every
few frames, needs nothing.

The host itself: [docs/runtime/android_guest/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/README.md).

## Figures
The game reads the figures of a portal, as the consoles' do: one or two Skylanders of Spyro's Adventure, Giants or Swap
Force (93 in its data, the decos it tells apart included) and the Treasure Chest, put on at any time after the tutorial.
A new one unlocks its Skylander with its Magic Moment, and the game writes levels and abilities back into it. Its
scripts keep the portal off on the title screen and in the tutorial (`GameFlow.powerOnPortal`). The first Swap Force
figure opens the game's own prompt for its Swap Force tutorial, and is not unlocked before that tutorial is done. How it
is wired: [portal.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/portal.md).

## Install it
```sh
Arkeyan-Builder --iso <the .xapk, or the .apk with its .obb beside it> --out <game folder> --kit <kit folder>
```
Only the original 1.3.3 is accepted. The program then starts without arguments; its saves are in the game's saves folder
(`device/`), or in `ARKEYAN_SAVE_DIR`. It speaks English, French, German, Spanish and Italian
([settings](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/README.md#settings)).

On Android the launcher's kit does the same on the phone (`--apk-key`): the result is the app `org.arkeyan.game.battlegrounds`
(`libgame.so`, SDL's activity), which reads `game-image.bin` and `game-files/` from the games folder
(`ARKEYAN_GAMES_DIR`, else the data root's `Battlegrounds/`), and writes its log there too. A tap shorter than 60 ms is
held that long, or the game, which reads its fingers once a frame, misses it (`consoles/mobile/fingers.h`).

## Build and run from the source
The library is `lib/armeabi-v7a/libBattleGrounds.so` of the APK, `<assets>` is the APK's `assets/` folder, and the OBB is the
`main.29...obb` file. All of it stays in `private/`.
```sh
ninja -C build ArkeyanArmRecomp
build/tools/recompilers/armrecomp/ArkeyanArmRecomp <libBattleGrounds.so> private/battlegrounds/arm
cmake -S . -B build -DARKEYAN_BATTLEGROUNDS_ARM_DIR=$PWD/private/battlegrounds/arm
ninja -C build -j4 ArkeyanBattlegrounds
build/ArkeyanBattlegrounds private/battlegrounds/arm/image.bin <OBB> <assets> <empty data folder> 20
```
The last argument is a duration in seconds: the program exits with 0 if a frame was presented. The 215 translated files
take about two and a half minutes to compile with four jobs.

## What the game expects
- `getBuiltObb()` true and `getVersion()` 29: it then opens
  `/sdcard/Android/obb/<package>/main.29.<package>.obb`; otherwise it looks for loose files and stops.
- Bedrock's results are 0 for success and 1 for an error. A 0 from `brContentGetManifestItemsForId` without items makes
  the start loop for ever.
- The scripts call the library's functions by number, and those of 1.3.3 were built without one function the library
  has (`debugWebsiteSetSubDir`): the seven after it are off by one. `hooks.cpp` takes it out of the list.
- The sign-in is followed by events sent from `brUpdate`, not only by asking: without event 22 the game stays at
  "Connecting...". It plays as "signed in anonymously, offline" (5).
- The game keeps its save only in Bedrock's cloud storage: `<data folder>/saves/<name>`, the game's metadata then its
  data behind an 8-byte header. The first save comes with the first cheese; the title screen shows once there is one.
- The shop needs `brGetConnected` to answer 1 and event 14 (the catalogue is there). Every product is free: a request
  is a finished task, then a stored purchase with status 9 that the game reads, gives and clears.
- Event 5 (the content's download is complete) follows the sign-in and each download the game asks for, with nothing new.
- An online page (`brDisplayUserInterface`) darkens the screen until its close callback, in the settings, is called.
- The OBB keeps its own name: the game makes that name up from the package and the version.
- The frames start only once FMOD is initialized: it tries again at every frame without a message.
