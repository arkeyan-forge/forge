#!/bin/sh
# Compares two kit zips of one commit (docs/release/launcher/kit_contract.md, "Reproducible"): exit 0 when they are the
# same bytes, else 1 with every difference named: the zip entries (order, modes, sizes, dates) and files.sha256.
# Usage: tools/kit_repro.sh <kitA.zip> <kitB.zip>
set -eu
[ $# -eq 2 ] || { echo "usage: $0 <kitA.zip> <kitB.zip>" >&2; exit 2; }
a=$(shasum -a 256 < "$1" | cut -d' ' -f1)
b=$(shasum -a 256 < "$2" | cut -d' ' -f1)
if [ "$a" = "$b" ]; then
    echo "same zip: $a"
    exit 0
fi
echo "zips differ: $a $b"
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
# shortcut: no list of allowed differences (macOS signatures, if any): add one when a real pair of kits needs it.
for n in 1 2; do
    eval "z=\$$n"
    unzip -Z -T "$z" | sed 1d > "$tmp/entries$n"
    unzip -p "$z" '*/files.sha256' > "$tmp/files$n" || echo "(no files.sha256)" > "$tmp/files$n"
done
echo "--- zip entries"
diff "$tmp/entries1" "$tmp/entries2" || true
echo "--- files.sha256"
diff "$tmp/files1" "$tmp/files2" || true
exit 1
