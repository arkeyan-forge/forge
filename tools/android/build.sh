#!/bin/sh
# Builds the Android toolchain and kit for arm64 (docs/release/launcher/android.md), in the image of
# tools/android/Dockerfile:
#
#   tools/android/build.sh [toolchain] [tools] [shaders] [kit] [app] [tests] [apk]   (default: the first five, in order)
#
#   toolchain  clang and lld (LLVM_VERSION) built with the NDK for arm64 Android, as libclang.so and liblld-gnu-ld.so
#   tools      Arkeyan-Builder (with FFmpeg, for --menu-music), XenonRecomp and ArkeyanArmRecomp, as
#              libarkeyan-builder.so, libxenonrecomp.so and libarkeyanarmrecomp.so
#   shaders    the DirectX Shader Compiler (dxc_version) and XenosRecomp, as libdxcompiler.so and libxenosrecomp.so
#   kit        dist/skylanders-kit-android-arm64/ and its .zip: bionic sysroot, clang's headers and runtime
#              libraries, the game configs, the licences, each game's runtime (libraries, objects and command
#              templates, against public headers: kit_format=2), the game's classes.dex (tools/android/game/), and
#              FFmpeg's source, build script and Arkeyan-Builder's relink files (the LGPL, as the desktop kits)
#   app        the toolchain test app (tools/android/toolchain_test/), signed with a throwaway key
#   tests      the runtime's host tests and the display check app (the runtime-only build), for runtime_test.sh
#   apk        ArkeyanApkTest for the device, the runtime-only build as libgame.so and the games' classes.dex, in
#              dist/arkeyan-apk-device/, for apk_device_test.sh
#
# Android runs code only from an installed app's native library folder, and installs only files named lib*.so there:
# the programs are executables under such names (dist/arkeyan-android-toolchain-arm64/lib/arm64-v8a/). lld takes its
# flavour from the parts of its name between hyphens: "gnu" makes it ld.lld.
# ANDROID_DEPS (default private/android) holds the LLVM source and the build folders; JOBS (default 4) the parallelism;
# KIT_GAMES (default the six Xbox games and the three phone games) the games whose runtime the kit holds; a phone game needs
# an Xbox game beside it (the kit's ABI ids come from it).
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
if [ ! -f /.dockerenv ] && [ -z "${ARKEYAN_IN_ANDROID_IMAGE:-}" ]; then
    deps=${ANDROID_DEPS:-$root/private/android}
    mkdir -p "$deps"
    deps=$(cd "$deps" && pwd)
    # A git worktree names the main checkout's .git by its full path (the submodule patches need it): the checkout and
    # that .git are then mounted at their own paths instead of /src.
    src=/src
    steps_given=" ${*:-toolchain tools shaders kit app} "
    set -- -e ANDROID_STEPS="$*" -e KIT_GAMES="${KIT_GAMES:-}" -e LAUNCHER_TAG="${LAUNCHER_TAG:-}"
    common=$(cd "$(git -C "$root" rev-parse --git-common-dir)" && pwd)
    case $common in "$root"/*) ;; *) src=$root; set -- "$@" -v "$common:$common" ;; esac
    # The kit's runtimes are compiled against public headers (tools/abi/headers.py), emitted here with the host's
    # compiler, as tools/make_kit.sh does.
    case $steps_given in
        *" kit "*)
            for g in ${KIT_GAMES:-ssa giants swapforce trapteam superchargers imaginators battlegrounds lostislands cloudpatrol}; do
                case $g in battlegrounds | lostislands | cloudpatrol) continue ;; esac # ARM code: no PowerPC headers
                rm -rf "${deps:?}/build-kit-runtime/abi/$g"
                python3 -I "$root/tools/abi/headers.py" emit "$g" "$deps/build-kit-runtime/abi/$g" > /dev/null ||
                    { echo "error: tools/abi/headers.py could not emit the $g headers" >&2; exit 1; }
            done
            ;;
    esac
    docker build -q -t arkeyan-android -f "$root/tools/android/Dockerfile" "$root/tools/android" > /dev/null
    # --init: the docker client passes on a SIGTERM, and a shell as PID 1 would ignore it.
    exec docker run --rm --init -u "$(id -u):$(id -g)" -e JOBS="${JOBS:-4}" -e ARKEYAN_IN_ANDROID_IMAGE=1 \
        -e SRC="$src" -v "$root:$src" -v "$deps:/deps" -w "$src" "$@" arkeyan-android sh "$src/tools/android/$(basename "$0")"
fi

src=${SRC:-/src}
cd "$src"
jobs=${JOBS:-4}
steps=${ANDROID_STEPS:-${*:-toolchain tools shaders kit app}}
kit_games=${KIT_GAMES:-ssa giants swapforce trapteam superchargers imaginators battlegrounds lostislands cloudpatrol}
# The games translated from PowerPC; the phone games are ARM (tools/make_kit.sh, android_target).
ppc_games=$(echo "$kit_games" | tr ' ' '\n' | grep -v -x -e battlegrounds -e lostislands -e cloudpatrol | tr '\n' ' ')
ppc_games=${ppc_games% }
api=28
abi=arm64-v8a
llvm_version=23.1.7
llvm_sha256=dad1251bcc0b96000c6dc68097b571b7de9794cb77c30c0adbd35d297de6923c
dxc_version=1.8.2407
dxc_commit=416fab6b5c4ba956a320d9131102304da995edfc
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

# The minimal LGPL FFmpeg of the desktop kits (tools/ffmpeg/build.sh), for the runtimes and Arkeyan-Builder; built
# again only when its recipe changes.
ffmpeg=/deps/ffmpeg/android-arm64
ffmpeg_work=/deps/ffmpeg/work
build_ffmpeg() {
    JOBS=$jobs FFMPEG_WORK=$ffmpeg_work sh "$src/tools/ffmpeg/build.sh" android-arm64 "$ffmpeg"
}

toolchain() {
    llvm=/deps/llvm-project-$llvm_version.src
    if [ ! -f "$llvm/.unpacked" ]; then
        archive=/deps/dl/llvm-project-$llvm_version.src.tar.xz
        mkdir -p /deps/dl
        [ -f "$archive" ] || curl -fsSL --retry 3 -o "$archive" \
            "https://github.com/llvm/llvm-project/releases/download/llvmorg-$llvm_version/llvm-project-$llvm_version.src.tar.xz"
        echo "$llvm_sha256  $archive" | sha256sum -c -
        rm -rf "${llvm:?}"
        tar -xJf "$archive" -C /deps
        touch "$llvm/.unpacked"
    fi
    b=/deps/build-llvm
    # AArch64 code is generated, and ARM code assembled (a Unity game's C#, which its Mono compiles for ARMv7). Nothing
    # optional the device would have to provide (zlib, zstd, libxml2, terminfo). The tablegen programs run on the build
    # machine: CMake builds them with its own compiler.
    # shellcheck disable=SC2086
    cmake -S "$llvm/llvm" -B "$b" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="$maps" \
        -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_TARGETS_TO_BUILD="AArch64;ARM" \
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
    build_ffmpeg
    # -U: the same XenonRecomp output as the other kits (tools/make_kit.sh, build_tools). fmt uses free() without
    # <cstdlib>, which this libc++ does not bring in through its other headers.
    # shellcheck disable=SC2086
    cmake -S "$src" -B "$b" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release -DARKEYAN_TOOLS_ONLY=ON \
        -DARKEYAN_FFMPEG_ROOT="$ffmpeg" -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="-UXENON_RECOMP_USE_ALIAS -include cstdlib $maps" \
        > /deps/tools-cmake.log 2>&1 || { tail -30 /deps/tools-cmake.log; exit 1; }
    nice ninja -C "$b" -j"$jobs" Arkeyan-Builder XenonRecomp ArkeyanArmRecomp > /deps/tools-build.log 2>&1 ||
        { tail -40 /deps/tools-build.log; exit 1; }
    "$ndk_bin/bin/llvm-strip" -o "$libs/libarkeyan-builder.so" "$(find "$b" -name Arkeyan-Builder -type f | head -1)"
    "$ndk_bin/bin/llvm-strip" -o "$libs/libxenonrecomp.so" "$(find "$b" -name XenonRecomp -type f | head -1)"
    "$ndk_bin/bin/llvm-strip" -o "$libs/libarkeyanarmrecomp.so" "$(find "$b" -name ArkeyanArmRecomp -type f | head -1)"
    echo "tools: $(ls "$libs")"
}

# The DirectX Shader Compiler, built from the source of the version the desktop kits ship (dxc-bin), and XenosRecomp
# linked to it. Android needs SPIR-V only: no DXIL signing, no DXBC converter.
shaders() {
    dxc=/deps/dxc-$dxc_version
    if [ ! -f "$dxc/.cloned" ]; then
        rm -rf "${dxc:?}"
        git clone -q --depth 1 --branch "v$dxc_version" --recurse-submodules --shallow-submodules \
            https://github.com/microsoft/DirectXShaderCompiler.git "$dxc"
        [ "$(git -C "$dxc" rev-parse HEAD)" = "$dxc_commit" ] || { echo "error: v$dxc_version is not $dxc_commit" >&2; exit 1; }
        touch "$dxc/.cloned"
    fi
    b=/deps/build-dxc
    # Its tablegen programs run on the build machine: CMake configures a native build of them with gcc, which does not
    # read the cache file (DXC throws: exceptions and RTTI on). The NDK's libc++ forbids the std:: specialisations this
    # older LLVM makes, harmless ones.
    # shellcheck disable=SC2086
    cmake -S "$dxc" -B "$b" -G Ninja -C "$dxc/cmake/caches/PredefinedParams.cmake" $android_cmake \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="-Wno-invalid-specialization $maps" \
        -DLLVM_HOST_TRIPLE=aarch64-linux-android$api -DLLVM_APPEND_VC_REV=OFF -DHLSL_BUILD_DXILCONV=OFF \
        -DHLSL_INCLUDE_TESTS=OFF -DSPIRV_BUILD_TESTS=OFF -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF \
        -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_LIBXML2=OFF \
        -DCROSS_TOOLCHAIN_FLAGS_NATIVE="-DCMAKE_C_COMPILER=gcc;-DCMAKE_CXX_COMPILER=g++;-DLLVM_ENABLE_EH=ON;-DLLVM_ENABLE_RTTI=ON" \
        > /deps/dxc-cmake.log 2>&1 ||
        { tail -30 /deps/dxc-cmake.log; exit 1; }
    nice ninja -C "$b" -j"$jobs" dxcompiler > /deps/dxc-build.log 2>&1 || { tail -40 /deps/dxc-build.log; exit 1; }
    "$ndk_bin/bin/llvm-strip" -o "$libs/libdxcompiler.so" "$b/lib/libdxcompiler.so"

    # XenosRecomp as make_kit.sh builds it (asserts on: they reject bad shaders), against that library, which it
    # finds beside itself ($ORIGIN in a linker flag: CMake sets no rpath on Android; quoted from the build's shell).
    cmake -P cmake/patches.cmake
    x=/deps/build-xenos
    # shellcheck disable=SC2086
    cmake -S thirdparty/XenosRecomp -B "$x" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_FLAGS_RELEASE=-O2 -DCMAKE_C_FLAGS_RELEASE=-O2 -DBUILD_SHARED_LIBS=OFF \
        -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="-include cstdlib $maps" -DCMAKE_PROJECT_INCLUDE="$src/tools/android/dxc.cmake" \
        -DARKEYAN_DXC_LIBRARY="$libs/libdxcompiler.so" -DCMAKE_EXE_LINKER_FLAGS="-Wl,-rpath,'\$ORIGIN'" \
        > /deps/xenos-cmake.log 2>&1 || { tail -30 /deps/xenos-cmake.log; exit 1; }
    nice ninja -C "$x" -j"$jobs" XenosRecomp > /deps/xenos-build.log 2>&1 || { tail -40 /deps/xenos-build.log; exit 1; }
    "$ndk_bin/bin/llvm-strip" -o "$libs/libxenosrecomp.so" "$x/XenosRecomp/XenosRecomp"
    echo "shaders: $(ls "$libs")"
}

# The game's Java side, for every game's APK (game_apk.h): SDL's activity classes and tools/android/game/.
game_dex() { # <output folder>
    w=/tmp/game-dex
    rm -rf "${w:?}"
    mkdir -p "$w/classes" "$1"
    sdl_java=$src/thirdparty/SDL/android-project/app/src/main/java
    # shellcheck disable=SC2046
    javac -nowarn --release 11 -encoding utf-8 -classpath "$ANDROID_JAR" -d "$w/classes" \
        "$sdl_java"/org/libsdl/app/*.java $(find "$src/tools/android/game/src" -name '*.java') 2> "$w/javac.log" ||
        { cat "$w/javac.log"; exit 1; }
    java -cp "$ANDROID_JAR:$w/classes" "$src/tools/android/game/check/GameLibrariesCheck.java"
    # shellcheck disable=SC2046
    "$ANDROID_BUILD_TOOLS/d8" --release --min-api $api --lib "$ANDROID_JAR" --output "$1" $(find "$w/classes" -name '*.class')
}

# Each game's runtime, as tools/make_kit.sh builds it for the desktops (build_runtime): compiled against the public
# headers (tools/abi/headers.py) and a game-free ppc folder, every input of libmain.so's link but the game code, packed
# by kit_commands.py into lib/ and commands/<game>/.
runtimes() {
    b=/deps/build-kit-runtime
    build_ffmpeg
    mkdir -p "$b"
    for g in $kit_games; do
        case $g in
            battlegrounds) arm_runtime "$b" "$g" ArkeyanBattlegrounds; continue ;;
            lostislands) arm_runtime "$b" "$g" ArkeyanLostIslands; continue ;;
            cloudpatrol) arm_runtime "$b" "$g" ArkeyanCloudPatrol; continue ;;
        esac
        [ -f "$b/abi/$g/ppc_config.h" ] || { echo "error: no $b/abi/$g/ppc_config.h (emitted outside the image)" >&2; exit 1; }
        mkdir -p "$b/stub-ppc"
        for header in ppc_config.h ppc_context.h; do
            cmp -s "$b/abi/$g/$header" "$b/stub-ppc/$header" || cp "$b/abi/$g/$header" "$b/stub-ppc/"
        done
        [ -f "$b/stub-ppc/ppc_func_mapping.cpp" ] || : > "$b/stub-ppc/ppc_func_mapping.cpp"
        [ -f "$b/stub-ppc/shader_cache.cpp" ] || : > "$b/stub-ppc/shader_cache.cpp"
        # shellcheck disable=SC2086
        cmake -S . -B "$b/runtime" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG $maps" -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG $maps" \
            -DARKEYAN_KIT_BUILD=ON -DARKEYAN_GAME="$g" -DARKEYAN_PPC_DIR="$b/stub-ppc" -DARKEYAN_LAYOUT_RECORD=ON \
            -DARKEYAN_FFMPEG_ROOT="$ffmpeg" > "$b/cmake-$g.log" 2>&1 || { tail -20 "$b/cmake-$g.log"; exit 1; }
        ninja -C "$b/runtime" -t commands ArkeyanRuntime | tail -1 | tr ' ' '\n' | grep -E '\.(o|a)$' |
            grep -v -E '^[-/]' | grep -v -E 'libArkeyanRecompLib|libArkeyanShaderCache|guest_layout_record' | sort -u |
            (cd "$b/runtime" && xargs nice ninja -j"$jobs") > "$b/build-$g.log" 2>&1 ||
            { tail -30 "$b/build-$g.log"; exit 1; }
        python3 -I tools/arkeyan-builder/kit_commands.py "$g" "$b/runtime" "$b/stub-ppc" "$kit"
    done
    # Debug info and local symbols out (they hold this machine's paths); the objects keep what the link needs.
    find "$kit/lib" -name '*.o' -o -name '*.a' | while read -r f; do "$ndk_bin/bin/llvm-strip" -g "$f"; done
}

# A phone game's host (<build> <game> <target>), as tools/make_kit.sh's build_runtime builds it: every input of
# libgame.so's link but the translated code, which Arkeyan-Builder compiles from the player's package.
arm_runtime() {
    stub=$1/arm-stub
    mkdir -p "$stub" "$1/stub-ppc"
    for source in arm_func_mapping.cpp ppc_func_mapping.cpp; do
        [ -f "$stub/$source" ] || : > "$stub/$source"
    done
    # shellcheck disable=SC2086
    cmake -S . -B "$1/arm-runtime" -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG $maps" -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG $maps" \
        -DARKEYAN_KIT_BUILD=ON -DARKEYAN_GAME=ssa -DARKEYAN_PPC_DIR="$stub" -DARKEYAN_$(echo "$2" | tr '[:lower:]' '[:upper:]')_ARM_DIR="$stub" \
        -DARKEYAN_LAYOUT_RECORD=OFF -DARKEYAN_FFMPEG_ROOT="$ffmpeg" > "$1/cmake-$2.log" 2>&1 ||
        { tail -20 "$1/cmake-$2.log"; exit 1; }
    ninja -C "$1/arm-runtime" -t commands "$3" | tail -1 | tr ' ' '\n' | grep -E '\.(o|a)$' |
        grep -v -E '^[-/]' | grep -v "lib$3Code" | sort -u |
        (cd "$1/arm-runtime" && xargs nice ninja -j"$jobs") > "$1/build-$2.log" 2>&1 ||
        { tail -30 "$1/build-$2.log"; exit 1; }
    python3 -I tools/arkeyan-builder/kit_commands.py "$2" "$1/arm-runtime" "$stub" "$kit" "$3"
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
    # The firewall headers hold names that differ only in case (xt_MARK.h, xt_mark.h), which a Mac cannot extract
    # (tools/ci/check_kit.sh); nothing built on the device includes them.
    rm -rf "$kit/sysroot/usr/include/linux"/netfilter*
    mkdir -p "$kit/sysroot/usr/lib/aarch64-linux-android"
    cp "$sysroot/usr/lib/aarch64-linux-android"/*.a "$kit/sysroot/usr/lib/aarch64-linux-android/"
    cp -R "$sysroot/usr/lib/aarch64-linux-android/$api" "$kit/sysroot/usr/lib/aarch64-linux-android/"
    # The device clang's own headers (stddef.h, arm_neon.h, ...); the NDK's builtins and unwinder (Apache-2.0 with
    # LLVM exception), in the layout clang looks for under -resource-dir; libatomic for link.args' -latomic.
    cp -R "/deps/build-llvm/lib/clang/${llvm_version%%.*}/include" "$kit/clang/"
    ndk_rt=$(ls -d "$ndk_bin"/lib/clang/*/lib/linux)
    cp "$ndk_rt/libclang_rt.builtins-aarch64-android.a" "$kit/clang/lib/linux/"
    cp "$ndk_rt/aarch64/libunwind.a" "$ndk_rt/aarch64/libatomic.a" "$kit/clang/lib/linux/aarch64/"
    for g in ssa giants swapforce trapteam superchargers imaginators racing battlegrounds lostislands cloudpatrol; do
        mkdir -p "$kit/config/$g"
        [ ! -d "$(tools/game_dir.sh $g)/config" ] || cp $(tools/game_dir.sh $g)/config/* "$kit/config/$g/"
        cp "$(tools/game_dir.sh $g)/game.txt" "$kit/config/$g/game.txt"
    done
    cp thirdparty/XenonRecomp/XenonUtils/ppc_context.h thirdparty/XenosRecomp/XenosRecomp/shader_common.h \
        consoles/xbox360/guest_layout.h "$kit/share/"
    mkdir -p "$kit/include"
    cp runtime/indirect_call_guard.h runtime/gpu/shader_cache.h "$kit/include/"
    cp -R thirdparty/XenonRecomp/thirdparty/simde "$kit/include/simde"
    rm -rf "$kit/include/simde/.git"
    runtimes
    sh tools/android/link_check.sh "$kit" /deps/build-kit-runtime/link-check $kit_games
    game_dex "$kit/android"
    cp "$ANDROID_NDK/NOTICE" "$kit/licenses/android-ndk-NOTICE.txt"
    cp "$sysroot/NOTICE" "$kit/licenses/android-sysroot-NOTICE.txt"
    cp "$ndk_bin/NOTICE" "$kit/licenses/android-ndk-toolchain-NOTICE.txt"
    cp "/deps/llvm-project-$llvm_version.src/llvm/LICENSE.TXT" "$kit/licenses/LLVM-LICENSE.txt"
    cp LICENSE "$kit/licenses/LICENSE.txt"
    # FFmpeg (LGPL-2.1-or-later, linked statically into each game and Arkeyan-Builder): its source without tests/ (as
    # tools/make_kit.sh), its build script and licence, and Arkeyan-Builder's objects and link recipe for a relink.
    ffsrc=$ffmpeg_work/ffmpeg-8.1.2.tar.xz
    ffarchive=$ffmpeg_work/ffmpeg-8.1.2-without-tests.tar.xz
    if [ ! -f "$ffarchive" ]; then
        xz -dc "$ffsrc" | tar --delete --wildcards 'ffmpeg-8.1.2/tests' | xz > "$ffarchive.$$"
        mv "$ffarchive.$$" "$ffarchive"
    fi
    cp "$ffarchive" "$kit/licenses/"
    cp tools/ffmpeg/build.sh "$kit/licenses/ffmpeg-build.sh"
    tar -xJOf "$ffarchive" ffmpeg-8.1.2/COPYING.LGPLv2.1 > "$kit/licenses/FFmpeg-COPYING.LGPLv2.1.txt"
    python3 -I tools/arkeyan-builder/kit_relink.py --pack /deps/build-tools "$kit"
    # XenosRecomp and its compiler (the shaders step), which ship in the launcher's APK beside clang.
    y=thirdparty/XenosRecomp/thirdparty
    cp resources/kit-licenses/DirectXShaderCompiler-LICENSE.TXT "$kit/licenses/"
    cp "/deps/dxc-$dxc_version/external/SPIRV-Tools/LICENSE" "$kit/licenses/SPIRV-Tools-Apache-2.0.txt"
    cp "/deps/dxc-$dxc_version/external/SPIRV-Headers/LICENSE" "$kit/licenses/SPIRV-Headers-LICENSE.txt"
    cp thirdparty/XenosRecomp/LICENSE.md "$kit/licenses/XenosRecomp-MIT.txt"
    cp "$y/smol-v/license.txt" "$kit/licenses/smol-v.txt"
    cp "$y/zstd/LICENSE" "$kit/licenses/zstd-BSD-3-Clause.txt"
    cp "$y/xxHash/LICENSE" "$kit/licenses/xxHash-BSD-2-Clause.txt"
    cp "$y/fmt/LICENSE" "$kit/licenses/fmt-MIT.txt"
    revision=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
    # As tools/make_kit.sh: the release tag tools/ci/kits_local.sh attaches the kit to, else the nearest release tag.
    version=${LAUNCHER_TAG:-$(git describe --tags --match 'v[0-9]*' 2>/dev/null || echo 0.0.0)}
    {
        echo "platform=android-arm64"
        echo "version=${version#v}"
        echo "games=$(echo $kit_games | tr ' ' ',')"
        # Format 2: public headers, their ABI ids, and the record version Arkeyan-Builder writes (consoles/xbox360/guest_layout.h).
        echo "kit_format=2"
        echo "layout_record=$(sed -n 's/.*GuestLayoutVersion = \([0-9]*\);/\1/p' consoles/xbox360/guest_layout.h)"
        for g in $kit_games; do
            echo "game_version.$g=$(sed -n 's/^version=//p' "$(tools/game_dir.sh $g)/game.txt")"
            case $g in battlegrounds | lostislands | cloudpatrol) continue ;; esac
            echo "abi.policy.$g=$(python3 -I tools/abi/headers.py ids "/deps/build-kit-runtime/abi/$g" | sed -n 's/^policy=//p')"
        done
        first=${ppc_games%% *}
        echo "abi.context=$(python3 -I tools/abi/headers.py ids "/deps/build-kit-runtime/abi/$first" | sed -n 's/^context=//p')"
        echo "android_api=$api"
        echo "clang=$llvm_version"
        echo "ndk=$(sed -n 's/^Pkg.Revision *= *//p' "$ANDROID_NDK/source.properties")"
        echo "build=$revision"
    } > "$kit/kit.txt"
    # The file list the desktop kits carry (tools/make_kit.sh), checked by tools/kit_scan.sh and tools/ci/kits.py.
    (cd "$kit" && find . -type f ! -name files.sha256 | sed 's|^\./||' | LC_ALL=C sort | tr '\n' '\0' | xargs -0 sha256sum) > /tmp/files.sha256
    mv /tmp/files.sha256 "$kit/files.sha256"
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

# What tools/android/apk_device_test.sh pushes: the APK writer's test, which packs on the device, and what it packs.
apk() {
    d=$src/dist/arkeyan-apk-device
    rm -rf "${d:?}"
    mkdir -p "$d"
    # A tools build of its own, and the kit step's runtime build folder.
    # shellcheck disable=SC2086
    cmake -S . -B /deps/build-apk-tools -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release -DARKEYAN_TOOLS_ONLY=ON \
        -DARKEYAN_FFMPEG=OFF -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="-UXENON_RECOMP_USE_ALIAS -include cstdlib $maps" \
        > /deps/apk-cmake.log 2>&1 || { tail -30 /deps/apk-cmake.log; exit 1; }
    nice ninja -C /deps/build-apk-tools -j"$jobs" ArkeyanApkTest > /deps/apk-build.log 2>&1 || { tail -30 /deps/apk-build.log; exit 1; }
    # The runtime-only build, as the tests step makes it (a kit's runtime build has no shader cache to link).
    # shellcheck disable=SC2086
    cmake -S . -B /deps/build-apk-runtime -G Ninja $android_cmake -DCMAKE_BUILD_TYPE=Release -DARKEYAN_TESTS_ONLY=ON \
        -DCMAKE_C_FLAGS="$maps" -DCMAKE_CXX_FLAGS="$maps" >> /deps/apk-cmake.log 2>&1 || { tail -30 /deps/apk-cmake.log; exit 1; }
    nice ninja -C /deps/build-apk-runtime -j"$jobs" ArkeyanDisplayCheck >> /deps/apk-build.log 2>&1 ||
        { tail -30 /deps/apk-build.log; exit 1; }
    "$ndk_bin/bin/llvm-strip" -o "$d/ArkeyanApkTest" "$(find /deps/build-apk-tools -name ArkeyanApkTest -type f | head -1)"
    "$ndk_bin/bin/llvm-strip" -o "$d/libgame.so" /deps/build-apk-runtime/ArkeyanRuntime/libdisplaycheck.so
    game_dex "$d"
    echo "apk: $(ls "$d")"
}

app() {
    sh "$src/tools/android/toolchain_test/build_apk.sh" "$libs" "$src/dist/arkeyan-toolchain-test.apk" "$kit_zip"
}

for step in $steps; do
    case $step in
        toolchain | tools | shaders | kit | app | tests | apk) $step ;;
        *) echo "usage: tools/android/build.sh [toolchain] [tools] [shaders] [kit] [app] [tests] [apk]" >&2; exit 2 ;;
    esac
done
