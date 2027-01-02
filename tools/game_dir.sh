#!/bin/sh
# The folder of a game id (ssa, giants_3ds...): games/<repository>/<id>, one repository for a game's editions.
root=$(cd "$(dirname "$0")/.." && pwd)
for folder in "$root"/games/*/"${1:?usage: game_dir.sh <game id>}"; do printf '%s\n' "$folder"; done
