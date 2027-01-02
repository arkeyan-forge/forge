#!/bin/bash
# The second controller starts the game: only Player 2's pad presses, from the title on, and Player 2 has no profile
# from the launcher. The game asks its player to sign in (XamShowSigninUI); the runtime signs that pad in with Player
# 2's default profile and tells the game, which must then go on to its saves. Before, the game waited forever on its
# "sign in to save" message (launcher issue #292). Isolated like every run (docs/getting-started/testing.md).
#
#   tools/regress/signin_pad2.sh <game id> <disc image> [seconds, default 150]
#   EXE=<game executable>      default build/ArkeyanRuntime/Skylanders Spyro's Adventure for SSA, else
#                              build-<game id>/ArkeyanRuntime/Skylanders <name> (build-giants/.../Skylanders Giants, ...)
#   SAVE=<folder>              starts with a copy of these saves (made by Player 1); the game must open one of them
#
# Everything is under private/regress/signin-pad2-<game>/ (shots every 10 s of frames: shot_N.ppm). Exit code 0: PASS.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
game=${1:-}; iso=${2:-}; seconds=${3:-150}
[ -f "$("$root/tools/game_dir.sh" $game)/game.txt" ] && [ -f "$iso" ] || { echo "usage: $0 <game id> <disc image> [seconds]" >&2; exit 2; }
# The presses: A on the second pad every 2 s from the title (Start too in SSA, whose title wants it; Y too in
# Imaginators, whose licence wants it). The portal: Eruptor, or in SuperChargers its lobby test's Skylander and vehicle.
place=new:9
case $game in
    ssa) dir=build; name="Skylanders Spyro's Adventure"; first=8; keys="start a" ;;
    giants) dir=build-giants; name="Skylanders Giants"; first=10; keys="a" ;;
    swapforce) dir=build-swapforce; name="Skylanders Swap Force"; first=14; keys="a" ;;
    trapteam) dir=build-trapteam; name="Skylanders Trap Team"; first=10; keys="a" ;;
    superchargers) dir=build-superchargers; name="Skylanders SuperChargers"; first=12; keys="a"; place=new:3400,new:3227 ;;
    imaginators) dir=build-imaginators; name="Skylanders Imaginators"; first=12; keys="a a y" ;;
    *) echo "no recipe for $game" >&2; exit 2 ;;
esac
exe="${EXE:-$root/$dir/ArkeyanRuntime/$name}"
[ -x "$exe" ] || { echo "no game executable: $exe" >&2; exit 2; }
r=$root/private/regress/signin-pad2-$game
rm -rf "${r:?}"; mkdir -p "$r/collection" "$r/save"
[ -n "${SAVE:-}" ] && cp -R "$SAVE"/. "$r/save/"
press=$(awk -v first="$first" -v last=$((seconds - 20)) -v keys="$keys" 'BEGIN {
    n = split(keys, k, " "); out = ""
    for (t = first; t <= last; t += 2) out = out (out == "" ? "" : ",") k[(t / 2) % n + 1] ":" t
    print out }')

env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_OUTPUT_FILE=/dev/null \
    ARKEYAN_SETTINGS="$r/none.ini" ARKEYAN_LAUNCHER_INI="$r/none.ini" ARKEYAN_COLLECTION="$r/collection" ARKEYAN_SAVE_DIR="$r/save" \
    ARKEYAN_DATA="$r/data" ARKEYAN_LOG="$r/game.log" ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 \
    ARKEYAN_SKIP_MOVIES=1 ARKEYAN_PORTAL=emulated ARKEYAN_PORTAL_PLACE="$place" ARKEYAN_PRESS2="$press" \
    ARKEYAN_GPU_SNAPSHOT="$r/shot" ARKEYAN_GPU_SNAPSHOT_FROM=0 ARKEYAN_GPU_SNAPSHOT_EVERY=300 \
    nice "$exe" "$iso" > "$r/run.log" 2>&1 3>&- &
pid=$!
(sleep "$seconds"; kill $pid 2>/dev/null; sleep 3; kill -9 $pid 2>/dev/null) 3>&- &
timer=$!
wait $pid 2>/dev/null
kill $timer 2>/dev/null

log=$r/game.log
[ -s "$log" ] || { echo "FAIL: no game log at $log"; exit 1; }
# Line numbers of the first sign-in, and of the first save device or save access after it.
asked=$(LC_ALL=C grep -an -m1 '^\[profile\] sign-in UI' "$log" | cut -d: -f1)
signed=$(LC_ALL=C grep -an -m1 '^\[profile\] user 1 signed in' "$log" | cut -d: -f1)
saves=$(LC_ALL=C awk -v from="${signed:-999999999}" 'NR > from && /^\[content\] (device selector \(user 1|create save|enumerate|creator)/ { print NR; exit }' "$log")
echo "$game: sign-in UI at line ${asked:-none}, Player 2 signed in at ${signed:-none}, saves at ${saves:-none}"
LC_ALL=C grep -a '^\[profile\]\|^\[content\]\|^\[stub\] XamShowSigninUI' "$log" | head -12
if LC_ALL=C grep -aq '^\[stub\] XamShowSigninUI' "$log"; then
    echo "FAIL: XamShowSigninUI is still a stub"; exit 1
fi
[ -n "$asked" ] || { echo "FAIL: the game never asked to sign in (did the second pad press on its title?)"; exit 1; }
[ -n "$signed" ] || { echo "FAIL: nobody signed in"; exit 1; }
[ -n "$saves" ] || { echo "FAIL: the game did not go on to its saves after the sign-in"; exit 1; }
if [ -n "${SAVE:-}" ]; then
    # disposition 2: an existing package opened (kernel/xam_content.cpp); the options file does not count.
    LC_ALL=C awk -v from="$signed" 'NR > from && /^\[content\] create save: .* -> 0 \(disposition 2\)/ && !/OPTIONS/ { found = 1 } END { exit !found }' "$log" \
        || { echo "FAIL: no existing save opened after the sign-in"; exit 1; }
fi
echo "PASS: the second pad signed in and the game went on to its saves"
