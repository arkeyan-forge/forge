# games/cloudpatrol/: Skylanders Cloud Patrol (Android)

> **Purpose:** what is in Cloud Patrol's game folder and how far the port goes · **Status:** current (2026-12-20) · **Tags:** [Android]

The mobile game, from the player's own Android copy: version code 39758, `armeabi-v7a` libraries. Unlike Battlegrounds
and Lost Islands it is a **Unity 4.3.3** game: its engine is `libunity.so`, its own code is C# run by `libmono.so`, and
`libmain.so` loads them from Java. The three are translated together, in that order:
`ArkeyanArmRecomp libmain.so <folder> 10000000 libmono.so libunity.so`
([several libraries](../../docs/tools/toolchain/armrecomp.md#several-libraries)). The player kit does not build it yet.

**Status:** on Windows, the three libraries' initializers run, `ANativeActivity_onCreate` too, and `NativeLoader.load`
opens the engine, whose `JNI_OnLoad` registers Unity's native methods. Unity's Java player does not call them yet, so the
C# code never starts.

| File | What |
|---|---|
| `hooks.cpp` | the package, the activity's class, and what Unity's Java player does once the activity is up |

The host: [docs/runtime/android_guest/](../../docs/runtime/android_guest/README.md).

## Build it
`cmake -DARKEYAN_CLOUDPATROL_ARM_DIR=<folder>` with the translation in `<folder>`; the program takes the image, the OBB,
the APK's `assets` folder and a data folder, as the other Android games do.
