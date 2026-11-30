#!/bin/bash
# The mouse in Imaginators' own menus (docs/runtime/xbox360/input.md, "Gui menus"), through the Toy Box's script
# (ARKEYAN_TOYBOX_SCRIPT: move=, click=, canvas pixels) with the mouse switch off: the title with a click, Y on the software
# licence (it has no mouse button; written once its archive opens, ARKEYAN_PRESS_FILE, as imaginators_hub.sh does), a hover
# on the second save slot and a click on the third, a hover on the last difficulty and a click on the first, to the
# opening. The steps are far apart: the licence comes at a time that depends on the load, and a click outside the items
# does nothing on a page.
# Checks: the opening, the accepts and focus moves, the pages read, the pointer the menu's on the front end; shots.
#
#   tools/regress/imaginators_menu_mouse.sh <disc image>        (Imaginators, ~2 min)
#   EXE=<game executable>   default build-imaginators/ArkeyanRuntime/Skylanders Imaginators
#
# Everything is under private/runs/imaginators_menu_mouse/. Automatically wraps the whole run in ../gamelock.sh.
set -u
set -o pipefail
export LC_ALL=C # the log may hold a cut multibyte character
root=$(cd "$(dirname "$0")/../.." && pwd)
# Lock the entire run, including setup, watchdog and validation. The marker is private to the wrapper invocation.
if [ "${IMAGINATORS_MENU_MOUSE_LOCKED:-}" != 1 ]; then
    exec "$root/../gamelock.sh" env IMAGINATORS_MENU_MOUSE_LOCKED=1 bash "$root/tools/regress/imaginators_menu_mouse.sh" "$@"
fi
. "$root/tools/regress/pid_timer.sh"
iso=${1:-}
[ -f "$iso" ] || { echo "FAIL: usage: $0 <Imaginators disc image>" >&2; exit 2; }
exe=${EXE:-"$root/build-imaginators/ArkeyanRuntime/Skylanders Imaginators"}
[ -x "$exe" ] || { echo "FAIL: no game executable under build-imaginators/" >&2; exit 2; }
r=$root/private/runs/imaginators_menu_mouse
rm -rf "${r:?}"; mkdir -p "$r/collection"
: > "$r/presses.txt"
fail=0
bad() { echo "FAIL: $*"; fail=1; }

# The title takes a click anywhere: at the bottom of the picture, where no page has an item. The save slots are
# 667x120 boxes from 307/133 every 120 pixels; the difficulties about 360x240 from 100/170 every 240.
front="click=640/690:16,click=640/690:20,shot=slots:44,move=640/313:46,click=640/433:52"
front="$front,shot=difficulty:62,move=1000/290:64,click=280/290:70,shot=opening:90"
echo "== imaginators: the mouse in the game's own menus"
runner=
driver=
cancel_run() {
    if [ -n "$runner" ]; then kill -TERM "$runner" 2>/dev/null; wait "$runner" 2>/dev/null; fi
    if [ -n "$driver" ]; then kill "$driver" 2>/dev/null; wait "$driver" 2>/dev/null; fi
    echo "FAIL: interrupted menu mouse regression"
    exit 1
}
trap cancel_run INT TERM HUP
# Y once the licence's archive is open and its first page shown.
(
    for _ in $(seq 1 60); do
        grep -aq 'softwarelicense.pak' "$r/game.log" 2>/dev/null && break
        sleep 1
    done
    sleep 8
    echo y >> "$r/presses.txt"
) &
driver=$!
( cd "$r" && run_timed 100 env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=disk \
    SDL_AUDIO_DISK_OUTPUT_FILE=/dev/null ARKEYAN_SETTINGS="$r/launcher.ini" ARKEYAN_LAUNCHER_INI="$r/launcher.ini" \
    ARKEYAN_COLLECTION="$r/collection" ARKEYAN_SAVE_DIR="$r/save" ARKEYAN_DATA="$r/data" ARKEYAN_LOG="$r/game.log" \
    ARKEYAN_REPORT_DIR="$r/report" ARKEYAN_LAUNCHER_LOG_DIR="$r/logs" ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_SKIP_MOVIES=1 \
    ARKEYAN_PORTAL=emulated ARKEYAN_PORTAL_PLACE=new:9 ARKEYAN_TOYBOX_SHOTS="$r/m" ARKEYAN_TOYBOX_SCRIPT="$front" \
    ARKEYAN_PRESS_FILE="$r/presses.txt" nice "$exe" "$iso" > "$r/m.out" 2>&1 ) &
runner=$!
wait "$runner"
run_status=$?
runner=
kill "$driver" 2>/dev/null; wait "$driver" 2>/dev/null; driver=
[ "$run_status" -eq 0 ] || bad "game exited early or watchdog failed (status $run_status)"

log=$r/game.log
# The lines from the first one holding the text $1 to the next one holding $2.
between() { awk -v from="$1" -v to="$2" '!on && index($0, from) { on=1; print; next } on { print } on && index($0, to) { exit }' "$log"; }
grep -aq 'softwarelicense.pak' "$log" || bad "the click on the title did not open the licence"
grep -aq 'fmv01_cinematic' "$log" || bad "the clicks did not reach the opening"
accepts=$(between '[level] ui' 'fmv01_cinematic' | grep -ac '^\[menu\] accept$')
[ "$accepts" -ge 3 ] || bad "the clicks were Accept $accepts times before the opening (3 or more expected)"
between '[level] ui' 'fmv01_cinematic' | grep -aq '^\[menu\] page [0-9A-F]*: 4 items' || bad "the save slots were not read"
between 'game menu move 640/313' 'game menu click 640/433' | grep -aq '^\[menu\] focus: ' ||
    bad "hovering the second save slot did not move the focus"
between 'game menu click 640/433' 'game menu move 1000/290' | grep -aq '^\[menu\] focus: ' ||
    bad "the click on the third save slot did not move the focus first"
between 'game menu move 1000/290' 'game menu click 280/290' | grep -aq '^\[menu\] focus: ' ||
    bad "hovering the last difficulty did not move the focus"
between 'game menu click 280/290' 'fmv01_cinematic' | grep -aq '^\[menu\] accept$' ||
    bad "the click on the first difficulty was not Accept"
grep -aE '^\[menu\]|^\[level\]|game menu pointer' "$log" | grep -av '^\[menu\]   item'
for shot in slots difficulty opening; do
    [ -s "$r/m_$shot.png" ] || bad "missing screenshot: $shot"
done
if [ $fail -eq 0 ]; then echo "PASS: imaginators: clicks from the title to the opening (under $r)"; else echo "FAIL (logs in $r)"; fi
exit $fail
