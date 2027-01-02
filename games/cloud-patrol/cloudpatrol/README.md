# games/cloud-patrol/cloudpatrol/: Skylanders Cloud Patrol (Android)

> **Purpose:** what is in Cloud Patrol's game folder and how far the port goes · **Status:** current (2026-12-24) · **Tags:** [Android]

The mobile game, from the player's own Android copy: version code 39758, `armeabi-v7a` libraries. Unlike Battlegrounds
and Lost Islands it is a **Unity 4.3.3** game: its engine is `libunity.so`, its own code is C# run by `libmono.so`, and
`libmain.so` loads them from Java. The three are translated together, in that order:
`ArkeyanArmRecomp libmain.so <folder> 10000000 libmono.so libunity.so libbedrock.so`
([several libraries](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/toolchain/armrecomp.md#several-libraries)). The player kit builds it from the
player's APK and OBB (`game.txt`), its C# included.

**Status:** on Windows, the libraries' initializers run, `ANativeActivity_onCreate` too, `NativeLoader.load` opens the
engine, and `hooks.cpp` plays Unity's Java player: the package and the OBB, `initJni`, then a `UnityMain` thread that
gives the surface and the size and draws. The first frame starts Mono, kept to code compiled ahead of time
(`mono_jit_set_aot_only`): the C# runs through its garbage collections, starts Bedrock (the publisher's online library,
`libbedrock.so`, through Java's `System.loadLibrary`), finds its OBB as Google Play's downloader does, loads its
ranks and starts the title's music. Unity decompresses its ETC2 textures with Qualcomm's `Qonvert`, Thumb code that is
not translated: `hooks.cpp` decodes them on the host in its place. FMOD plays through its Java class
([Sound](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/README.md#sound)). The touches reach Unity as `MotionEvent`s and Back as a `KeyEvent` (the pause screen), its
language is the launcher's (English, French, German, Spanish, Italian, through `java.util.Locale`), its settings and
cloud save are kept (`SharedPreferences`, `CloudStorage/` in the storage folder), and the first tutorials play: the
title, the intro, a tap shoots a troll, the score counts, the next area loads.
The Windows, macOS and Linux kits each build it from the APK, and it plays the same on the three: their
compilers (llvm-mingw's clang, Xcode's clang, zig) assemble the C# into the same code, data and relocations.

An exception the C# catches resumes in the catching method
([ArmRecomp](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/toolchain/armrecomp.md#the-generated-code)).

A figure on the portal or in the Toy Box unlocks its Skylander: the portal library and the toy link are answered on
the host ([portal.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/portal.md#a-unity-game-the-portalcontroller-library)).

The Android kit builds it on the device too: the game runs once, installed, to compile its C#
([android.md](https://github.com/arkeyan-forge/forge/blob/main/docs/release/launcher/android.md#a-unity-games-c)).

Not done: a whole playthrough, Bedrock's other online answers (`BR_INVALID_PARAMETER`).

## The C# ahead of time
Mono finds a module beside each assembly (`<name>.dll.so`, by `dlopen`) and its tables by `dlsym`. They are made with
the game's own `libmono.so`, translated: with `ARKEYAN_MONO_AOT=<assembly>` the program opens no window and runs
`mono_main --aot=full,asmonly` on `mono/lib/mono/2.0/<assembly>` of its data folder (the APK's `Managed` assemblies
copied there), which writes `aot/<assembly>.s` and ends the program
([`mono_aot.h`](https://github.com/arkeyan-forge/runtime-mobile/blob/main/mono_aot.h)). A translation of `libmain.so` and `libmono.so` alone is enough
for it, and takes seconds: the ten assemblies compile in under 30 seconds. The kit then makes each module with LLVM
([`tools/arkeyan-builder/mono_aot.h`](https://github.com/arkeyan-forge/builder/blob/main/mono_aot.h)): each entry of a table of identical stubs
(`specific_trampolines`, `static_rgctx_trampolines`, `imt_thunks`, the `plt`) gets a symbol of its own whose size spans
its instructions and not the word after them, so the translator takes each for a function; the subsections are laid
out in order (LLVM's assembler has none, and crashes on a forward difference across them); then
`clang --target=armv7a-linux-androideabi -mfloat-abi=softfp -mfpu=vfpv3 -c`. The objects are translated with the
libraries, after them, as they are ([several libraries](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/toolchain/armrecomp.md#several-libraries)):
`ArkeyanArmRecomp libmain.so <folder> 10000000 libmono.so libunity.so libbedrock.so <modules>.dll.so`. The kit does
all of it ([Android games](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/arkeyan-builder.md#android-games), `game.txt`).

Mono's own signal relay is Thumb, which the translation leaves out: `hooks.cpp` puts the host's `sigaction` at its
address, and the signals of the garbage collector reach the game's handlers ([Signals](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/README.md#signals)).

| File | What |
|---|---|
| `hooks.cpp` | the package, the activity's class, the Java answers the engine asks for, and what Unity's Java player does (`com/unity3d/player/UnityPlayer`) |

The host: [docs/runtime/android_guest/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/android_guest/README.md).

## Build it
`cmake -DARKEYAN_CLOUDPATROL_ARM_DIR=<folder>` with the translation in `<folder>`; the program takes the image, the OBB,
the APK's `assets` folder and a data folder, as the other Android games do. Unity reads its data in the package itself:
put the APK beside the `assets` folder as `game.apk` (the game sees it at `/data/app/<package>-1.apk`).
