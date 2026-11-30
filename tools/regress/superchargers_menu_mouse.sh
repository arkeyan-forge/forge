#!/bin/bash
# The mouse in SuperChargers' own menus (docs/runtime/xbox360/input.md, "Gui menus"), through the Toy Box's script
# (ARKEYAN_TOYBOX_SCRIPT: move=, click=, canvas pixels) with the mouse switch off: the title with a click, a hover on the
# fourth difficulty card, a click on the second (MEDIUM) to the intro; then the presses of boot.md's run to the rift
# tunnel (Y skips the story movie, A the dialogues, RT held), START: in the pause menu's carousel a click on the option
# right of the centre, then B twice back to the tunnel. The steps are far apart: the title takes 20 s or more on a busy
# machine, and a click outside the items does nothing on a page.
# Checks: the intro, the accepts and focus moves, the pages read, the pause menu read as a carousel, the pointer the
# menu's while a page is on screen and not in play; shots.
#
#   tools/regress/superchargers_menu_mouse.sh <disc image>        (SuperChargers, ~5 min)
#   EXE=<game executable>   default build-superchargers/ArkeyanRuntime/Skylanders SuperChargers
#
# Everything is under private/runs/superchargers_menu_mouse/. Automatically wraps the whole run in ../gamelock.sh.
set -u
set -o pipefail
export LC_ALL=C # the log may hold a cut multibyte character
root=$(cd "$(dirname "$0")/../.." && pwd)
# Lock the entire run, including setup, watchdog and validation. The marker is private to the wrapper invocation.
if [ "${SUPERCHARGERS_MENU_MOUSE_LOCKED:-}" != 1 ]; then
    exec "$root/../gamelock.sh" env SUPERCHARGERS_MENU_MOUSE_LOCKED=1 bash "$root/tools/regress/superchargers_menu_mouse.sh" "$@"
fi
. "$root/tools/regress/pid_timer.sh"
iso=${1:-}
[ -f "$iso" ] || { echo "FAIL: usage: $0 <SuperChargers disc image>" >&2; exit 2; }
exe=${EXE:-"$root/build-superchargers/ArkeyanRuntime/Skylanders SuperChargers"}
[ -x "$exe" ] || { echo "FAIL: no game executable under build-superchargers/" >&2; exit 2; }
r=$root/private/runs/superchargers_menu_mouse
rm -rf "${r:?}"; mkdir -p "$r/collection"
fail=0
bad() { echo "FAIL: $*"; fail=1; }

# The title takes a click anywhere: at the bottom of the picture, where no page has an item. The difficulty cards are
# about 360x240 from 10/160 every 300 pixels; the pause menu's options 360x360 from 100/113 every 360, the focused one
# in the middle.
front="click=640/690:16,click=640/690:20,click=640/690:24,shot=difficulty:30,move=1100/280:32,click=480/280:38"
pause="shot=paused:246,click=1000/293:248,shot=option:256,shot=resumed:280"
presses="y:48,y:52"
for t in $(seq 60 4 196); do presses="$presses,a:$t"; done
presses="$presses,rt:205:30,start:240,b:264,b:270"
echo "== superchargers: the mouse in the game's own menus"
runner=
cancel_run() {
    if [ -n "$runner" ]; then kill -TERM "$runner" 2>/dev/null; wait "$runner" 2>/dev/null; fi
    echo "FAIL: interrupted menu mouse regression"
    exit 1
}
trap cancel_run INT TERM HUP
( cd "$r" && run_timed 290 env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=disk \
    SDL_AUDIO_DISK_OUTPUT_FILE=/dev/null ARKEYAN_SETTINGS="$r/launcher.ini" ARKEYAN_LAUNCHER_INI="$r/launcher.ini" \
    ARKEYAN_COLLECTION="$r/collection" ARKEYAN_SAVE_DIR="$r/save" ARKEYAN_DATA="$r/data" ARKEYAN_LOG="$r/game.log" \
    ARKEYAN_REPORT_DIR="$r/report" ARKEYAN_LAUNCHER_LOG_DIR="$r/logs" ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_SKIP_MOVIES=1 \
    ARKEYAN_PORTAL=emulated ARKEYAN_PORTAL_PLACE=new:3400,new:3227 ARKEYAN_TOYBOX_SHOTS="$r/m" ARKEYAN_TOYBOX_SCRIPT="$front,$pause" \
    ARKEYAN_PRESS="$presses" nice "$exe" "$iso" > "$r/m.out" 2>&1 ) &
runner=$!
wait "$runner"
run_status=$?
runner=
[ "$run_status" -eq 0 ] || bad "game exited early or watchdog failed (status $run_status)"

log=$r/game.log
# The lines from the first one holding the text $1 to the next one holding $2.
between() { awk -v from="$1" -v to="$2" '!on && index($0, from) { on=1; print; next } on { print } on && index($0, to) { exit }' "$log"; }
grep -aq '^\[level\] intro/intro starts' "$log" || bad "the clicks did not reach the intro"
front_accepts=$(between '[level] ui' 'intro/intro starts' | grep -ac '^\[menu\] accept$')
[ "$front_accepts" -ge 2 ] || bad "the clicks were Accept $front_accepts times before the intro (2 or more expected)"
between '[level] ui' 'intro/intro starts' | grep -aq '^\[menu\] page [0-9A-F]*: 4 items' ||
    bad "the difficulty's four cards were not read"
between 'game menu move 1100/280' 'game menu click 480/280' | grep -aq '^\[menu\] focus: ' ||
    bad "hovering the fourth card did not move the focus"
between 'game menu click 480/280' 'intro/intro starts' | grep -aq '^\[menu\] focus: ' ||
    bad "the click on the second card did not move the focus first"
last_before_pause=$(awk '/^\[toybox\] script: shot=paused/ { exit } /^\[mouse\] game menu pointer (on|off)/ { last=$0 } END { print last }' "$log")
pause_lines=$(between '[level] intro/intro starts' '[toybox] script: shot=resumed')
echo "$pause_lines" | grep -aq '^\[mouse\] game menu pointer off' || bad "the pointer was the menu's in play"
[ "$last_before_pause" = "[mouse] game menu pointer on" ] || bad "the pause menu did not take the pointer ($last_before_pause)"
echo "$pause_lines" | grep -aq '^\[menu\] page [0-9A-F]*: [4-9] items, a carousel$' ||
    bad "the pause menu was not read as a carousel"
between 'game menu click 1000/293' 'script: shot=option' | grep -aq '^\[menu\] focus: ' ||
    bad "the click on the option did not move the focus first"
between 'game menu click 1000/293' 'script: shot=option' | grep -aq '^\[menu\] accept$' ||
    bad "the click on the option was not Accept"
last=$(grep -aE '^\[mouse\] game menu pointer (on|off)' "$log" | tail -1)
[ "$last" = "[mouse] game menu pointer off" ] || bad "the pointer stayed the menu's after leaving the pause menu"
grep -aE '^\[menu\]|^\[level\]|game menu pointer' "$log" | grep -av '^\[menu\]   item'
for shot in difficulty paused option resumed; do
    [ -s "$r/m_$shot.png" ] || bad "missing screenshot: $shot"
done
if [ $fail -eq 0 ]; then echo "PASS: superchargers: clicks from the title to the intro; a click in the pause menu (under $r)"; else echo "FAIL (logs in $r)"; fi
exit $fail
