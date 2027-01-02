#!/usr/bin/env bash
# Copies the figure and collection library (runtime/host/figures, runtime/host/collection), the disc picture readers
# (runtime/host/art, docs/runtime/host/game_art.md), the environment-variable helper (common/host/env.h), the catalogue, the embed and join CMake scripts and the games' art
# manifests (games/*/<id>/art.json) into an Arkeyan Launcher checkout (docs/release/launcher/README.md), or with --check only
# lists the files that differ. The copies in this repo are the reference: they have the tests.
#   tools/sync_launcher.sh [--check] <launcher dir>
set -euo pipefail
check=0
[[ "${1:-}" == "--check" ]] && { check=1; shift; }
[[ $# -eq 1 && -d "$1/src" ]] || { echo "usage: $0 [--check] <launcher dir>" >&2; exit 2; }
here="$(cd "$(dirname "$0")/.." && pwd)"
target="$1"

pairs=()
for f in figure_catalog figure_crypto figure_data figure_tag; do
    pairs+=("runtime/host/figures/$f.h:src/shared/figures/$f.h" "runtime/host/figures/$f.cpp:src/shared/figures/$f.cpp")
done
for f in json catalogue collection icons datadir save_backup game_data file_list portable_pack upgrades search progress achievements; do
    pairs+=("runtime/host/collection/$f.h:src/shared/collection/$f.h" "runtime/host/collection/$f.cpp:src/shared/collection/$f.cpp")
done
for f in xenos_texture etc1 alchemy_archive lux_images game_art game_text disc_languages pkz stfs unity_assets; do
    pairs+=("runtime/host/art/$f.h:src/shared/art/$f.h" "runtime/host/art/$f.cpp:src/shared/art/$f.cpp")
done
pairs+=("common/host/art/ctr_disc.h:src/shared/art/ctr_disc.h")
pairs+=("common/host/dir_list.h:src/shared/dir_list.h" "common/host/env.h:src/shared/env.h")
pairs+=("common/host/pad_key.h:src/shared/pad_key.h" "common/host/cheats.h:src/shared/cheats.h")
# The Wii disc readers (Racing's disc check and logo), and the 3DS one (the 3DS games' pictures).
for f in disc/rvz disc/sha1 disc/wii_disc wii/gx_texture disc/ctr; do
    pairs+=("runtime/$f.h:src/shared/$f.h" "runtime/$f.cpp:src/shared/$f.cpp")
done
for f in log_text log_verdict toybox_link toybox_socket; do
    pairs+=("runtime/host/$f.h:src/shared/$f.h" "runtime/host/$f.cpp:src/shared/$f.cpp")
done
pairs+=("common/host/runtime_names.h:src/shared/runtime_names.h")
pairs+=("common/resources/collection/catalogue.json:common/resources/collection/catalogue.json" "common/cmake/embed_file.cmake:common/cmake/embed_file.cmake")
# Each game's art manifest (where its pictures are on the disc), joined and built in by common/cmake/join_json.cmake.
pairs+=("common/cmake/join_json.cmake:common/cmake/join_json.cmake")
for manifest in "$here"/games/*/*/art.json; do
    id=$(basename "$(dirname "$manifest")")
    pairs+=("${manifest#"$here"/}:resources/games/$id/art.json")
done

status=0
for pair in "${pairs[@]}"; do
    from="$here/${pair%%:*}" to="$target/${pair#*:}"
    if cmp -s "$from" "$to"; then
        continue
    fi
    if [[ $check -eq 1 ]]; then
        echo "differs: ${pair#*:}"
        status=1
    else
        mkdir -p "$(dirname "$to")"
        cp "$from" "$to"
        echo "copied: ${pair#*:}"
    fi
done
exit $status
