#!/bin/sh
# Builds the Android toolchain and kit for arm64 (docs/release/launcher/android.md), in the image of
# tools/android/Dockerfile:
#
#   tools/android/build.sh [toolchain] [tools] [kit] [app] [tests]   (default: the first four, in that order)
#
#   toolchain  clang and lld (LLVM_VERSION) built with the NDK for arm64 Android, as libclang.so and liblld-gnu-ld.so
#   tools      Arkeyan-Builder and XenonRecomp, as libarkeyan-builder.so and libxenonrecomp.so
#   kit        dist/skylanders-kit-android-arm64/ and its .zip: bionic sysroot, clang's headers and runtime
#              libraries, the game configs, the licences
#   app        the toolchain test app (tools/android/toolchain_test/), signed with a throwaway key
#   tests      the runtime's host tests and the display check app (the runtime-only build), for runtime_test.sh
#
# Android runs code only from an installed app's native library folder, and installs only files named lib*.so there:
# the programs are executables under such names (dist/arkeyan-android-toolchain-arm64/lib/arm64-v8a/). lld takes its
# flavour from the parts of its name between hyphens: "gnu" makes it ld.lld.
# ANDROID_DEPS (default private/android) holds the LLVM source and the build folders; JOBS (default 4) the parallelism.
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
if [ ! -f /.dockerenv ] && [ -z "${ARKEYAN_IN_ANDROID_IMAGE:-}" ]; then
    deps=${ANDROID_DEPS:-$root/private/android}
    mkdir -p "$deps"
    deps=$(cd "$deps" && pwd)
    # A git worktree names the main checkout's .git by its full path (the submodule patches need it): the checkout and
    # that .git are then mounted at their own paths instead of /src.
    src=/src
    set -- -e ANDROID_STEPS="$*"
    common=$(cd "$(git -C "$root" rev-parse --git-common-dir)" && pwd)
    case $common in "$root"/*) ;; *) src=$root; set -- "$@" -v "$common:$common" ;; esac
    docker build -q -t arkeyan-android -f "$root/tools/android/Dockerfile" "$root/tools/android" > /dev/null
    # --init: the docker client passes on a SIGTERM, and a shell as PID 1 would ignore it.
    exec docker run --rm --init -u "$(id -u):$(id -g)" -e JOBS="${JOBS:-4}" -e ARKEYAN_IN_ANDROID_IMAGE=1 \
        -e SRC="$src" -v "$root:$src" -v "$deps:/deps" -w "$src" "$@" arkeyan-android sh "$src/tools/android/$(basename "$0")"
fi

src=${SRC:-/src}
cd "$src"
jobs=${JOBS:-4}
steps=${ANDROID_STEPS:-${*:-toolchain tools kit app}}
api=28
abi=arm64-v8a
llvm_version=23.1.7
llvm_sha256=dad1251bcc0b96000c6dc68097b571b7de9794cb77c30c0adbd35d297de6923c
ndk_bin=$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64
out=$src/dist/arkeyan-android-toolchain-arm64
libs=$out/lib/$abi
# Assembled in the image's own /tmp: the Linux headers include names that differ only in case (xt_MARK.h and
# xt_mark.h), which a Mac's checkout folder cannot hold side by side. Only the .zip goes to dist/.
kit=/tmp/skylanders-kit-android-arm64
kit_zip=$src/dist/skylanders-kit-android-arm64.zip
maps="-ffile-prefix-map=$src=. -ffile-prefix-map=/deps=."
android_cmake="-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake -DANDROID_ABI=$abi
    -DANDROID_PLATFORM=android-$api -DANDROID_STL=c++_static"
mkdir -p "$libs"

toolchain() {
    src=/deps/llvm-project-$llvm_version.src
    if [ ! -f "$src/.unpacked" ]; then
        archive=/deps/dl/llvm-project-$llvm_version.src.tar.xz
        mkdir -p /deps/dl
        [ -f "$archive" ] || curl -fsSL --retry 3 -o "$archive" \
            "https://github.com/llvm/llvm-project/releases/download/llvmorg-$llvm_version/llvm-project-$llvm_version.src.tar.xz"
        echo "$llvm_sha256  $archive" | sha256sum -c -
        rm -rf "${src:?}"
        tar -xJf "$archive" -C /deps
        touch "$src/.unpacked"
    fi
    b=/deps/build-llvm
    # Only AArch64 code is generated; nothing optional the device would have to provide (zlib, zstd, libxml2,
    # terminfo). The tablegen programs run on the build machine: CMake builds them with its own compiler.
    # shellcheck disable=SC2086
    cmake -S "$src/llvm" -B "$b" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="$maps" \
        -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD=AArch64 \
        -DLLVM_HOST_TRIPLE=aarch64-linux-android$api -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-linux-android$api \
        -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF -DLLVM_ENABLE_TERMINFO=OFF \
        -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_LIBPFM=OFF -DLLVM_ENABLE_PLUGINS=OFF -DCLANG_PLUGIN_SUPPORT=OFF \
        -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_DOCS=OFF \
        -DCLANG_ENABLE_ARCMT=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DCLANG_INCLUDE_TESTS=OFF \
        -DCROSS_TOOLCHAIN_FLAGS_NATIVE="-DCMAKE_C_COMPILER=gcc;-DCMAKE_CXX_COMPILER=g++" > /deps/llvm-cmake.log 2>&1 ||
        { tail -30 /deps/llvm-cmake.log; exit 1; }
    nice ninja -C "$b" -j"$jobs" clang lld clang-resource-headers > /deps/llvm-build.log 2>&1 ||
        { tail -40 /deps/llvm-build.log; exit 1; }
    "$ndk_bin/bin/llvm-strip" -o "$libs/libclang.so" "$b/bin/clang"
    "$ndk_bin/bin/llvm-strip" -o "$libs/liblld-gnu-ld.so" "$b/bin/lld"
    echo "toolchain: $(ls "$libs")"
}

tools() {
    b=/deps/build-tools
    # Arkeyan-Builder without FFmpeg for now: --menu-music needs the Android FFmpeg the runtime brings.
    # -U: the same XenonRecomp output as the other kits (tools/make_kit.sh, build_tools). fmt uses free() without
    # <cstdlib>, which this libc++ does not bring in through its other headers.
    # shellcheck disable=SC2086
    cmake -S "$src" -B "$b" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release -DARKEYAN_TOOLS_ONLY=ON \
        -DARKEYAN_FFMPEG=OFF -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="-UXENON_RECOMP_USE_ALIAS -include cstdlib $maps" \
        > /deps/tools-cmake.log 2>&1 || { tail -30 /deps/tools-cmake.log; exit 1; }
    nice ninja -C "$b" -j"$jobs" Arkeyan-Builder XenonRecomp > /deps/tools-build.log 2>&1 ||
        { tail -40 /deps/tools-build.log; exit 1; }
    "$ndk_bin/bin/llvm-strip" -o "$libs/libarkeyan-builder.so" "$(find "$b" -name Arkeyan-Builder -type f | head -1)"
    "$ndk_bin/bin/llvm-strip" -o "$libs/libxenonrecomp.so" "$(find "$b" -name XenonRecomp -type f | head -1)"
    echo "tools: $(ls "$libs")"
}

kit() {
    rm -rf "${kit:?}"
    mkdir -p "$kit/sysroot/usr/lib" "$kit/clang/lib/linux/aarch64" "$kit/config" "$kit/share" "$kit/licenses"
    sysroot=$ndk_bin/sysroot
    # Bionic's and the NDK's headers, and the libraries of arm64 at the kit's minimum API level and the static ones.
    cp -R "$sysroot/usr/include" "$kit/sysroot/usr/"
    for d in "$kit/sysroot/usr/include"/*-linux-android*; do
        case $d in */aarch64-linux-android) ;; *) rm -rf "${d:?}" ;; esac
    done
    mkdir -p "$kit/sysroot/usr/lib/aarch64-linux-android"
    cp "$sysroot/usr/lib/aarch64-linux-android"/*.a "$kit/sysroot/usr/lib/aarch64-linux-android/"
    cp -R "$sysroot/usr/lib/aarch64-linux-android/$api" "$kit/sysroot/usr/lib/aarch64-linux-android/"
    # The device clang's own headers (stddef.h, arm_neon.h, ...); the NDK's builtins and unwinder (Apache-2.0 with
    # LLVM exception), in the layout clang looks for under -resource-dir.
    cp -R "/deps/build-llvm/lib/clang/${llvm_version%%.*}/include" "$kit/clang/"
    ndk_rt=$(ls -d "$ndk_bin"/lib/clang/*/lib/linux)
    cp "$ndk_rt/libclang_rt.builtins-aarch64-android.a" "$kit/clang/lib/linux/"
    cp "$ndk_rt/aarch64/libunwind.a" "$kit/clang/lib/linux/aarch64/"
    for g in ssa giants swapforce trapteam superchargers imaginators racing; do
        mkdir -p "$kit/config/$g"
        cp games/$g/config/* "$kit/config/$g/"
        cp "games/$g/game.txt" "$kit/config/$g/game.txt"
    done
    cp thirdparty/XenonRecomp/XenonUtils/ppc_context.h "$kit/share/"
    cp "$ANDROID_NDK/NOTICE" "$kit/licenses/android-ndk-NOTICE.txt"
    cp "$sysroot/NOTICE" "$kit/licenses/android-sysroot-NOTICE.txt"
    cp "$ndk_bin/NOTICE" "$kit/licenses/android-ndk-toolchain-NOTICE.txt"
    cp "/deps/llvm-project-$llvm_version.src/llvm/LICENSE.TXT" "$kit/licenses/LLVM-LICENSE.txt"
    cp LICENSE "$kit/licenses/LICENSE.txt"
    revision=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
    {
        echo "kit_format=1"
        echo "platform=android-arm64"
        echo "android_api=$api"
        echo "clang=$llvm_version"
        echo "ndk=$(sed -n 's/^Pkg.Revision *= *//p' "$ANDROID_NDK/source.properties")"
        echo "build=$revision"
    } > "$kit/kit.txt"
    rm -f "$kit_zip" "$out.zip"
    (cd /tmp && zip -qr -X "$kit_zip" "$(basename "$kit")")
    (cd "$src/dist" && zip -qr -X "$(basename "$out").zip" "$(basename "$out")")
    echo "kit: $kit_zip ($(du -sh "$kit" | cut -f1) unpacked), toolchain: $out.zip"
}

# The runtime's host tests for arm64 Android (ARKEYAN_TESTS_ONLY) and the runtime-only build (ArkeyanDisplayCheck),
# run on a device by tools/android/runtime_test.sh: dist/arkeyan-android-tests/ holds each test program and tests.txt
# (tools/android/test_list.py), dist/arkeyan-test-app.apk the tests that need SDL's Java side (labelled android_app;
# tools/android/test_app/), dist/arkeyan-display-check.apk the check app (tools/android/display_check/).
tests() {
    b=/deps/build-tests
    # shellcheck disable=SC2086
    cmake -S "$src" -B "$b" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release -DARKEYAN_TESTS_ONLY=ON \
        -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="$maps" > /deps/tests-cmake.log 2>&1 ||
        { tail -30 /deps/tests-cmake.log; exit 1; }
    nice ninja -C "$b" -k 0 -j"$jobs" > /deps/tests-build.log 2>&1 || { tail -30 /deps/tests-build.log; exit 1; }
    t=$src/dist/arkeyan-android-tests
    rm -rf "${t:?}" /tmp/app-libs
    mkdir -p "$t" /tmp/app-libs
    (cd "$b" && ctest --show-only=json-v1) | python3 -I "$src/tools/android/test_list.py" "$b" "$t"
    # The app's tests, as the native libraries the app loads (Android installs only lib*.so there).
    for name in $(awk -F "$(printf '\037')" '$5 == "app" { print $6 }' "$t/tests.txt" | sed 's|^\./||; s| .*||' | sort -u); do
        "$ndk_bin/bin/llvm-strip" -o "/tmp/app-libs/lib$name.so" "$t/$name"
    done
    sh "$src/tools/android/sdl_app_apk.sh" "$src/tools/android/test_app" "$src/dist/arkeyan-test-app.apk" /tmp/app-libs/*.so
    "$ndk_bin/bin/llvm-strip" -o /tmp/libdisplaycheck.so "$b/ArkeyanRuntime/libdisplaycheck.so"
    sh "$src/tools/android/sdl_app_apk.sh" "$src/tools/android/display_check" "$src/dist/arkeyan-display-check.apk" \
        /tmp/libdisplaycheck.so
    echo "tests: $(wc -l < "$t/tests.txt") in $t"
}

app() {
    sh "$src/tools/android/toolchain_test/build_apk.sh" "$libs" "$src/dist/arkeyan-toolchain-test.apk" "$kit_zip"
}

for step in $steps; do
    case $step in
        toolchain | tools | kit | app | tests) $step ;;
        *) echo "usage: tools/android/build.sh [toolchain] [tools] [kit] [app] [tests]" >&2; exit 2 ;;
    esac
done
