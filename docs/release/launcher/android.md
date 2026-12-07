# Android: the toolchain and the kit

> **Purpose:** how the arm64 Android toolchain and kit are built and checked, and what Android allows a launcher to run · **Status:** current (2026-12-07; first step of the Android port, launcher issue mflr0/Arkeyan-Launcher#302) · **Tags:** none (host product)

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

Not yet in the kit (later steps of #302): the runtime built for Android with its `compile.args`/`link.args` and ABI
ids (forge #363, #364), XenosRecomp and the shader compiler, FFmpeg (Arkeyan-Builder is built with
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
