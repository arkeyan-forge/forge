# games/cloudpatrol/: Skylanders Cloud Patrol (Android)

> **Purpose:** what is in Cloud Patrol's game folder and how far the port goes · **Status:** current (2026-12-20) · **Tags:** [Android]

The mobile game, from the player's own Android copy: version code 39758, `armeabi-v7a` libraries. Unlike Battlegrounds
and Lost Islands it is a **Unity 4.3.3** game: its engine is `libunity.so`, its own code is C# run by `libmono.so`, and
`libmain.so` loads them from Java. The three are translated together, in that order:
`ArkeyanArmRecomp libmain.so <folder> 10000000 libmono.so libunity.so`
([several libraries](../../docs/tools/toolchain/armrecomp.md#several-libraries)). The player kit does not build it yet.

**Status:** on Windows, the three libraries' initializers run, `ANativeActivity_onCreate` too, `NativeLoader.load`
opens the engine, and `hooks.cpp` plays Unity's Java player: the package and the OBB, `initJni`, then a `UnityMain`
thread that gives the surface and the size and draws. The first frame starts Mono, which stops where it makes its own
machine code (its trampolines): C# runs only once Mono runs ahead of time, from modules translated at install.

| File | What |
|---|---|
| `hooks.cpp` | the package, the activity's class, the Java answers the engine asks for, and what Unity's Java player does (`com/unity3d/player/UnityPlayer`) |

The host: [docs/runtime/android_guest/](../../docs/runtime/android_guest/README.md).

## Build it
`cmake -DARKEYAN_CLOUDPATROL_ARM_DIR=<folder>` with the translation in `<folder>`; the program takes the image, the OBB,
the APK's `assets` folder and a data folder, as the other Android games do. Unity reads its data in the package itself:
put the APK beside the `assets` folder as `game.apk` (the game sees it at `/data/app/<package>-1.apk`).
