# games/cloudpatrol/: Skylanders Cloud Patrol (Android)

> **Purpose:** what is in Cloud Patrol's game folder and how far the port goes · **Status:** current (2026-12-21) · **Tags:** [Android]

The mobile game, from the player's own Android copy: version code 39758, `armeabi-v7a` libraries. Unlike Battlegrounds
and Lost Islands it is a **Unity 4.3.3** game: its engine is `libunity.so`, its own code is C# run by `libmono.so`, and
`libmain.so` loads them from Java. The three are translated together, in that order:
`ArkeyanArmRecomp libmain.so <folder> 10000000 libmono.so libunity.so`
([several libraries](../../docs/tools/toolchain/armrecomp.md#several-libraries)). The player kit does not build it yet.

**Status:** on Windows, the three libraries' initializers run, `ANativeActivity_onCreate` too, `NativeLoader.load`
opens the engine, and `hooks.cpp` plays Unity's Java player: the package and the OBB, `initJni`, then a `UnityMain`
thread that gives the surface and the size and draws. The first frame starts Mono, kept to code compiled ahead of time
(`mono_jit_set_aot_only`): the C# runs, with its exceptions and `finally` blocks, up to the first garbage collection.
There Mono's collector stops the other threads with a signal (`tkill`), which the host does not send yet; it also reads
their registers on their stacks, where translated code keeps r4-r11 in the host's locals instead.

## The C# ahead of time
Mono finds a module beside each assembly (`<name>.dll.so`, by `dlopen`) and its tables by `dlsym`. They are made with
the game's own `libmono.so`, run under `qemu-arm` with a small program that calls `mono_main` (with `GC_DONT_GC=1`):
`--aot=full,asmonly` writes an assembly file per assembly. Before GNU binutils for ARM assemble and link them (as
`-shared`, keeping the static symbols), each entry of mscorlib's tables of identical stubs (`specific_trampolines`,
`static_rgctx_trampolines`, `imt_thunks`, the `plt`) gets a symbol of its own whose size spans its instructions and not
the word after them: the translator then takes each for a function. The modules are translated with the libraries,
after them: `ArkeyanArmRecomp libmain.so <folder> 10000000 libmono.so libunity.so <modules>.dll.so`.

Mono's own signal relay is Thumb, which the translation leaves out: `hooks.cpp` puts the host's `sigaction` at its
address, and no signal reaches the game.

| File | What |
|---|---|
| `hooks.cpp` | the package, the activity's class, the Java answers the engine asks for, and what Unity's Java player does (`com/unity3d/player/UnityPlayer`) |

The host: [docs/runtime/android_guest/](../../docs/runtime/android_guest/README.md).

## Build it
`cmake -DARKEYAN_CLOUDPATROL_ARM_DIR=<folder>` with the translation in `<folder>`; the program takes the image, the OBB,
the APK's `assets` folder and a data folder, as the other Android games do. Unity reads its data in the package itself:
put the APK beside the `assets` folder as `game.apk` (the game sees it at `/data/app/<package>-1.apk`).
