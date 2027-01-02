#!/bin/sh
# Zips a kit folder the same way on every machine (docs/release/launcher/kit_contract.md, "Reproducible"): every file and
# folder dated at the commit's time, entries in byte order, no extra fields. The zip lands beside the folder.
# Usage, from the checkout: tools/kit_zip.sh <kit dir>
set -eu
[ $# -eq 1 ] && [ -d "$1" ] || { echo "usage: $0 <kit dir>" >&2; exit 2; }
# touch -t and zip's DOS dates are local times: UTC on every machine.
export TZ=UTC0
stamp=$(git log -1 --format=%cd --date=format-local:%Y%m%d%H%M.%S)
cd "$(dirname "$1")"
name=$(basename "$1")
rm -f "$name.zip"
find "$name" -exec touch -t "$stamp" {} +
find "$name" | LC_ALL=C sort | COPYFILE_DISABLE=1 zip -qX -@ "$name.zip"
