#!/bin/sh
# Builds the player kits: dist/skylanders-kit-<platform>/ and its .zip (skylanders-kit-<platform>.zip, the only name the
# release carries, docs/release/launcher/updates_release.md).
# A kit holds Arkeyan-Builder, XenonRecomp, XenosRecomp, the
# prebuilt runtime of every game (everything but the game code: SDL, plume, FFmpeg, ... as static libraries and objects),
# the headers and command templates that compile the player's ppc/ against it, each game's config, dxc, fonts and the
# licences. Nothing from the game: the player's Arkeyan-Builder derives the game code and shaders from their disc, and picks the
# game by the SHA-256 of its default.xex (docs/release/launcher/kit_contract.md).
#
#   tools/make_kit.sh [windows] [macos] [linux]        (default: windows and macos)
#   KIT_GAMES="ssa" tools/make_kit.sh macos            (a kit of some games only; default: all)
#   KIT_GAMES="racing" KIT_LAYOUT_RECORD=1 tools/make_kit.sh macos  (#72: kit_format=2, public sources only)
#   tools/make_kit.sh prepare; KIT_PREPARED=1 tools/make_kit.sh macos & ...   (the platforms side by side, #20)
#
# The default kit needs private/<game>/ppc/ppc_config.h and ppc_context.h of every game (SSA: tools/prepare_game.sh;
# the others: Arkeyan-Builder's output, docs/release/launcher/kit_contract.md; the runtime is compiled against these two
# headers: the memory layout constants and XenonRecomp's context; no game code). Racing also needs ppc_recomp_shared.h
# and ppc_module_link.h. The script refreshes the Xbox edition fingerprints
# from the discs (SSA_ISO...). A KIT_LAYOUT_RECORD=1 kit (docs/release/launcher/kits_without_disc.md, step 4) reads
# neither: its runtimes are compiled against the headers tools/abi/headers.py emits from public sources, they read the
# Xbox code layout from the record Arkeyan-Builder writes at install, and kit.txt carries the headers' ABI ids; no disc, no
# private/<game>/, no fingerprints. KIT_HEADERS_FROM_PRIVATE=1 compiles such a kit against private/<game>/ppc instead,
# for the parity gate only (tools/parity/public.rules).
# Every kit needs submodules and, for Windows (and the licence of every kit but Linux's), llvm-mingw 20260922
# (LLVM_MINGW_ROOT, else $KIT_DEPS/toolchains, as tools/build_windows.sh), the minimal LGPL FFmpeg per target
# (FFMPEG_WINDOWS, FFMPEG_MACOS, FFMPEG_LINUX, else $KIT_DEPS/ffmpeg/<target>, built when out of date) and its source
# ($KIT_DEPS/ffmpeg/work, downloaded when missing). KIT_DEPS (default private/) holds only these public downloads and
# builds. The Linux kit is built in Docker (tools/linux/kit.Dockerfile, in an image of the Docker host's architecture:
# zig's clang cross-compiles for x86-64 and glibc 2.34, the compiler the player's Arkeyan-Builder downloads), KIT_DEPS
# mounted. JOBS (default 6) sets the parallelism.
# The platforms share the submodule patches, the public headers (build-kit-abi/, .scratch/abi/), the FFmpeg source and
# its archive without tests (in $KIT_DEPS/ffmpeg/work):
# `prepare` makes them once, and a KIT_PREPARED=1 run reuses them instead of writing them again, so that several
# platforms can be built at the same time (tools/ci/kits_local.sh).
# KIT_CCACHE=1 (ccache, below) reuses earlier compiles.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
jobs=${JOBS:-6}
platforms=${*:-windows macos}
cd "$root"

games=${KIT_GAMES:-ssa giants swapforce swapforce_wiiu trapteam trapteam_wiiu superchargers superchargers_wiiu ssa_wiiu imaginators imaginators_wiiu racing battlegrounds lostislands cloudpatrol ssa_3ds giants_3ds swapforce_3ds trapteam_3ds racing_3ds}
# The code layout record (#72, docs/release/launcher/kits_without_disc.md, steps 3 and 4): off by default, the kit as
# before. On: the runtimes' headers from public sources (headers=public), unless KIT_HEADERS_FROM_PRIVATE=1.
case ${KIT_LAYOUT_RECORD:-0} in
    0) layout_record=OFF ;;
    1) layout_record=ON ;;
    *) echo "error: KIT_LAYOUT_RECORD is 0 or 1" >&2; exit 1 ;;
esac
case $layout_record/${KIT_HEADERS_FROM_PRIVATE:-0} in
    OFF/0 | ON/1) headers=private ;;
    ON/0) headers=public ;;
    *) echo "error: KIT_HEADERS_FROM_PRIVATE=1 goes with KIT_LAYOUT_RECORD=1" >&2; exit 1 ;;
esac
# The public build dependencies (llvm-mingw, FFmpeg and its source); a folder outside the checkout too.
deps=${KIT_DEPS:-$root/private}
. tools/pins.env
# KIT_CCACHE=1: every compile goes through ccache, its cache in KIT_CCACHE_DIR (default $KIT_DEPS/ccache). The key holds
# the flags, and with them the checkout's path (-ffile-prefix-map): only a checkout at the same path hits.
case ${KIT_CCACHE:-0} in
    0) launch="" ;;
    1)
        command -v ccache > /dev/null || { echo "error: KIT_CCACHE=1 needs ccache" >&2; exit 1; }
        launch=ccache
        mkdir -p "${KIT_CCACHE_DIR:-$deps/ccache}"
        CCACHE_DIR=$(cd "${KIT_CCACHE_DIR:-$deps/ccache}" && pwd)
        export CCACHE_DIR CCACHE_MAXSIZE=${CCACHE_MAXSIZE:-30G}
        # base_dir would hand the compiler relative paths, and the objects would differ from a build without ccache.
        export CCACHE_BASEDIR=
        # The compiler's own version: Xcode's /usr/bin shims keep their mtime (ccache's default check) across updates.
        # zig, the Linux kit's, has no --version.
        if [ -x /opt/zig/zig ] && [ "$(uname -s)" = Linux ]; then
            export CCACHE_COMPILERCHECK='%compiler% version'
        else
            export CCACHE_COMPILERCHECK='%compiler% --version'
        fi
        ;;
    *) echo "error: KIT_CCACHE is 0 or 1" >&2; exit 1 ;;
esac
# Empty, they clear a launcher an earlier configure of the same build folder cached.
launchers="-DCMAKE_C_COMPILER_LAUNCHER=$launch -DCMAKE_CXX_COMPILER_LAUNCHER=$launch -DCMAKE_OBJC_COMPILER_LAUNCHER=$launch -DCMAKE_OBJCXX_COMPILER_LAUNCHER=$launch"
abi=$root/build-kit-abi
# The Wii host also needs shared function declarations; private builds retain the module-link header.
ppc_headers() { if [ $headers = private ]; then echo "private/$1/ppc"; else echo "$abi/$1"; fi; }
# An ARM game has no PowerPC headers: its host is built without anything of the translation. Its target, else nothing.
arm_target_for_game() {
    case $1 in
        ssa_3ds) echo ArkeyanSpyro3ds ;;
        giants_3ds) echo ArkeyanGiants3ds ;;
        swapforce_3ds) echo ArkeyanSwapForce3ds ;;
        trapteam_3ds) echo ArkeyanTrapTeam3ds ;;
        racing_3ds) echo ArkeyanRacing3ds ;;
        battlegrounds) echo ArkeyanBattlegrounds ;;
        lostislands) echo ArkeyanLostIslands ;;
        cloudpatrol) echo ArkeyanCloudPatrol ;;
    esac
}
ppc_games=""
for g in $games; do [ -n "$(arm_target_for_game "$g")" ] || ppc_games="${ppc_games:+$ppc_games }$g"; done
[ -n "$ppc_games" ] || { echo "error: a 3DS or Android game needs another game in KIT_GAMES: the kit's ABI ids come from it" >&2; exit 1; }
for g in $games; do
    sed -n 's/^version=//p' "$(tools/game_dir.sh $g)/game.txt" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$' || { echo "error: games/*/$g/game.txt has no version=X.Y.Z" >&2; exit 1; }
done
for g in $ppc_games; do
    if [ $headers = public ] && [ "${KIT_PREPARED:-0}" != 1 ]; then
        # The Linux kit image has no clang++: zig's builds the host emitter there.
        [ -x /opt/zig/zig ] && [ "$(uname -s)" = Linux ] && emit_cxx="/opt/zig/zig c++" || emit_cxx=${CXX:-clang++}
        rm -rf "${abi:?}/$g"
        python3 -I tools/abi/headers.py emit "$g" "$abi/$g" --cxx "$emit_cxx" > /dev/null ||
            { echo "error: tools/abi/headers.py could not emit the $g headers" >&2; exit 1; }
    fi
    required_headers="ppc_config.h ppc_context.h"
    if [ "$g" = racing ]; then
        required_headers="$required_headers ppc_recomp_shared.h"
        [ $headers != private ] || required_headers="$required_headers ppc_module_link.h"
    fi
    for header in $required_headers; do
        [ -f "$(ppc_headers $g)/$header" ] || { echo "error: no $(ppc_headers $g)/$header: translate the $g disc once (docs/release/launcher/kit_contract.md)" >&2; exit 1; }
    done
    # The player's game folder gets this game's config, hashes and name from games/*/<g>/game.txt; its hashes must be the
    # ones the runtime's disc check (games/*/<g>/info.cpp) accepts.
    ! grep -q '^platform=' "$(tools/game_dir.sh $g)/game.txt" || continue
    for sha in $(sed -n 's/^xex_sha256=//p' "$(tools/game_dir.sh $g)/game.txt" | tr ',' ' '); do
        grep -q "$sha" "$(tools/game_dir.sh $g)/info.cpp" || { echo "error: games/*/$g/game.txt lists a default.xex hash that games/*/$g/info.cpp does not" >&2; exit 1; }
    done
    # The loaded images of those releases: Arkeyan-Builder accepts another edition with one of them (edition_finder.md).
    for sha in $(sed -n 's/^image_sha256=//p' "$(tools/game_dir.sh $g)/game.txt" | tr ',' ' '); do
        grep -q "$sha" "$(tools/game_dir.sh $g)/info.cpp" || { echo "error: games/*/$g/game.txt lists an image hash that games/*/$g/info.cpp does not" >&2; exit 1; }
    done
    grep -q '^image_sha256=' "$(tools/game_dir.sh $g)/game.txt" || { echo "error: games/*/$g/game.txt has no image_sha256=" >&2; exit 1; }
done
# One XenonRecomp context for the kit: the player's XenonRecomp writes the same ppc_context.h for every game.
first=${ppc_games%% *}
for g in $ppc_games; do
    cmp -s "$(ppc_headers $g)/ppc_context.h" "$(ppc_headers $first)/ppc_context.h" ||
        { echo "error: $(ppc_headers $g)/ppc_context.h differs from $first's: translate the discs again with one XenonRecomp" >&2; exit 1; }
done
# The kit's version is the release it is built for (docs/release/launcher/kit_contract.md): the tag kits_local.sh
# attaches it to, else the nearest release tag (a test kit: 0.9.9b3-4-gabc1234).
version=${KIT_VERSION:-${LAUNCHER_TAG:-$(git describe --tags --match 'v[0-9]*' 2>/dev/null || echo 0.0.0)}}
version=${version#v}
# Static libraries are byte-identical between the games' builds only if archives carry no timestamps (Apple's ar).
export ZERO_AR_DATE=1
# Nothing of this machine in a kit: every compile and assembly maps the checkout's path to ".", so neither __FILE__ nor debug
# info nor an assert message holds it (tools/kit_scan.sh checks the result).
maps="-ffile-prefix-map=$root=. -fmacro-prefix-map=$root=. -fdebug-prefix-map=$root=."
revision=$(git rev-parse --short HEAD)$(git diff --quiet HEAD -- . || echo -dirty)

# macOS: the game's bundle template, its Info.plist naming its executable.
copy_plist() { # <folder of the bundle> <game> <build dir>
    plist=$1/$(sed -n 's/^runtime=//p' "$(tools/game_dir.sh $2)/game.txt").app/Contents/Info.plist
    [ -f "$plist" ] || return 0
    mkdir -p "$3/kit/res/$2"
    cp "$plist" "$3/kit/res/$2/"
}

# Configures <build>/runtime for a game against a game-free ppc directory (the two headers, empty sources), builds every
# input of ArkeyanRuntime's link but the game code and shader cache libraries, and the code layout record (the player's
# install writes its own), and packs them into <build>/kit (tools/arkeyan-builder/kit_commands.py). The games share the
# tree, one after the other: ninja compiles again only what a game's configure changed (its own files, and the files
# that read its ppc_config.h, its id or its addresses: runtime/CMakeLists.txt), so the rest of the runtime and the
# libraries are compiled once per platform.
build_runtime() { # <build dir> <game> <cmake args...>
    rb=$1
    game=$2
    shift 2
    arm_target=$(arm_target_for_game "$game")
    if [ -n "$arm_target" ]; then
        stub=$rb/arm-stub
        runtime=$rb/arm-runtime
        mkdir -p "$stub"
        # The Xbox targets are configured, not built: their mapping only has to exist.
        for source in arm_func_mapping.cpp ppc_func_mapping.cpp; do
            [ -f "$stub/$source" ] || : > "$stub/$source"
        done
        # -U: the folder of the game before, still in the cache, would give this one its id (consoles/3ds/CMakeLists.txt).
        # shellcheck disable=SC2086
        cmake -S . -B "$runtime" -G Ninja $launchers -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG $maps" \
            -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG $maps" -DARKEYAN_KIT_BUILD=ON -DARKEYAN_GAME=ssa \
            -DARKEYAN_PPC_DIR="$root/$stub" -U "ARKEYAN_*_ARM_DIR" -DARKEYAN_$(echo "$game" | tr "[:lower:]" "[:upper:]")_ARM_DIR="$root/$stub" -DARKEYAN_LAYOUT_RECORD=OFF "$@" \
            > "$rb/runtime-cmake-$game.log" 2>&1 || { tail -20 "$rb/runtime-cmake-$game.log"; exit 1; }
        ninja -C "$runtime" -t commands "$arm_target" | tail -1 | tr ' ' '\n' | grep -E '\.(obj|o|res|a)$' |
            grep -v -E '^[-/]' | grep -v "lib${arm_target}Code" | sort -u |
            (cd "$runtime" && xargs nice ninja -j"$jobs") > "$rb/runtime-build-$game.log" 2>&1 ||
            { tail -30 "$rb/runtime-build-$game.log"; exit 1; }
        python3 -I tools/arkeyan-builder/kit_commands.py "$game" "$runtime" "$stub" "$rb/kit" "$arm_target"
        copy_plist "$runtime" "$game" "$rb"
        return
    fi
    case $game in
        racing) console=ArkeyanWii ppc_option=ARKEYAN_WII_PPC_DIR stub=$rb/wii-stub runtime=$rb/wii-runtime bundle=$rb/wii-runtime ;;
        *_wiiu) console=ArkeyanWiiu ppc_option=ARKEYAN_WIIU_PPC_DIR stub=$rb/wiiu-stub runtime=$rb/wiiu-runtime bundle=$rb/wiiu-runtime/consoles/wiiu ;;
        *) console="" ;;
    esac
    if [ -n "$console" ]; then
        mkdir -p "$stub"
        # A previous private build may have left a module-link header; public builds must omit it.
        [ $headers != public ] || rm -f "$stub/ppc_module_link.h"
        for header in "$(ppc_headers $game)"/ppc_*.h; do
            cmp -s "$header" "$stub/$(basename "$header")" || cp "$header" "$stub/"
        done
        # Empty sources: the player's install translates them. The last two are a Wii U game's.
        for source in ppc_func_mapping.cpp ppc_wiiu_glue.cpp shader_cache.cpp; do
            [ -f "$stub/$source" ] || : > "$stub/$source"
        done
        # The Xbox targets remain configured for shared host libraries, without compiling their translated code.
        # shellcheck disable=SC2086
        cmake -S . -B "$runtime" -G Ninja $launchers -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG $maps" \
            -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG $maps" -DARKEYAN_KIT_BUILD=ON -DARKEYAN_GAME=ssa \
            -DARKEYAN_PPC_DIR="$root/$stub" -D$ppc_option="$root/$stub" -DARKEYAN_WIIU_GAME="$game" -DARKEYAN_LAYOUT_RECORD=OFF \
            -DARKEYAN_PIPELINE_BASELINE="$("$root/tools/game_dir.sh" $game)/pipelines/baseline.zst" "$@" \
            > "$rb/runtime-cmake-$game.log" 2>&1 || { tail -20 "$rb/runtime-cmake-$game.log"; exit 1; }
        ninja -C "$runtime" -t commands ${console}Runtime | tail -1 | tr ' ' '\n' | grep -E '\.(obj|o|res|a)$' |
            grep -v -E '^[-/]' | grep -v -E "lib(${console}RecompLib|ArkeyanShaderCache)" | sort -u |
            (cd "$runtime" && xargs nice ninja -j"$jobs") > "$rb/runtime-build-$game.log" 2>&1 ||
            { tail -30 "$rb/runtime-build-$game.log"; exit 1; }
        python3 -I tools/arkeyan-builder/kit_commands.py "$game" "$runtime" "$stub" "$rb/kit" ${console}Runtime
        copy_plist "$bundle" "$game" "$rb"
        return
    fi
    mkdir -p "$rb/stub-ppc"
    # Copied only when they differ: a new date would compile their includers again.
    for header in ppc_config.h ppc_context.h; do
        cmp -s "$(ppc_headers $game)/$header" "$rb/stub-ppc/$header" || cp "$(ppc_headers $game)/$header" "$rb/stub-ppc/"
    done
    [ -f "$rb/stub-ppc/ppc_func_mapping.cpp" ] || : > "$rb/stub-ppc/ppc_func_mapping.cpp"
    [ -f "$rb/stub-ppc/shader_cache.cpp" ] || : > "$rb/stub-ppc/shader_cache.cpp"
    # shellcheck disable=SC2086 # launchers is several arguments
    cmake -S . -B "$rb/runtime" -G Ninja $launchers -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG $maps" \
        -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG $maps" -DARKEYAN_KIT_BUILD=ON -DARKEYAN_GAME="$game" -DARKEYAN_PPC_DIR="$root/$rb/stub-ppc" -DARKEYAN_LAYOUT_RECORD=$layout_record "$@" > "$rb/runtime-cmake-$game.log" 2>&1 ||
        { tail -20 "$rb/runtime-cmake-$game.log"; exit 1; }
    ninja -C "$rb/runtime" -t commands ArkeyanRuntime | tail -1 | tr ' ' '\n' | grep -E '\.(obj|o|res|a)$' |
        grep -v -E '^[-/]' | grep -v -E 'libArkeyanRecompLib|libArkeyanShaderCache|guest_layout_record' | sort -u |
        (cd "$rb/runtime" && xargs nice ninja -j"$jobs") > "$rb/runtime-build-$game.log" 2>&1 ||
        { tail -30 "$rb/runtime-build-$game.log"; exit 1; }
    python3 -I tools/arkeyan-builder/kit_commands.py "$game" "$rb/runtime" "$rb/stub-ppc" "$rb/kit"
    copy_plist "$rb/runtime/ArkeyanRuntime" "$game" "$rb"
}

# The runtime of every game (cmake args after the build dir go to each), packed into <build dir>/kit.
build_runtimes() { # <build dir> <cmake args...>
    d=$1
    shift
    rm -rf "${d:?}/kit"
    for g in $games; do
        build_runtime "$d" "$g" "$@"
    done
}

# Arkeyan-Builder and XenonRecomp (root project, tools only; Arkeyan-Builder links the same static FFmpeg as the games, for --menu-music: the
# callers pass -DARKEYAN_FFMPEG_ROOT), XenosRecomp (its own project; asserts stay on, as in
# tools/shaders/build_cache.sh: they reject bad shaders).
build_tools() { # <build dir> <extra C++ flags for XenosRecomp> <cmake args...>
    b=$1
    xenos_flags=$2
    shift 2
    # -U: XenonRecomp built by clang outside Apple emits weak aliases instead of wrapper functions; every kit
    # emits the wrappers, the form the macOS-built game code always had (tested on every platform).
    # shellcheck disable=SC2086
    cmake -S . -B "$b/tools" -G Ninja $launchers -DCMAKE_BUILD_TYPE=Release -DARKEYAN_FFMPEG=ON -DARKEYAN_TOOLS_ONLY=ON \
        -DARKEYAN_KIT_VERSION="$version" -DCMAKE_C_FLAGS="$maps ${tool_flags:-}" -DCMAKE_ASM_FLAGS="$maps" -DCMAKE_CXX_FLAGS="-UXENON_RECOMP_USE_ALIAS $maps ${tool_flags:-}" "$@" \
        > "$b/tools-cmake.log" 2>&1 || { tail -20 "$b/tools-cmake.log"; exit 1; }
    nice ninja -C "$b/tools" -j"$jobs" Arkeyan-Builder XenonRecomp ArkeyanArmRecomp ArkeyanLatteRecomp > "$b/tools-build.log" 2>&1 ||
        { tail -30 "$b/tools-build.log"; exit 1; }
    # shellcheck disable=SC2086
    cmake -S thirdparty/XenosRecomp -B "$b/xenos" -G Ninja $launchers -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE=-O2 -DCMAKE_SKIP_BUILD_RPATH=ON \
        -DCMAKE_C_FLAGS_RELEASE=-O2 -DBUILD_SHARED_LIBS=OFF -DCMAKE_C_FLAGS="$maps ${tool_flags:-}" -DCMAKE_ASM_FLAGS="$maps" -DCMAKE_CXX_FLAGS="$xenos_flags $maps ${tool_flags:-}" "$@" \
        ${xenos_link:+-DCMAKE_EXE_LINKER_FLAGS="$xenos_link"} > "$b/xenos-cmake.log" 2>&1 || { tail -20 "$b/xenos-cmake.log"; exit 1; }
    nice ninja -C "$b/xenos" -j"$jobs" XenosRecomp > "$b/xenos-build.log" 2>&1 || { tail -30 "$b/xenos-build.log"; exit 1; }
}

# The FFmpeg source as released, but for tests/ (fate reference data: not part of the library, and it holds names
# that have no place in a kit). The build script downloads and checks the original, by its SHA-256. Made once for every
# kit (xz takes half a minute on one core), and kept: after a change to what it leaves out, delete it.
ffmpeg_archive=$deps/ffmpeg/work/ffmpeg-8.1.2-without-tests.tar.xz
ffmpeg_source() {
    [ ! -f "$ffmpeg_archive" ] || return 0
    ffsrc=$deps/ffmpeg/work/ffmpeg-8.1.2.tar.xz
    [ -f "$ffsrc" ] || FFMPEG_WORK=$deps/ffmpeg/work tools/ffmpeg/build.sh source
    # Written aside, then moved: an interrupted run leaves no half archive for the next kits.
    part=$ffmpeg_archive.$$
    if tar --version 2>/dev/null | grep -q GNU; then # the Linux kit image: GNU tar has no @archive input
        xz -dc "$ffsrc" | tar --delete --wildcards 'ffmpeg-8.1.2/tests' | xz > "$part"
    else
        tar -cJf "$part" --exclude 'ffmpeg-8.1.2/tests' "@$ffsrc"
    fi
    mv "$part" "$ffmpeg_archive"
}

# The platform-independent part of a kit.
assemble() { # <build dir> <kit dir> <platform>
    b=$1
    kit=$2
    mkdir -p "$kit/bin" "$kit/config" "$kit/share" "$kit/include" "$kit/res" "$kit/licenses"
    for g in $games; do
        mkdir -p "$kit/config/$g"
        [ ! -d "$(tools/game_dir.sh $g)/config" ] || cp $(tools/game_dir.sh $g)/config/* "$kit/config/$g/"
        [ ! -f "$(tools/game_dir.sh $g)/hooks.txt" ] || cp "$(tools/game_dir.sh $g)/hooks.txt" "$kit/config/$g/" # the names a Wii U link binds
        [ ! -f "$(tools/game_dir.sh $g)/languages.json" ] || cp "$(tools/game_dir.sh $g)/languages.json" "$kit/config/$g/" # --languages
        cp "$(tools/game_dir.sh $g)/game.txt" "$kit/config/$g/game.txt"
        # A KIT_LAYOUT_RECORD=1 kit ships none (kits_without_disc.md, step 5).
        [ $layout_record = ON ] || [ ! -f "private/editions/$g.txt" ] || cp "private/editions/$g.txt" "$kit/config/$g/fingerprints.txt"
    done
    cp thirdparty/XenonRecomp/XenonUtils/ppc_context.h thirdparty/XenosRecomp/XenosRecomp/shader_common.h "$kit/share/"
    cp runtime/indirect_call_guard.h runtime/gpu/shader_cache.h "$kit/include/"
    # The record's declaration, for the source Arkeyan-Builder writes at install. In share/, not include/: include/'s
    # content is part of every game object's freshness key, which this header does not concern.
    [ $layout_record = OFF ] || cp consoles/xbox360/guest_layout.h "$kit/share/"
    rsync -a --exclude .git thirdparty/XenonRecomp/thirdparty/simde/ "$kit/include/simde/"
    cp -R resources/launcher/fonts "$kit/res/fonts"
    cp THIRD_PARTY_NOTICES.md "$kit/res/"
    # The runtimes' objects, libraries and command templates (build_runtime).
    cp -R "$b/kit/." "$kit/"

    # Arkeyan-Builder now conveys FFmpeg too: keep its objects and full link recipe for replacing the LGPL libraries.
    python3 -I tools/arkeyan-builder/kit_relink.py --pack "$b/tools" "$kit"

    # Licences, and the corresponding source of what the kit ships under the LGPL: FFmpeg (LGPL-2.1-or-later, static
    # libraries the player links). XenonRecomp's source goes with our patch; it decodes with our own PowerPC decoder,
    # so binutils' disassembler (GPL), which nothing builds any more, is left out of the archive.
    cp LICENSE THIRD_PARTY_NOTICES.md "$kit/licenses/"
    cp tools/ffmpeg/build.sh "$kit/licenses/ffmpeg-build.sh"
    ffmpeg_source
    cp "$ffmpeg_archive" "$kit/licenses/"
    git -C thirdparty/XenonRecomp archive --format=tar.gz --prefix=XenonRecomp/ -o "$kit/licenses/XenonRecomp-source.tar.gz" HEAD \
        -- . ":(exclude)thirdparty/disasm/ppc-dis.c" ":(exclude)thirdparty/disasm/disasm.c" \
        ":(exclude)thirdparty/disasm/dis-asm.h" ":(exclude)thirdparty/disasm/ppc.h" ":(exclude)thirdparty/disasm/CMakeLists.txt"
    # libmspack is a submodule of XenonRecomp's: git archive leaves it out of the archive above, so it has its own (LGPL source).
    git -C thirdparty/XenonRecomp/thirdparty/libmspack archive --format=tar.gz --prefix=libmspack/ \
        -o "$kit/licenses/libmspack-source.tar.gz" HEAD
    cp patches/xenonrecomp.patch "$kit/licenses/XenonRecomp-arkeyan.patch"
    cp patches/xenonrecomp_gather_pipe.patch "$kit/licenses/XenonRecomp-arkeyan-gather-pipe.patch" # on top of the first
    cp patches/xenonrecomp_nan_sign.patch "$kit/licenses/XenonRecomp-arkeyan-nan-sign.patch"       # on top of the second
    cp patches/xenonrecomp_fctid.patch "$kit/licenses/XenonRecomp-arkeyan-fctid.patch"             # on top of the third
    cp patches/xenonrecomp_exp2_log2.patch "$kit/licenses/XenonRecomp-arkeyan-exp2-log2.patch"     # on top of the fourth
    cp patches/xenonrecomp_espresso.patch "$kit/licenses/XenonRecomp-arkeyan-espresso.patch"       # on top of the fifth

    # One licence file per component (resources/kit-licenses/COMPONENTS.md is the table). A missing source file stops
    # the build: a component must not be added to a kit without its licence.
    c=$kit/licenses/components
    mkdir -p "$c"
    cp resources/kit-licenses/COMPONENTS.md "$kit/licenses/"
    cp resources/kit-licenses/* "$c/"
    rm "$c/COMPONENTS.md"
    x=thirdparty/XenonRecomp/thirdparty
    y=thirdparty/XenosRecomp/thirdparty
    p=thirdparty/plume/contrib
    while read -r name file; do
        [ -f "$file" ] || { echo "error: no licence file $file for $name" >&2; exit 1; }
        cp "$file" "$c/$name"
    done <<LIST
SDL-zlib.txt thirdparty/SDL/LICENSE.txt
plume-MIT.txt thirdparty/plume/LICENSE
FidelityFX-SDK-MIT.txt thirdparty/FidelityFX-SDK/LICENSE.txt
metal-cpp-Apache-2.0.txt $p/metal-cpp/LICENSE.txt
D3D12MemoryAllocator-MIT.txt $p/D3D12MemoryAllocator/LICENSE.txt
VulkanMemoryAllocator-MIT.txt $p/VulkanMemoryAllocator/LICENSE.txt
volk-MIT.txt $p/volk/LICENSE.md
Vulkan-Headers-Apache-2.0.txt $p/Vulkan-Headers/LICENSE.md
imgui-MIT.txt thirdparty/imgui/LICENSE.txt
stb-MIT.txt thirdparty/stb/LICENSE
fmt-MIT.txt $x/fmt/LICENSE
xxHash-BSD-2-Clause.txt $x/xxHash/LICENSE
zstd-BSD-3-Clause.txt $y/zstd/LICENSE
simde-MIT.txt $x/simde/COPYING
tiny-AES-c-Unlicense.txt $x/tiny-AES-c/unlicense.txt
XenonRecomp-MIT.txt thirdparty/XenonRecomp/LICENSE.md
XenosRecomp-MIT.txt thirdparty/XenosRecomp/LICENSE.md
tomlplusplus-MIT.txt $x/tomlplusplus/LICENSE
smol-v.txt $y/smol-v/license.txt
libmspack-COPYING.LIB.txt $x/libmspack/libmspack/COPYING.LIB
OFL-Outfit.txt resources/launcher/fonts/OFL-Outfit.txt
OFL-Bungee.txt resources/launcher/fonts/OFL-Bungee.txt
LIST
    tar -xJOf "$kit/licenses/ffmpeg-8.1.2-without-tests.tar.xz" ffmpeg-8.1.2/COPYING.LGPLv2.1 > "$c/FFmpeg-COPYING.LGPLv2.1.txt"
    if [ "$3" = linux-x64 ]; then
        # The runtime of the kit's programs (libc++, libc++abi, libunwind and compiler-rt, linked statically by zig).
        cp /opt/zig/lib/libcxx/LICENSE.TXT "$c/llvm-libcxx-LICENSE.TXT"
    else
        cp "${LLVM_MINGW_ROOT:-$deps/toolchains/llvm-mingw-$LLVM_MINGW_VERSION-ucrt-macos-universal}/LICENSE.TXT" "$c/llvm-mingw-LICENSE.TXT"
    fi

    {
        echo "platform=$3"
        echo "version=$version"
        echo "build=$revision"
        echo "games=$(echo $games | tr ' ' ',')"
        # Format 2: public headers, their ABI ids below, and the record version Arkeyan-Builder writes
        # (consoles/xbox360/guest_layout.h, GuestLayoutVersion).
        [ $layout_record = OFF ] || echo "kit_format=2"
        [ $layout_record = OFF ] || echo "layout_record=$(sed -n 's/.*GuestLayoutVersion = \([0-9]*\);/\1/p' consoles/xbox360/guest_layout.h)"
        # The compiler that built the kit, as it names itself; zig= and llvm_mingw= are the one the player's build must use.
        if [ "$3" = windows-x64 ]; then cxx=$LLVM_MINGW_ROOT/bin/x86_64-w64-mingw32-clang++; else cxx=${CXX:-c++}; fi
        echo "compiler=$($cxx --version | head -1)"
        if [ "$3" != windows-x64 ]; then echo "zig=$zig_version"; fi
        if [ "$3" = windows-x64 ]; then echo "llvm_mingw=20260922"; fi
        for g in $games; do
            echo "game_version.$g=$(sed -n 's/^version=//p' $(tools/game_dir.sh $g)/game.txt)"
            [ -z "$(arm_target_for_game "$g")" ] || continue
            if [ $layout_record = OFF ]; then
                echo "ppc_config_sha256.$g=$(shasum -a 256 private/$g/ppc/ppc_config.h | cut -d' ' -f1)"
            else
                echo "abi.policy.$g=$(python3 -I tools/abi/headers.py ids "$(ppc_headers $g)" | sed -n 's/^policy=//p')"
            fi
        done
        if [ $layout_record = OFF ]; then
            echo "ppc_context_sha256=$(shasum -a 256 private/$first/ppc/ppc_context.h | cut -d' ' -f1)"
        else
            echo "abi.context=$(python3 -I tools/abi/headers.py ids "$(ppc_headers $first)" | sed -n 's/^context=//p')"
        fi
    } > "$kit/kit.txt"
    sed "s/@PLATFORM@/$3/" tools/arkeyan-builder/README.txt.in > "$kit/README.txt"
}

# Symbols and debug info out of what we built (not dxc, which is upstream's), so that a kit holds neither paths nor
# names of this machine; then the kit is scanned (tools/kit_scan.sh) and refused if it does.
strip_kit() { # <kit dir> <windows|macos|linux>
    if [ "$2" = linux ]; then
        for f in "$1/Arkeyan-Builder" "$1/bin/XenonRecomp" "$1/bin/XenosRecomp" "$1/bin/ArkeyanArmRecomp" "$1/bin/ArkeyanLatteRecomp"; do strip --strip-all "$f"; done
        find "$1/lib" -type f \( -name '*.a' -o -name '*.o' \) -exec strip --strip-debug {} +
    elif [ "$2" = windows ]; then
        strip=$LLVM_MINGW_ROOT/bin/llvm-strip
        for f in "$1/Arkeyan-Builder.exe" "$1/bin/XenonRecomp.exe" "$1/bin/XenosRecomp.exe" "$1/bin/ArkeyanArmRecomp.exe" "$1/bin/ArkeyanLatteRecomp.exe"; do "$strip" --strip-all "$f"; done
        find "$1/lib" -type f \( -name '*.a' -o -name '*.o' -o -name '*.obj' -o -name '*.res' \) -exec "$strip" --strip-debug {} +
    else
        for f in "$1/Arkeyan-Builder" "$1/bin/XenonRecomp" "$1/bin/XenosRecomp" "$1/bin/ArkeyanArmRecomp" "$1/bin/ArkeyanLatteRecomp"; do
            strip -x "$f"
            codesign --force --sign - "$f"
        done
        # Not the libraries: they hold no debug info, and strip clears the mark that keeps __objc_imageinfo, which the
        # player's linker then leaves out: the game would crash at its first Objective-C call.
    fi
}

finish() { # <kit dir> <windows|macos|linux>
    kit=$1
    strip_kit "$kit" "$2"
    # macOS metadata: a Windows or Linux player would see these files in the unzipped kit.
    find "$kit" \( -name '._*' -o -name '.DS_Store' \) -delete
    # Every file of the kit with its SHA-256, as shasum prints it (docs/release/launcher/kit_contract.md, "File list"): the
    # launcher checks the extracted kit against it, so a file an antivirus took is named instead of failing a build.
    (cd "$kit" && find . -type f ! -name files.sha256 | sed 's|^\./||' | LC_ALL=C sort | tr '\n' '\0' | xargs -0 shasum -a 256) > "$kit.sha256"
    mv "$kit.sha256" "$kit/files.sha256"
    tools/kit_scan.sh "$kit" || exit 1
    # The FidelityFX SDK is built with a two-byte wchar_t (runtime/gpu/fsr/ffx_port.h): outside Windows it must not call
    # the C++ library's wide strings, which are four-byte (the 0.9.4 candidate's frame generation faulted on them).
    if [ "$2" != windows ] && nm -C "$kit/lib/libArkeyanFfx.a" 2> /dev/null | grep -E ' U .*(basic_string<wchar_t|to_wstring)' | grep -q .; then
        echo "error: $kit/lib/libArkeyanFfx.a calls the C++ library's four-byte wide strings (runtime/gpu/fsr/ffx_port.h)" >&2
        exit 1
    fi
    # No game file or game-derived source may be in a kit.
    if find "$kit" \( -name '*.xex' -o -name '*.iso' -o -name 'ppc_recomp*' -o -name 'arm_recomp*' -o -name 'shader_cache.cpp' -o -name '*.lsa' \
        -o -name 'image.bin' \) | grep -q .; then
        echo "error: game data in $kit" >&2
        exit 1
    fi
    tools/kit_zip.sh "$kit"
    echo "$kit: $(du -sh "$kit" | cut -f1), $(basename "$kit").zip $(du -h "$kit.zip" | cut -f1)"
}

# The edition finder's fingerprints of each game's addresses.h (docs/tools/edition_finder.md): hashes of our own disc's
# functions, never their bytes, into private/editions/<game>.txt and then the kit. Needs the disc (SSA_ISO...,
# GIANTS_ISO, SWAPFORCE_ISO, TRAPTEAM_ISO, SUPERCHARGERS_ISO, IMAGINATORS_ISO) and the game's library (its function
# starts: private/libs/<game>/libArkeyanRecompLib.a); a game without them ships none, and the
# report of a disc of another code then lists no address.
# Only where the discs are (the Linux kit runs this script again in a container, with neither discs nor a host
# compiler): there the fingerprints made before, in private/editions/, go in the kit as they are.
# A KIT_LAYOUT_RECORD=1 kit ships no fingerprints: the block is skipped, the variables never read.
if [ $layout_record = OFF ] && [ -n "${SSA_ISO:-}${GIANTS_ISO:-}${SWAPFORCE_ISO:-}${TRAPTEAM_ISO:-}${SUPERCHARGERS_ISO:-}${IMAGINATORS_ISO:-}" ]; then
    # One build folder per system: the Linux kit runs this script again in a container, on the same private/.
    host=private/build-edition-host-$(uname -s)-$(uname -m)
    cmake -S . -B "$host" -G Ninja -DCMAKE_BUILD_TYPE=Release -DARKEYAN_TOOLS_ONLY=ON > "$host.log" 2>&1 &&
        nice ninja -C "$host" ArkeyanEditionPrints >> "$host.log" 2>&1 || { tail -20 "$host.log"; exit 1; }
    mkdir -p private/editions
    for g in $ppc_games; do
        ! grep -q '^platform=' "$(tools/game_dir.sh $g)/game.txt" || continue
        case $g in
            ssa) disc=${SSA_ISO:-} ;; giants) disc=${GIANTS_ISO:-} ;; swapforce) disc=${SWAPFORCE_ISO:-} ;;
            trapteam) disc=${TRAPTEAM_ISO:-} ;; superchargers) disc=${SUPERCHARGERS_ISO:-} ;; *) disc=${IMAGINATORS_ISO:-} ;;
        esac
        # Without the disc (the container has none) the fingerprints made before are kept.
        if [ -n "$disc" ] && [ -f "$disc" ] && [ -f "private/libs/$g/libArkeyanRecompLib.a" ]; then
            "$host/tools/arkeyan-builder/ArkeyanEditionPrints" "$disc" "private/libs/$g/libArkeyanRecompLib.a" \
                "$(tools/game_dir.sh $g)/addresses.h" "private/editions/$g.txt" || exit 1
        else
            [ -f "private/editions/$g.txt" ] ||
                echo "warning: no disc or private/libs/$g/libArkeyanRecompLib.a for $g: its kit has no edition fingerprints" >&2
        fi
    done
fi

for platform in $platforms; do
    case "$platform" in
    windows)
        LLVM_MINGW_ROOT=${LLVM_MINGW_ROOT:-$deps/toolchains/llvm-mingw-$LLVM_MINGW_VERSION-ucrt-macos-universal}
        [ -x "$LLVM_MINGW_ROOT/bin/x86_64-w64-mingw32-clang" ] ||
            { echo "error: no llvm-mingw at $LLVM_MINGW_ROOT (tools/build_windows.sh downloads it)" >&2; exit 1; }
        ffmpeg=${FFMPEG_WINDOWS:-$deps/ffmpeg/windows-x64}
        LLVM_MINGW_ROOT=$LLVM_MINGW_ROOT JOBS=$jobs FFMPEG_WORK=$deps/ffmpeg/work tools/ffmpeg/build.sh windows-x64 "$ffmpeg"
        b=build-kit-windows
        kit=$root/dist/skylanders-kit-windows-x64
        mkdir -p "$b"
        cross="-DCMAKE_TOOLCHAIN_FILE=$root/cmake/toolchains/x86_64-w64-mingw32-clang.cmake -DLLVM_MINGW_ROOT=$LLVM_MINGW_ROOT"
        # A case-sensitive file system (Linux): sources include <Windows.h> and <Shlwapi.h>, mingw names them in lower
        # case. The shim's headers forward to them (CPATH: clang searches it as -I). Never where the names are one file
        # (the Mac, a Windows folder mounted in a container): there the shim would include itself.
        [ -e "$LLVM_MINGW_ROOT/x86_64-w64-mingw32/include/Windows.h" ] ||
            export CPATH="$root/cmake/toolchains/mingw-case${CPATH:+:$CPATH}"
        # shellcheck disable=SC2086 # cross is several arguments
        build_runtimes "$b" $cross -DARKEYAN_FFMPEG_ROOT="$ffmpeg"
        # XenosRecomp's own details and manifest, as Arkeyan-Builder's: a bare program is what antivirus heuristics distrust.
        parts=$(printf '%s' "${version%%-*}" | awk -F. '{ printf "%d,%d,%d,0", $1, $2, $3 }')
        sed -e "s/@PARTS@/$parts/g" -e "s/@VERSION@/$version/g" tools/arkeyan-builder/xenosrecomp.rc.in > "$b/xenosrecomp.rc"
        "$LLVM_MINGW_ROOT/bin/x86_64-w64-mingw32-windres" -I runtime/platform/win32 "$b/xenosrecomp.rc" -O coff -o "$root/$b/xenosrecomp.res.o"
        # shellcheck disable=SC2086
        # Set and unset around the call: sh keeps an assignment made before a function call, and the macOS and Linux
        # builds that follow would link the Windows resource.
        xenos_link="-static -Wl,--no-insert-timestamp $root/$b/xenosrecomp.res.o"
        # -DCMAKE_CXX_FLAGS replaces the toolchain file's flags: the objects of the tools (and the ones shipped in relink/)
        # carry no build time only if the flag comes here too.
        tool_flags="-mno-incremental-linker-compatible"
        build_tools "$b" "-include $root/tools/arkeyan-builder/xenos_mingw.h" $cross -DARKEYAN_FFMPEG_ROOT="$ffmpeg" -DCMAKE_EXE_LINKER_FLAGS="-static -Wl,--no-insert-timestamp"
        unset xenos_link tool_flags
        rm -rf "$kit"
        mkdir -p "$kit"
        assemble "$b" "$kit" windows-x64
        cp "$b/tools/tools/arkeyan-builder/Arkeyan-Builder.exe" "$kit/"
        cp "$b/tools/tools/recompilers/armrecomp/ArkeyanArmRecomp.exe" "$b/tools/tools/wiiu/ArkeyanLatteRecomp.exe" "$b/tools/thirdparty/XenonRecomp/XenonRecomp/XenonRecomp.exe" "$b/xenos/XenosRecomp/XenosRecomp.exe" \
            thirdparty/XenosRecomp/thirdparty/dxc-bin/bin/x64/dxcompiler.dll \
            thirdparty/XenosRecomp/thirdparty/dxc-bin/bin/x64/dxil.dll "$kit/bin/"
        finish "$kit" windows
        ;;
    macos)
        [ "$(uname -s)" = Darwin ] && [ "$(uname -m)" = arm64 ] || { echo "error: the macOS kit is built on an arm64 Mac" >&2; exit 1; }
        b=build-kit-macos
        kit=$root/dist/skylanders-kit-macos-arm64
        mkdir -p "$b"
        # One FFmpeg for every game (built by tools/ffmpeg/build.sh, again only when its recipe changes).
        ffmpeg=${FFMPEG_MACOS:-$deps/ffmpeg/macos-arm64}
        JOBS=$jobs FFMPEG_WORK=$deps/ffmpeg/work tools/ffmpeg/build.sh host "$ffmpeg"
        # Xcode's clang builds the kit; the player's Arkeyan-Builder compiles and links the game with the zig it downloads,
        # which leaves out the call stubs newer clangs expect from the linker (tools/arkeyan-builder/kit_sdk_stubs.py).
        zig_version=$(sed -n 's/.*ZigVersion = "\(.*\)";/\1/p' tools/arkeyan-builder/main.cpp)
        [ -n "$zig_version" ] || { echo "error: no ZigVersion in tools/arkeyan-builder/main.cpp" >&2; exit 1; }
        build_runtimes "$b" -DARKEYAN_FFMPEG_ROOT="$ffmpeg" -DCMAKE_OBJC_FLAGS=-fno-objc-msgsend-selector-stubs \
            -DCMAKE_OBJCXX_FLAGS=-fno-objc-msgsend-selector-stubs
        python3 -I tools/arkeyan-builder/kit_sdk_stubs.py "$b/kit"
        # XenosRecomp finds libdxcompiler.dylib next to itself; no build rpath (into the checkout): its length would
        # move the program's code, and the kit would depend on where the checkout is.
        xenos_link="-Wl,-rpath,@executable_path"
        build_tools "$b" "" -DARKEYAN_FFMPEG_ROOT="$ffmpeg"
        unset xenos_link
        rm -rf "$kit"
        mkdir -p "$kit"
        assemble "$b" "$kit" macos-arm64
        # Each game's bundle template is in res/<game>/ (build_runtime); the icon is shared.
        for g in $games; do
            [ -f "$kit/res/$g/Info.plist" ] || { echo "error: no bundle template for $g: it could not be installed" >&2; exit 1; }
        done
        cp resources/macos/ArkeyanRuntime.icns "$kit/res/"
        cp "$b/tools/tools/arkeyan-builder/Arkeyan-Builder" "$kit/"
        cp "$b/tools/tools/recompilers/armrecomp/ArkeyanArmRecomp" "$b/tools/tools/wiiu/ArkeyanLatteRecomp" "$b/tools/thirdparty/XenonRecomp/XenonRecomp/XenonRecomp" "$b/xenos/XenosRecomp/XenosRecomp" \
            thirdparty/XenosRecomp/thirdparty/dxc-bin/lib/arm64/libdxcompiler.dylib "$kit/bin/"
        # No rpath may stay that names the build machine: only @-relative ones.
        for f in "$kit/Arkeyan-Builder" "$kit/bin/XenonRecomp" "$kit/bin/XenosRecomp" "$kit/bin/ArkeyanArmRecomp" "$kit/bin/ArkeyanLatteRecomp"; do
            otool -l "$f" | awk '/cmd LC_RPATH/ { r = 1; next } r && $1 == "path" { print $2; r = 0 }' | grep -v '^@' |
                while IFS= read -r rpath; do install_name_tool -delete_rpath "$rpath" "$f"; done
        done
        codesign --force --sign - "$kit/bin/XenosRecomp"
        finish "$kit" macos
        ;;
    linux)
        if [ "$(uname -s)" != Linux ]; then
            # From the Mac (or anywhere): the same script in the kit image, the checkout mounted at /src, nothing of it
            # copied into the image.
            # KIT_DEPS and KIT_SCAN_WORDS mounted when they are outside the checkout, KIT_DEPS at its own path (the
            # FFmpeg relink objects keep it: docs/release/launcher/kits_without_disc.md, step 6).
            # A git worktree names the main checkout's .git by its full path and its submodules by relative paths: the
            # checkout and that .git are then mounted at their own paths instead of /src.
            src=/src
            set --
            common=$(cd "$(git rev-parse --git-common-dir)" && pwd)
            case $common in "$root"/*) ;; *) src=$root; set -- -v "$common:$common" ;; esac
            case $deps in
                "$root"/*) inner_deps=$src/${deps#"$root"/} ;;
                *) inner_deps=$deps; set -- "$@" -v "$deps:$deps" ;;
            esac
            if [ -n "${KIT_SCAN_WORDS:-}" ]; then set -- "$@" -v "$KIT_SCAN_WORDS:/kit_scan_words.txt:ro" -e KIT_SCAN_WORDS=/kit_scan_words.txt; fi
            if [ -n "$launch" ]; then
                case $CCACHE_DIR in
                    "$root"/*) inner_cache=$src/${CCACHE_DIR#"$root"/} ;;
                    *) inner_cache=$CCACHE_DIR; set -- "$@" -v "$CCACHE_DIR:$CCACHE_DIR" ;;
                esac
                set -- "$@" -e KIT_CCACHE=1 -e KIT_CCACHE_DIR="$inner_cache" -e CCACHE_MAXSIZE="$CCACHE_MAXSIZE"
            fi
            # The image of the Docker host's own architecture: on an Apple Silicon Mac, arm64 compiles natively, about four
            # times as fast as an emulated amd64 image, for the same kit.
            arch=$(docker version -f '{{.Server.Arch}}')
            case $arch in amd64 | arm64) ;; *) echo "error: no Linux kit image for a $arch Docker host" >&2; exit 1 ;; esac
            image=arkeyan-kit-linux-$arch
            docker build -q --platform "linux/$arch" -t "$image" -f tools/linux/kit.Dockerfile tools/linux > /dev/null
            # --init: the docker client passes on a SIGTERM, and a shell as PID 1 would ignore it.
            docker run --rm --init --platform "linux/$arch" --user "$(id -u):$(id -g)" -v "$root:$src" -w "$src" "$@" -e JOBS="$jobs" -e KIT_GAMES="$games" \
                -e KIT_LAYOUT_RECORD="${KIT_LAYOUT_RECORD:-0}" -e KIT_HEADERS_FROM_PRIVATE="${KIT_HEADERS_FROM_PRIVATE:-0}" \
                -e KIT_PREPARED="${KIT_PREPARED:-0}" -e KIT_VERSION="$version" \
                -e KIT_DEPS="$inner_deps" -e KIT_SCAN_USER="$(id -un)" "$image" tools/make_kit.sh linux
            continue
        fi
        case $(uname -m) in x86_64 | aarch64) [ -x /opt/zig/zig ] ;; *) false ;; esac ||
            { echo "error: the Linux kit is built in its image (tools/linux/kit.Dockerfile)" >&2; exit 1; }
        zig_version=$(/opt/zig/zig version)
        ffmpeg=${FFMPEG_LINUX:-$deps/ffmpeg/linux-x64}
        JOBS=$jobs FFMPEG_WORK=$deps/ffmpeg/work tools/ffmpeg/build.sh linux-x64 "$ffmpeg"
        b=build-kit-linux
        kit=$root/dist/skylanders-kit-linux-x64
        # The compile and link commands the kit's templates are made from start with "zig c++ -target ...", which
        # Arkeyan-Builder runs with the zig it downloads. SDL's configure finds the X11, Wayland and audio headers after zig's
        # own libc headers (-idirafter: never the image's glibc).
        export CC="/opt/zig/zig cc -target x86_64-linux-gnu.2.34" CXX="/opt/zig/zig c++ -target x86_64-linux-gnu.2.34"
        export ASM="$CC"
        # zig's clang targets the baseline x86-64 (SSE2) when given a -target: simde then emulates every SSSE3/SSE4.1
        # operation the translated VMX code uses (pshufb for each vector load and store) in scalar loops. x86-64-v2
        # (SSSE3, SSE4.1/4.2, POPCNT: every x86-64 CPU since 2009) is the kit's Linux baseline; the flags reach the
        # player's game code through the compile templates (docs/release/launcher/kit_contract.md). zig's spelling:
        # -march=x86-64-v2 reads as the CPU "x86".
        # zig's clang also writes debug info at -O2 (zig c++ -###): -g0, or the player's compile takes 10-27 % longer and
        # its objects are 3-6x larger (docs/tools/arkeyan-builder.md, "Compile memory").
        march="-mcpu=x86_64_v2 -g0"
        # The target is x86-64 on any build machine: zstd's assembly and the libdxcompiler.so XenosRecomp links follow
        # CMAKE_SYSTEM_PROCESSOR, the build machine's unless CMAKE_SYSTEM_NAME is set. Not a cross build all the same:
        # the x86-64 programs run here (emulated on arm64), as the try_run probes and the build steps expect.
        target="-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=x86_64 -DCMAKE_CROSSCOMPILING=OFF"
        # CMAKE_LIBRARY_PATH: with zig as the compiler, find_library does not search the image's multiarch folder, so
        # SDL's configure found no libX11 and built without its X11 driver: the Steam Deck's Game Mode (X11 only, under
        # gamescope) then had sound and no picture (#22). SDL opens these libraries at run time; nothing links them.
        # shellcheck disable=SC2086 # target is several arguments
        build_runtimes "$b" $target -DCMAKE_C_FLAGS="$march -idirafter /usr/include" -DCMAKE_CXX_FLAGS="$march -idirafter /usr/include" \
            -DCMAKE_LIBRARY_PATH=/usr/lib/x86_64-linux-gnu \
            -DARKEYAN_FFMPEG_ROOT="$ffmpeg"
        # XenosRecomp finds libdxcompiler.so next to itself (quoted: ninja runs the link through sh); its fmt needs <cstdlib> with zig's libc++ too.
        # shellcheck disable=SC2086
        build_tools "$b" "-include cstdlib" $target -DARKEYAN_FFMPEG_ROOT="$ffmpeg" -DCMAKE_SKIP_BUILD_RPATH=ON -DCMAKE_EXE_LINKER_FLAGS="-Wl,-rpath,'\$ORIGIN'"
        rm -rf "$kit"
        mkdir -p "$kit"
        assemble "$b" "$kit" linux-x64
        cp "$b/tools/tools/arkeyan-builder/Arkeyan-Builder" "$kit/"
        cp "$b/tools/tools/recompilers/armrecomp/ArkeyanArmRecomp" "$b/tools/tools/wiiu/ArkeyanLatteRecomp" "$b/tools/thirdparty/XenonRecomp/XenonRecomp/XenonRecomp" "$b/xenos/XenosRecomp/XenosRecomp" \
            thirdparty/XenosRecomp/thirdparty/dxc-bin/lib/x64/libdxcompiler.so "$kit/bin/"
        finish "$kit" linux
        ;;
    prepare)
        # The submodule patches (each configure applies them otherwise), the FFmpeg source and its archive for the kits;
        # the headers are above.
        cmake -P cmake/patches.cmake
        FFMPEG_WORK=$deps/ffmpeg/work tools/ffmpeg/build.sh source
        ffmpeg_source
        ;;
    *)
        echo "usage: $0 [windows] [macos] [linux] [prepare]" >&2
        exit 1
        ;;
    esac
done
