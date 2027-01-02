#!/bin/sh
# Builds the minimal FFmpeg the runtime uses to decode XMA audio (apu/xma_decoder_ffmpeg.cpp): static libavcodec with
# only the WMA Pro decoder and the MPEG Layer II one (Arkeyan-Builder's --menu-music), and libavutil. FFmpeg is LGPL-2.1-or-later; no GPL or non-free part is enabled. Threads
# and everything else stay off: the runtime decodes one frame at a time on the thread that kicks the XMA context.
#
#   tools/ffmpeg/build.sh <target> [install prefix]
#
#   host         the build machine (macOS, Linux)
#   windows-x64  Windows 10+ desktop, with llvm-mingw
#   uwp-x64      Xbox One / Series X|S in Dev Mode (UWP AppContainer), with llvm-mingw: WINAPI_FAMILY_APP, no
#                instruction above -march=btver2 in compiled code (FFmpeg's SIMD is chosen at run time)
#   linux-x64    the Linux player kit, in its image (tools/linux/kit.Dockerfile): zig cc for glibc 2.34 (zig-cc)
#   android-arm64  the Android kit, in its image (tools/android/Dockerfile): the NDK's clang (ANDROID_NDK), API 28
#   source       only download, check and unpack the source (tools/make_kit.sh prepare: once for every kit)
#
# The default prefix is private/ffmpeg/<target>; configure the game with -DARKEYAN_FFMPEG_ROOT=<prefix>. Tested with
# Apple clang on macOS arm64 and llvm-mingw 20260922 (the Windows build decodes under Wine, the UWP one passes
# tools/xbox/check_uwp_imports.sh).
# llvm-mingw comes from LLVM_MINGW_ROOT, else private/xbox/toolchain/llvm-mingw. nasm builds the x86 SIMD code
# when it is on PATH (Homebrew: brew install nasm), otherwise plain C is used.
set -eu

VERSION=8.1.2
SHA256=464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c
URL="https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TARGET=${1:?usage: build.sh host|windows-x64|uwp-x64|linux-x64|android-arm64|source [prefix]}
PREFIX=${2:-$ROOT/private/ffmpeg/$TARGET}
WORK=${FFMPEG_WORK:-$ROOT/private/ffmpeg/work} # make_kit.sh: $KIT_DEPS/ffmpeg/work
JOBS=${JOBS:-4}

# A prefix and an unpacked source keep a copy of the recipe they were made by (this file and arkeyan_trig.h): made by
# another recipe, or before the copy was kept, they are made again, so that no kit ships an FFmpeg an older recipe built
# (a Mac and a PC that decode differently break an online session).
same_recipe() {
    cmp -s "$ROOT/tools/ffmpeg/build.sh" "$1/build.sh" && cmp -s "$ROOT/tools/ffmpeg/arkeyan_trig.h" "$1/arkeyan_trig.h"
}
keep_recipe() { mkdir -p "$1" && cp "$ROOT/tools/ffmpeg/build.sh" "$ROOT/tools/ffmpeg/arkeyan_trig.h" "$1/"; }
if [ "$TARGET" != source ] && [ -f "$PREFIX/lib/libavcodec.a" ] && [ -f "$PREFIX/lib/libavutil.a" ] &&
    same_recipe "$PREFIX/share/ffmpeg-recipe"; then
    echo "FFmpeg $VERSION ($TARGET) in $PREFIX is up to date"
    exit 0
fi

mkdir -p "$WORK"
ARCHIVE=$WORK/ffmpeg-$VERSION.tar.xz
if [ ! -f "$ARCHIVE" ]; then
    curl -fL --retry 3 -o "$ARCHIVE.part" "$URL"
    mv "$ARCHIVE.part" "$ARCHIVE"
fi
ACTUAL=$(shasum -a 256 "$ARCHIVE" | cut -d' ' -f1)
if [ "$ACTUAL" != "$SHA256" ]; then
    echo "error: $ARCHIVE has SHA-256 $ACTUAL, expected $SHA256" >&2
    exit 1
fi

SOURCE=$WORK/ffmpeg-$VERSION
if ! same_recipe "$SOURCE/.arkeyan-recipe"; then
    rm -rf "${SOURCE:?}"
    tar -xf "$ARCHIVE" -C "$WORK"
fi
# An online session between two systems needs the same decoded samples on both: the files that compute FFmpeg's
# start-up tables take sine and cosine from arkeyan_trig.h, not from the C library (whose results differ in the last bit
# between macOS, glibc and Windows). Done once per unpacked source; the tables come out as the macOS library made them.
cp "$ROOT/tools/ffmpeg/arkeyan_trig.h" "$SOURCE/libavutil/arkeyan_trig.h"
for file in libavutil/tx_template.c libavcodec/wmaprodec.c libavcodec/sinewin_tablegen.h; do
    if ! grep -q 'arkeyan_trig.h' "$SOURCE/$file"; then
        { echo '#include "libavutil/arkeyan_trig.h"'; cat "$SOURCE/$file"; } > "$SOURCE/$file.new"
        mv "$SOURCE/$file.new" "$SOURCE/$file"
    fi
done
keep_recipe "$SOURCE/.arkeyan-recipe"
[ "$TARGET" != source ] || exit 0
mkdir -p "$PREFIX"
PREFIX=$(cd "$PREFIX" && pwd)
BUILD=$WORK/build-$TARGET-$(uname -s)-$(uname -m) # "host" differs between macOS and a Linux container
# The Linux kit's relink objects keep this folder's name in their debug info: the same on an amd64 or arm64 image.
[ "$TARGET" != linux-x64 ] || BUILD=$WORK/build-linux-x64-Linux-x86_64
rm -rf "$BUILD"
mkdir -p "$BUILD"

set -- \
    --prefix="$PREFIX" \
    --enable-static --disable-shared \
    --disable-programs --disable-doc \
    --disable-avdevice --disable-avformat --disable-avfilter --disable-swresample --disable-swscale \
    --disable-network --disable-autodetect --disable-everything \
    --enable-decoder=wmapro,mp2float,mp3float \
    --disable-pthreads --disable-w32threads --disable-os2threads \
    --disable-debug

# The decoder's float code computed the same way on every compiler: no fused multiply-add (arm64 compilers fuse a*b+c by
# default, x86-64 ones without FMA cannot), so a Mac and a Windows PC decode the same samples.
set -- "$@" --extra-cflags=-ffp-contract=off

if command -v nasm > /dev/null; then
    set -- "$@" --x86asmexe=nasm
else
    set -- "$@" --disable-x86asm
fi

case "$TARGET" in
host)
    set -- "$@" --cc="${CC:-cc}" # configure's default is gcc, which the Linux build image does not have
    ;;
linux-x64)
    # configure takes the architecture from uname -m: the kit image may run on arm64.
    set -- "$@" --cc=zig-cc --arch=x86_64
    ;;
windows-x64 | uwp-x64)
    MINGW=${LLVM_MINGW_ROOT:-$ROOT/private/xbox/toolchain/llvm-mingw}
    if [ ! -x "$MINGW/bin/llvm-ar" ]; then
        echo "error: no llvm-mingw in $MINGW (set LLVM_MINGW_ROOT)" >&2
        exit 1
    fi
    TRIPLE=x86_64-w64-mingw32
    CFLAGS=
    if [ "$TARGET" = uwp-x64 ]; then
        TRIPLE=x86_64-w64-mingw32uwp # the wrapper defines WINAPI_FAMILY_APP and links the UWP umbrella libraries
        CFLAGS=-march=btver2
    fi
    # A cross-compile's host compiler defaults to gcc, which the Linux kit image lacks (zig's clang only).
    command -v gcc > /dev/null || set -- "$@" --host-cc=zig-cc
    set -- "$@" \
        --enable-cross-compile --target-os=mingw32 --arch=x86_64 \
        --cc="$TRIPLE-clang" --cxx="$TRIPLE-clang++" \
        --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm \
        --strip=llvm-strip --extra-cflags="$CFLAGS"
    PATH=$MINGW/bin:$PATH # by name, so that the configure line (kept in the library) holds no path of this machine
    ;;
android-arm64)
    NDK_BIN=${ANDROID_NDK:-}/toolchains/llvm/prebuilt/linux-x86_64/bin
    if [ ! -x "$NDK_BIN/clang" ]; then
        echo "error: no NDK clang in $NDK_BIN (set ANDROID_NDK)" >&2
        exit 1
    fi
    # PIC: the libraries go into libmain.so and libarkeyan-builder.so.
    set -- "$@" \
        --enable-cross-compile --target-os=android --arch=aarch64 --enable-pic \
        --cc=aarch64-linux-android28-clang --cxx=aarch64-linux-android28-clang++ \
        --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip
    PATH=$NDK_BIN:$PATH # by name, as for llvm-mingw
    ;;
*)
    echo "error: unknown target $TARGET" >&2
    exit 1
    ;;
esac

cd "$BUILD"
"$SOURCE/configure" "$@" > configure.log 2>&1 || { tail -30 configure.log; exit 1; }
# The library keeps its configure line, and every object the build directory's path: neither may name this machine.
sed "s|$PREFIX|.|g; s|$ROOT|.|g" config.h > config.h.new && mv config.h.new config.h
# zig's glibc stubs still export sysctl, which glibc 2.32 removed with <sys/sysctl.h>: configure's link test finds it.
[ "$TARGET" = linux-x64 ] && sed -i 's/#define HAVE_SYSCTL 1/#define HAVE_SYSCTL 0/' config.h
echo "CFLAGS += -ffile-prefix-map=$ROOT=. -ffile-prefix-map=$WORK=." >> ffbuild/config.mak
make -j"$JOBS" > make.log 2>&1 || { tail -30 make.log; exit 1; }
make install > install.log 2>&1

# Provenance for the configure-time licence check (cmake/ffmpeg.cmake), and for whoever audits a distribution.
mkdir -p "$PREFIX/share"
{
    echo "version=$VERSION"
    echo "target=$TARGET"
    echo "license=LGPL-2.1-or-later"
    echo "configure=$*"
} > "$PREFIX/share/ssa-ffmpeg.txt"
keep_recipe "$PREFIX/share/ffmpeg-recipe"

echo "FFmpeg $VERSION ($TARGET) installed in $PREFIX"
