# Android: the toolchain and the kit

> **Purpose:** how the arm64 Android toolchain, kit, runtime and the games' APKs are built and checked, and what Android allows a launcher to run · **Status:** current (2026-12-25; first steps of the Android port, the shaders, launcher issue mflr0/Arkeyan-Launcher#302) · **Tags:** none (host product)

## Why a toolchain inside the app
An Android app with a current `targetSdk` (29 and later) may neither run nor load a file of its own data folder
([Android 10 behaviour changes](https://developer.android.com/about/versions/10/behavior-changes-10#execute-permission)).
Code runs only from an installed APK's native library folder, which Android fills at install with the APK's files
named `lib*.so` (with `extractNativeLibs="true"`). So the programs that build a game on the device are executables
under such names, shipped in the launcher's APK:

| File | Program | Note |
|---|---|---|
| `libclang.so` | clang (LLVM 23.1.7), C and C++; AArch64 code, and ARM assembly (a Unity game's C#) | run with `--driver-mode=g++` and `-resource-dir <kit>/clang`: its name and folder say neither |
| `liblld-gnu-ld.so` | lld | lld picks its flavour from the parts of its name between hyphens: `gnu` makes it `ld.lld`; clang reaches it with `-fuse-ld=lld --ld-path=<it>` |
| `libarkeyan-builder.so` | Arkeyan-Builder | finds the others beside itself (`tools/arkeyan-builder/kit_programs.h`); the kit by `--kit` |
| `libxenonrecomp.so` | XenonRecomp | |
| `libarkeyanarmrecomp.so` | ArkeyanArmRecomp | translates a phone game's ARM libraries (Battlegrounds, Lost Islands, Cloud Patrol) |
| `libxenosrecomp.so` | XenosRecomp | loads `libdxcompiler.so` beside itself (its `RUNPATH` is `$ORIGIN`) |
| `libdxcompiler.so` | the DirectX Shader Compiler 1.8.2407 | a library, not a program; built from source ([The shaders](#the-shaders)) |

The kit (`skylanders-kit-android-arm64.zip`, data only, downloaded like the desktop kits) holds what the compiler
reads: the bionic sysroot of the NDK at API 28 (headers, `crt*.o`, the system libraries' stubs, libc++ and libc++abi
as static libraries), clang's own headers and the NDK's `libclang_rt.builtins` and `libunwind` under `clang/`, the
game configs, `ppc_context.h`, and the licences (the NDK's, the sysroot's and LLVM's `NOTICE`/`LICENSE`: Apache-2.0
with LLVM exception, BSD and MIT parts; nothing GPL). It also holds each game's runtime and the games' Java code
([The game's APK](#the-games-apk)).

**Sound.** The runtimes and Arkeyan-Builder link the desktop kits' minimal LGPL FFmpeg, built for arm64 Android by
`tools/ffmpeg/build.sh android-arm64` (the NDK's clang, API 28, PIC) into `$ANDROID_DEPS/ffmpeg/android-arm64`: the
games have music and sound effects, and `--menu-music` works on the device. As in the desktop kits, the kit holds
FFmpeg's source without `tests/`, its build script and its licence under `licenses/`, and Arkeyan-Builder's objects and
link recipe under `relink/` ([licensing.md](../licensing.md#ffmpeg-lgpl-21-or-later)). The game is a shared library
(`libgame.so`): FFmpeg's archives are linked with `--exclude-libs` (`cmake/ffmpeg.cmake`), as its aarch64 assembly
reaches its own tables PC-relative, which lld refuses against an exported symbol. `build.sh kit` checks that each
game's runtime links as the device links it (`tools/android/link_check.sh`, the game code left out). Sound goes out through SDL's
AAudio driver (OpenSL ES on systems without it); SDL pauses the device when the app goes to the background and resumes
it on return. The log's `[audio] driver ..., device rate ... Hz` line names the driver.

Not yet in the kit (later steps of #302): Racing's runtime.

## Building
`tools/android/build.sh [toolchain] [tools] [shaders] [kit] [app]` builds in the image of `tools/android/Dockerfile` (amd64: the
NDK r30 compiler exists for x86-64 Linux only; emulated on Apple Silicon), with the NDK's CMake toolchain file,
`android-28`, the static libc++. `ANDROID_DEPS` (default `private/android`) keeps the LLVM and DXC sources and the build
folders; `KIT_GAMES` (default the six Xbox games and the three phone games; a phone game needs an Xbox game beside it, for the ABI ids) the games whose runtime the kit holds. Output in `dist/`: `arkeyan-android-toolchain-arm64/lib/arm64-v8a/` (and `.zip`) for the launcher's APK,
`skylanders-kit-android-arm64.zip` (assembled inside the image; the Linux firewall headers, whose names differ only in
case, are left out so a Mac can extract it for `tools/ci/check_kit.sh`), and `arkeyan-toolchain-test.apk`. The kit
carries `files.sha256` as the desktop kits do, and `version=` from `LAUNCHER_TAG` when `tools/ci/kits_local.sh` builds
it for a release (`android` is one of its platforms), else from `git describe`.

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
  `org.libsdl.app`) loads it and calls its `SDL_main` (`consoles/xbox360/main.cpp` includes `SDL3/SDL_main.h` on Android
  only). SDL is linked in statically, so an activity's `getLibraries()` names that one library.
- **Vulkan.** plume makes the surface from the window's `ANativeWindow` (`thirdparty/plume.cmake`; `GetRenderWindow`
  in `runtime/gpu/gpu.cpp`), not through SDL. The output is `R8G8B8A8_UNORM`: Android's surfaces offer no
  `B8G8R8A8`, the desktops' format.
- **Storage.** An app process has no `HOME`: before any path is used, `androiddevice::UseAppStorage()`
  (`runtime/host/android_device.h`) sets `XDG_DATA_HOME`, so the data root (settings, saves, the copied game data,
  the log; [settings.md](../../getting-started/settings.md)) is `Arkeyan` at the shared storage's root
  (`/sdcard/Arkeyan`) when the app may write there, so that the launcher and every game's APK share one folder, which
  a player also reaches over USB. An app cannot read another app's folders, so this needs "All files access"
  (`MANAGE_EXTERNAL_STORAGE`, Android 11 and later) or the storage permission (before); the game's start activity asks
  for it ([The game's APK](#the-games-apk)). Without it: `Android/data/<app>/files/Arkeyan`, else the app's internal
  `files/Arkeyan`. A value already set (a test run's) is kept, and the programs the runtime starts inherit it.
- **The log.** After `[system]`, two `[device]` lines from the system's properties: the model and the Android version,
  then the SoC (`ro.soc.*`, else `ro.board.platform`), the Vulkan driver's name (`ro.hardware.vulkan`) and the memory.
  On Android 11 and later a third, `[device] last exit: <reason>, status, pss, rss, at <time> (<description>)`: how
  the game's previous process ended (`ApplicationExitInfo`, read by `GameActivity` and passed as `ARKEYAN_LAST_EXIT`).
  A kill by the system (low memory) leaves no line in the log it ended, so it shows only here, in the next run's log;
  `[perf]` lines give the resident memory before it. The `[gpu] adapter` line has the driver's version. Code: `runtime/host/log.cpp`; the formatting is tested on every
  system (`ArkeyanAndroidDeviceTest`).
- **A GPU without BC textures.** Some Mali GPUs cannot sample the games' DXT textures: the same `[gpu] Vulkan` line says
  `BC textures no` and they are decoded, for 2 to 8 times the video memory, without HD textures
  ([plume_backends.md](../../runtime/gpu/plume_backends.md), "A GPU without BC textures"). Battlegrounds and Lost Islands
  draw through their own GLES path and are not concerned.
- **Why a pipeline fails.** A driver that refuses the translated shaders' SPIR-V fails every pipeline with
  `VK_ERROR_UNKNOWN` and writes its reason only to logcat. On every Vulkan system the log has
  `[gpu] Vulkan X.Y.Z: shaderInt64 ..., buffer device address ..., descriptor indexing ...; per stage ... textures, ...`
  (without `shaderInt64` or device addresses the shaders read their constants at 32-bit offsets, a second form of each
  made for Adreno since #462; what they need: three texture heaps of 16384 and a sampler heap of 1024, update
  after bind, five descriptor sets) and `[gpu] warning: the game's shaders need what this GPU lacks: ...` when something is
  missing. The first failed pipeline logs `[gpu] pipeline failed: vertex shader <hash>, pixel shader <hash>, ...` and,
  on Android, this process's logcat warnings and errors (`logcat -d --pid`, no permission needed), the driver's reason
  among them; the pipeline list's end line counts the failures. Code: `runtime/gpu/vulkan_support.h`, tested on every
  system (`ArkeyanVulkanSupportTest`).
- **Not done here.** The swap chain after the app goes to the background (Android destroys the window's surface), the gamepad and
  USB portal (#365).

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
`Android_JNI_FileOpen`). Arkeyan-Builder is such a process too: code it runs checks that a file exists before an SDL
read (`Catalogue::Get`'s optional `catalogue.json`, which crashed the hats' icons of Swap Force). The tests that reach them are labelled `android_app` (top `CMakeLists.txt`) and run in the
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

## The game's APK
An app may not run or load what it links, and a game is one: so each game is an APK of its own, made on the device by
Arkeyan-Builder (`tools/arkeyan-builder/game_apk.h`), installed by the launcher. Nothing in it leaves the device.

- **The library.** With an Android kit, the link makes `libgame.so` in the work folder: `link.args` is the runtime's
  `libmain.so` link with the game code (`kit_commands.py` gives it the device clang's `--driver-mode=g++`,
  `-resource-dir ${KIT}/clang`, lld as `${LD}`, the kit's sysroot and the `libgame.so` soname). Each game's runtime is
  in the kit as for the desktops: objects and static libraries compiled against the public headers (`kit_format=2`,
  [kits_without_disc.md](kits_without_disc.md)), `commands/<game>/`, the ABI ids in `kit.txt`.
- **The package.** `org.arkeyan.game.<id>`, labelled with the game's name, its version name the game's version, its
  version code the minutes since 2025 (Android installs an update only with a code at least the installed one's; a
  rebuild with an older kit stays an update). Its entries, stored: `AndroidManifest.xml`, `classes.dex` (the kit's
  `android/classes.dex`) and `lib/arm64-v8a/libgame.so`, aligned to 16 KB so that the system loads it from the APK in
  place (`extractNativeLibs="false"`: the library is not copied out). With the game's icon (`game_icon.png`, the
  desktops' one): `res/mipmap-xxxhdpi-v4/icon.png` and a `resources.arsc` of one resource, `@mipmap/icon`
  (`IconResourceTable`), which the manifest's `android:icon` names; without one, Android's default icon. The icon's
  digest is in the link key: a new icon rewrites the APK.
- **The manifest** is written in Android's binary XML (`apk_package.h`, `BinaryXml`): the string pool, the resource
  map of the `android:` attributes (their ids are the platform's public ones, `aapt2 dump resources android.jar`), the
  elements with their attributes sorted by id. Minimum API 28, target 36; Vulkan 1.1 required; `MANAGE_EXTERNAL_STORAGE`
  and `WRITE_EXTERNAL_STORAGE` up to API 29 (with `requestLegacyExternalStorage`) for the shared Arkeyan folder;
  `INTERNET` for RecompLauncher's channel, a socket on the device itself ([xam.md](../../runtime/xbox360/xam.md#recomplauncher)).
- **The Java side** (`tools/android/game/`, built into the kit by `build.sh kit`): `StartActivity`, the launcher's
  entry, asks for all files access (Android's settings page from Android 11, the permission dialog before; an
  explanation and an "Allow" button when refused), then starts `GameActivity`, SDL's activity loading `libgame.so`,
  with the intent's extras (`arguments`, a string array, are the game's). Its `getLibraries()` names `game` alone: SDL
  is linked into `libgame.so`, and SDL's default would look for `libSDL3.so` and `libmain.so`. `build.sh kit` checks it
  on the compiled classes (`tools/android/game/check/GameLibrariesCheck.java`).
- **The signature.** APK Signature Scheme v2 and v3 blocks (the v2 signer carries the v3 stripping protection
  attribute), ECDSA P-256 with SHA-256: the content digest over 1 MB chunks, the signed data, a self-signed X.509
  certificate (`apk_crypto.h`: P-256 arithmetic, RFC 6979 nonces, DER), all written from the published formats.
  `--apk-key <file>` names the key the launcher keeps in its own storage: made there the first time (a text file with
  the private key and the certificate, written aside then renamed), read after. Android updates an installed game only
  with an APK signed by the same certificate, so the file must outlive the games; losing it means uninstalling them
  (the data stays in the Arkeyan folder).

**Checking.** `ArkeyanApkTest` (every system): SHA-256, HMAC (RFC 4231) and ECDSA P-256 (RFC 6979's vectors), the
certificate's own signature, the key file, the manifest read back, and a signed APK read back as a verifier reads it
(alignment, CRCs, both blocks, digest and signatures); `ArkeyanBuilderGuardTest` links a synthetic Android game into
its APK. `tools/android/apk_check.sh` has the SDK's `apksigner` (v2 and v3), `aapt2` and `zipalign` check the test's
sample APK. On a device, `tools/android/build.sh apk` then `tools/android/apk_device_test.sh` make the APK there
(`ArkeyanApkTest` built for the device packs the runtime-only build as `libgame.so`), install it, grant all files access
and start it: the log in `/sdcard/Arkeyan` must end with `[check] PASS`.

## A Unity game's C#
Cloud Patrol's C# is compiled ahead of time by its own Mono, run from a first program translated from the libraries
up to `libmono.so` ([cloudpatrol](https://github.com/arkeyan-forge/cloud-patrol/blob/main/cloudpatrol/README.md#the-c-ahead-of-time)). On a computer
Arkeyan-Builder runs that program once per assembly. On Android it cannot run it: it makes the first program into the
game's APK (`mono/out/`) and emits `@run-game <work>/aot/run.txt`, as the movie pass does ([The shaders](#the-shaders)),
with every assembly in `ARKEYAN_MONO_AOT` (`a.dll;b.dll;...`) and the first program's image, the OBB, the assets and
`aot/data` as its arguments. The launcher installs it (the player's first "Install" tap) and starts it; Mono compiles
the assemblies one after the other in that one run (`consoles/mobile/mono_aot.cpp`) and the game creates
`aot/exited.txt` before it ends. Arkeyan-Builder waits up to an hour for that file, assembles each module with the
device clang (`--target=armv7a-linux-androideabi`: the toolchain builds the ARM target for this), translates the game
with them, and emits `@done <apk>`: the finished game, an update of the same package (the second tap).

## The shaders
Arkeyan-Builder's shader step runs XenosRecomp as on the desktops, with the `spirv` stream only (Vulkan). The desktop
kits use `dxc-bin`'s prebuilt DirectX Shader Compiler, which has no Android build, so `build.sh shaders` builds the
same version (1.8.2407, the tag's commit checked) from Microsoft's repository with the NDK: SPIR-V and DXIL code
generation as upstream configures them, no DXBC converter, no tests; its tablegen programs are built natively with gcc
on the way (`CROSS_TOOLCHAIN_FLAGS_NATIVE`). The NDK's libc++ rejects the `std::is_nothrow_constructible`
specialisations of this older LLVM: `-Wno-invalid-specialization`. XenosRecomp is configured with
`tools/android/dxc.cmake` in place of `dxc-bin`'s targets. About 12 minutes at `-j4` on an Apple Silicon Mac
(emulated amd64); `libdxcompiler.so` is 24 MB stripped, `libxenosrecomp.so` 0.6 MB. The shader cache's key covers the
compiler library (`ShaderCompilerFiles`, `kit_programs.h`).

Results (2026-12-08, Spyro's Adventure's 1,122 disc shaders, Android 13 arm64 emulator, 4 cores): every shader
translated, 20 s, 146 MB peak memory (the Mac's XenosRecomp: 2.9 s on an M5 Pro); each shader's SPIR-V is
byte-identical to the Mac's (the cache entries differ only in their configuration key, which names the streams a build
can make: the Mac's has Metal). Not yet measured on a handheld.

**The movie shaders.** The Alchemy games' come from `default.xex`, with no run of the game
([arkeyan-builder.md](../../tools/arkeyan-builder.md)); what follows is for SSA. The desktops collect them by running the game headless with `ARKEYAN_DUMP_SHADERS`
(`AddMovieShaders`); an app cannot run another app, so on Android the launcher runs it. After the first link,
Arkeyan-Builder writes `movies/run.txt` in its work folder and emits `@run-game <that file>`, one item per line:

| Line | The launcher |
|---|---|
| `apk <path>` | installs it (the player's first "Install" tap) |
| `package <name>` | starts its `StartActivity` with the extras below |
| `argument <value>` | the `arguments` string array, in order |
| `environment NAME=value` | the `environment` string array (`GameActivity` sets only `ARKEYAN_` and `SDL_` names) |
| `exit_file <path>` | the `exit_file` string; the game creates it when it ends |

The paths are under the work folder, which the game reaches only in the shared Arkeyan folder: the launcher keeps it
there. Arkeyan-Builder waits up to 15 minutes for the game's log (`movies/runtime.log`: the install tap and, on a first
start, the storage grant come first), then runs the same clock as the desktops on it, ends the game with a `quit` line
in its press file and waits up to 30 s for the exit file. The run also gets `ARKEYAN_MOVIE_PROGRESS` (`movies/progress.txt`,
`<found> <target>` rewritten as shaders are dumped) and `ARKEYAN_EXIT_FILE`: a headless game on Android draws a notice
instead of a black screen ("Preparing the game's movies. Leave this screen open: it closes by itself.", the count, then
"Done: you can close this screen."; SDL's debug font, English only), reads the `quit` line in its headless loop and
creates the exit file itself before it ends. The game must stay in front: in the background SDL holds its loop, and some
systems (MIUI) freeze the app, so the pass times out and the movies stay black. Games are fullscreen on Android (a
window keeps the system bars over them). Then it translates, compiles and links again and emits
`@done <apk>`: the launcher installs that APK (the second tap). Not yet tried on a device: it needs the launcher's side
(mflr0/Arkeyan-Launcher#482).
