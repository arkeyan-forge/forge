# Android: the toolchain and the kit

> **Purpose:** how the arm64 Android toolchain, kit and runtime are built and checked, and what Android allows a launcher to run · **Status:** current (2026-12-08; first two steps of the Android port, launcher issue mflr0/Arkeyan-Launcher#302) · **Tags:** none (host product)

## Why a toolchain inside the app
An Android app with a current `targetSdk` (29 and later) may neither run nor load a file of its own data folder
([Android 10 behaviour changes](https://developer.android.com/about/versions/10/behavior-changes-10#execute-permission)).
Code runs only from an installed APK's native library folder, which Android fills at install with the APK's files
named `lib*.so` (with `extractNativeLibs="true"`). So the programs that build a game on the device are executables
under such names, shipped in the launcher's APK:

| File | Program | Note |
|---|---|---|
| `libclang.so` | clang (LLVM 23.1.7), C and C++ | run with `--driver-mode=g++` and `-resource-dir <kit>/clang`: its name and folder say neither |
| `liblld-gnu-ld.so` | lld | lld picks its flavour from the parts of its name between hyphens: `gnu` makes it `ld.lld`; clang reaches it with `-fuse-ld=lld --ld-path=<it>` |
| `libarkeyan-builder.so` | Arkeyan-Builder | finds the others beside itself (`tools/arkeyan-builder/kit_programs.h`); the kit by `--kit` |
| `libxenonrecomp.so` | XenonRecomp | |

The kit (`skylanders-kit-android-arm64.zip`, data only, downloaded like the desktop kits) holds what the compiler
reads: the bionic sysroot of the NDK at API 28 (headers, `crt*.o`, the system libraries' stubs, libc++ and libc++abi
as static libraries), clang's own headers and the NDK's `libclang_rt.builtins` and `libunwind` under `clang/`, the
game configs, `ppc_context.h`, and the licences (the NDK's, the sysroot's and LLVM's `NOTICE`/`LICENSE`: Apache-2.0
with LLVM exception, BSD and MIT parts; nothing GPL).

Not yet in the kit (later steps of #302): the runtime's libraries with their `compile.args`/`link.args` and ABI ids
(forge #364; the runtime itself builds for Android, see [The runtime](#the-runtime)), XenosRecomp and the shader compiler, FFmpeg (Arkeyan-Builder is built with
`ARKEYAN_FFMPEG=OFF`, so `--menu-music` fails). An app may not run or load what it links either: the game becomes an
APK of its own (#364).

## Building
`tools/android/build.sh [toolchain] [tools] [kit] [app]` builds in the image of `tools/android/Dockerfile` (amd64: the
NDK r30 compiler exists for x86-64 Linux only; emulated on Apple Silicon), with the NDK's CMake toolchain file,
`android-28`, the static libc++. `ANDROID_DEPS` (default `private/android`) keeps the LLVM source and the build
folders. Output in `dist/`: `arkeyan-android-toolchain-arm64/lib/arm64-v8a/` (and `.zip`) for the launcher's APK,
`skylanders-kit-android-arm64.zip` (assembled inside the image: the Linux headers hold names that differ only in
case, which a Mac's folder cannot keep side by side), and `arkeyan-toolchain-test.apk`.

## Checking on a device
`tools/android/toolchain_test.sh [adb serial]` installs the toolchain test app (`tools/android/toolchain_test/`: one
activity, `targetSdk` 36, the toolchain in its native library folder and the kit as an asset). The app runs clang and
lld as the launcher will (an untrusted app process, `targetSdk` 36): it compiles and links a C++ program (threads,
exceptions, `std::filesystem`) and a shared library, checks that running the program from its data folder is refused,
and runs Arkeyan-Builder and XenonRecomp. The script then copies the program to `/data/local/tmp` and runs it from
adb's shell. The app shows each step on screen (the same lines in `logcat`, tag `ArkeyanToolchainTest`), so a tester
without adb can send a screenshot. An emulator works (Android Studio's arm64 system images run natively on Apple
Silicon); a real handheld is still the reference.

Results (2026-12-07): every check passed on the Android 13 arm64 emulator and on a Retroid Pocket 6 (Android 13, 8
cores: compiling the test program 1.2 s, linking 0.2 s). The Retroid lets an app run a program from its data folder,
where the emulator refuses: some vendors' systems are laxer than Android's rule, so nothing may rely on it.

## The runtime
The runtime builds for arm64 Android with the NDK's CMake toolchain file (`ANDROID` in CMake; `__ANDROID__` in the
code, where `__linux__` is defined too):

- **The library.** `ArkeyanRuntime` is a shared library there, `libmain.so`: SDL's activity (SDL 3's Java classes,
  `org.libsdl.app`) loads it and calls its `SDL_main` (`runtime/main.cpp` includes `SDL3/SDL_main.h` on Android
  only). SDL is linked in statically, so an activity's `getLibraries()` names that one library.
- **Vulkan.** plume makes the surface from the window's `ANativeWindow` (`thirdparty/plume.cmake`; `GetRenderWindow`
  in `runtime/gpu/gpu.cpp`), not through SDL. The output is `R8G8B8A8_UNORM`: Android's surfaces offer no
  `B8G8R8A8`, the desktops' format.
- **Storage.** An app process has no `HOME`: before any path is used, `androiddevice::UseAppStorage()`
  (`runtime/host/android_device.h`) sets `XDG_DATA_HOME`, so the data root (settings, saves, the copied game data,
  the log; [settings.md](../../getting-started/settings.md)) is `Android/data/<app>/files/Arkeyan` on the shared
  storage, where a player reaches the log over USB, or the app's internal `files/Arkeyan` when the shared storage
  cannot be written. A value already set (a test run's) is kept, and the programs the runtime starts inherit it. An
  app cannot read another app's folders: how the launcher and the game share them is #364's.
- **The log.** After `[system]`, two `[device]` lines from the system's properties: the model and the Android version,
  then the SoC (`ro.soc.*`, else `ro.board.platform`), the Vulkan driver's name (`ro.hardware.vulkan`) and the memory.
  The `[gpu] adapter` line has the driver's version. Code: `runtime/host/log.cpp`; the formatting is tested on every
  system (`ArkeyanAndroidDeviceTest`).
- **Not done here.** FFmpeg for Android (the runtime builds with `-DARKEYAN_FFMPEG=OFF`: no music or sound effects
  yet), the swap chain after the app goes to the background (Android destroys the window's surface), the gamepad and
  USB portal (#365), the game's APK (#364).

**Checking on a device.** `tools/android/build.sh tests` builds the runtime's host tests (`ARKEYAN_TESTS_ONLY`) into
`dist/arkeyan-android-tests/` and the runtime-only build, `dist/arkeyan-display-check.apk`: SDL's activity with
`ArkeyanDisplayCheck` (`runtime/host/display_check.cpp`, `tools/android/display_check/`), the runtime's start without
a game. It writes the game log in the app's storage, opens the game's window and presents a moving test picture
through the runtime's display path for 5 seconds. `tools/android/runtime_test.sh [tests] [display]` then runs, over
adb, every test (a failed one once more, alone) and the check app, whose log must have the `[device]` lines,
`[gpu] Vulkan on ..., swapchain output` and `[check] PASS`. The tests whose arguments name the build machine's files
(Arkeyan-Builder's) are left out.

Most tests run in adb's shell. SDL's file calls look a missing path up in the app's assets, and its audio goes
through the activity: both need SDL's Java side, which only an app's process has (a shell process crashes in
`Android_JNI_FileOpen`). The tests that reach them are labelled `android_app` (top `CMakeLists.txt`) and run in the
test app, `dist/arkeyan-test-app.apk` (`tools/android/test_app/`): each test program is in it as `lib<test>.so`
(bionic loads a PIE program as a library; on Android every program exports `main` and `JNI_OnLoad`), and SDL's
activity loads it, which registers SDL's Java side with it, and calls its `main`. One start per test; its output and
exit code are in the app's `files/out/`. Android also refuses hard links: `ArkeyanPresenceTest` keeps the old file
open there instead. On a desktop, `ArkeyanDisplayCheck [seconds]` builds on request
(`ninja ArkeyanDisplayCheck`) and does the same.

Results (2026-12-08, Android 13 arm64 emulator, Vulkan on llvmpipe): 135 of the 136 tests passed (12 of them in the
test app), `ArkeyanGxGpuTest` skipped itself (no GPU for a shell process); the check app presented 275 frames in 5
seconds through a swap chain, its log in `Android/data/org.arkeyan.displaycheck/files/Arkeyan/SSA/Arkeyan.log`. Every
object of `libmain.so` but the game code also compiles (the kit's public headers, `ARKEYAN_LAYOUT_RECORD=ON`). Not yet
tried on a real device.
