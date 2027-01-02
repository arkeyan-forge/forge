#!/bin/sh
# Links each game's runtime from an Android kit as the device does (commands/<game>/link.args into libgame.so, a shared
# library), without the game code: its symbols are left undefined. A kit that fails here fails on every device (#457).
# In the image of tools/android/Dockerfile:
#
#   tools/android/link_check.sh <unpacked kit folder> <work folder> <game>...
set -eu

kit=$1
work=$2
shift 2
ndk_bin=$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
mkdir -p "$work"
for g in "$@"; do
    args=$kit/commands/$g/link.args
    [ -f "$args" ] || { echo "error: no $args" >&2; exit 1; }
    # One argument per line; ${OBJECTS} (the game code) left out.
    sed -e "s|\${CXX}|$ndk_bin/clang|" -e "s|\${LD}|$ndk_bin/ld.lld|" -e "s|\${KIT}|$kit|g" \
        -e "s|\${OUT}|$work/libgame-$g.so|" -e '/^\${OBJECTS}$/d' "$args" | tr '\n' '\0' |
        xargs -0 sh -c '"$0" "$@" -Wl,-z,undefs' > "$work/link-$g.log" 2>&1 ||
        { echo "error: the $g runtime does not link as libgame.so:" >&2; grep -m 5 'error' "$work/link-$g.log" >&2; exit 1; }
    echo "link check: $g"
done
