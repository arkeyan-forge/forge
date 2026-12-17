#!/bin/sh
# Fetch a public llvm-mingw archive, verify it before extraction, and print its installation directory.
# Both host archives are pinned in tools/pins.env; LLVM_MINGW_SHA256 can override the digest for an explicit local check.
# The Linux pin was verified against the release asset's GitHub SHA-256 digest.
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
. "$root/tools/pins.env"
version=$LLVM_MINGW_VERSION
case $(uname -s) in
    Darwin) default_archive=llvm-mingw-$version-ucrt-macos-universal.tar.xz ;;
    Linux) default_archive=llvm-mingw-$version-ucrt-ubuntu-22.04-x86_64.tar.xz ;;
    *) echo "error: unsupported llvm-mingw host" >&2; exit 1 ;;
esac
archive=${LLVM_MINGW_ARCHIVE:-$default_archive}
case "$archive" in
    llvm-mingw-$version-ucrt-macos-universal.tar.xz)
        checksum=${LLVM_MINGW_SHA256:-$LLVM_MINGW_SHA256_MACOS}
        ;;
    llvm-mingw-$version-ucrt-ubuntu-22.04-x86_64.tar.xz)
        checksum=${LLVM_MINGW_SHA256:-$LLVM_MINGW_SHA256_LINUX}
        ;;
    *) echo "error: unsupported llvm-mingw release asset" >&2; exit 1 ;;
esac
printf '%s\n' "$checksum" | LC_ALL=C grep -Eq '^[0-9a-f]{64}$' ||
    { echo "error: LLVM_MINGW_SHA256 must be a lowercase SHA-256 digest" >&2; exit 1; }

deps=${KIT_DEPS:-$root/private}
downloads=$deps/toolchains/download
mkdir -p "$downloads"
if [ ! -f "$downloads/$archive" ]; then
    curl --proto '=https' --tlsv1.2 -fL --retry 3 -o "$downloads/$archive.part" \
        "https://github.com/mstorsjo/llvm-mingw/releases/download/$version/$archive"
    mv "$downloads/$archive.part" "$downloads/$archive"
fi
printf '%s  %s\n' "$checksum" "$downloads/$archive" | shasum -a 256 -c - >&2
installation=$deps/toolchains/${archive%.tar.xz}
# A whole extraction ends with the archive's digest in the installation: a second build sharing KIT_DEPS never extracts
# over the toolchain a running one uses, and an extraction cut short (no digest) is done again, beside it, then moved.
if [ "$(cat "$installation/.archive-sha256" 2>/dev/null)" != "$checksum" ]; then
    staging=$deps/toolchains/.extract-$$
    rm -rf "${staging:?}"
    mkdir -p "$staging"
    tar -xJf "$downloads/$archive" -C "$staging"
    printf '%s\n' "$checksum" > "$staging/${archive%.tar.xz}/.archive-sha256"
    rm -rf "${installation:?}"
    mv "$staging/${archive%.tar.xz}" "$installation"
    rm -rf "${staging:?}"
fi
[ -x "$installation/bin/x86_64-w64-mingw32-clang" ] && [ -f "$installation/LICENSE.TXT" ] ||
    { echo "error: llvm-mingw archive is missing the compiler or license" >&2; exit 1; }
printf '%s\n' "$installation"
