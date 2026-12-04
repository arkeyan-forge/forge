#!/usr/bin/env bash
# The online session on a bad network, the required checks of docs/runtime/host/netplay.md ("Step 6"): two instances of
# one game on this computer, in lockstep over the loopback, each run with a simulated network (ARKEYAN_NETPLAY_TEST_NET) or a
# slowed frame (ARKEYAN_NETPLAY_TEST_SLOW), then their checkpoint hashes, frame rates and logs compared.
#
#   tools/regress/netplay_matrix.sh <runtime executable> <disc .iso> <work dir> [--seconds N] [--fps 30|60]
#       [--guest-exe <runtime executable>] [--level <name>] [--host-figure <figures> --guest-figure <figures>]
#       [--host-swap <figures> --guest-swap <figures>] [--host-env VAR=value]... [--host-press <presses>]
#       [--guest-press <presses>] [--port N] [<case> ...]
#
# Cases (all network cases when none is named): clean, rtt50, rtt150, rtt250, loss2, loss5, cut5, cut60, slow; and the
# session cases, named only: desync, swap, badpass, fpsmix. Each side delays what it sends by half the round trip. A case passes
# when every checkpoint both games reached is equal, neither session ended before the run did, neither game faulted, no
# guest thread keeps the baton for 20 s, the frame rate holds (25 at 30 FPS, 50 at 60, except `slow`, the 250 ms case and
# the session cases), a 5-second cut reconnects, and a 70-second cut asks the player at the minute without ending, then
# reconnects. `desync`: the guest flips one hashed byte at frame 60 s in (ARKEYAN_NETPLAY_TEST_DESYNC); the repair must
# put it back, the session going on, every other checkpoint equal. `swap`: at a third of the run (in guest time: 70 s of
# 200), each player takes their figures off the portal and puts on the `--*-swap` ones; the games must stay equal.
# `badpass`: the guest gives another password; `fpsmix`: the guest plays at the other frame rate (30 against 60). In
# both no checkpoint may be shared, each game must say the session did not form, and neither may fault. Results: <work dir>/results.tsv. Every run is isolated (scratch
# settings, saves, data, collection, offscreen video, disk audio).
# `--guest-exe` runs the guest from another build: two CPUs on one Mac, an x86_64 build under Rosetta against the arm64
# one (docs/runtime/host/netplay.md, "A Mac and a Windows PC"). With figures, both players play (the same page,
# "Giants"): each game starts in `--level` (when given), its player's figures go on its portal (the host's at 12 s, the
# guest's at 16 s, one more every second, player 2's seats), the host presses A through the menus, walks right and
# presses Y, the guest walks left and presses A and X; give `--seconds 200` to play past the level's start. Figures are
# a comma-separated list of dumps (a copy is placed: the game writes it back) or `new:<toy type>[/<variant>]`, a
# never-played figure made by tools/regress/blank_figure.py: no dump needed. `--host-env` sets a variable on the host
# alone (`ARKEYAN_GLYPHS_SCRIPT=ps5:8`: the host's buttons drawn for a PlayStation pad). `--host-press` and `--guest-press`
# replace a side's presses (`ARKEYAN_PRESS`: Imaginators' title wants Start, its licence Y). The presses and the figures
# count guest time (a deterministic run): a busy computer does not move them, so a rerun goes the same way to the level.
# Runs on macOS, Linux and Windows (Git Bash, a native build).
set -euo pipefail
[ $# -ge 3 ] || { sed -n 2,32p "$0"; exit 2; }
exe=$1 iso=$2 work=$3
shift 3
seconds=70 fps=30 guest_exe="" level="" host_figure="" guest_figure="" host_swap="" guest_swap="" host_env=() cases=()
host_presses="" guest_presses="" port=47660
while [ $# -gt 0 ]; do
    case $1 in
        --seconds) seconds=$2; shift 2 ;;
        --fps) fps=$2; shift 2 ;;
        --guest-exe) guest_exe=$2; shift 2 ;;
        --level) level=$2; shift 2 ;;
        --host-figure) host_figure=$2; shift 2 ;;
        --guest-figure) guest_figure=$2; shift 2 ;;
        --host-swap) host_swap=$2; shift 2 ;;
        --guest-swap) guest_swap=$2; shift 2 ;;
        --host-env) host_env+=("$2"); shift 2 ;;
        --host-press) host_presses=$2; shift 2 ;;
        --guest-press) guest_presses=$2; shift 2 ;;
        --port) port=$2; shift 2 ;;
        *) cases+=("$1"); shift ;;
    esac
done
[ ${#cases[@]} -gt 0 ] || cases=(clean rtt50 rtt150 rtt250 loss2 loss5 cut5 cut60 slow)
here=$(cd "$(dirname "$0")" && pwd)
python=$(command -v python3 || command -v python)
windows=0
case $(uname -s) in MINGW* | MSYS* | CYGWIN*) windows=1 ;; esac
null=/dev/null
[ "$windows" = 1 ] && null=NUL
if [ -n "$host_figure$guest_figure" ] && { [ -z "$host_figure" ] || [ -z "$guest_figure" ]; }; then
    echo "--host-figure and --guest-figure go together" >&2
    exit 2
fi
for list in "$host_figure" "$guest_figure" "$host_swap" "$guest_swap"; do
    IFS=, read -ra items <<< "$list"
    for item in ${items[@]+"${items[@]}"}; do
        case $item in
            new:*) ;;
            *) [ -f "$item" ] || { echo "no figure dump $item" >&2; exit 2; } ;;
        esac
    done
done
for case in "${cases[@]}"; do
    if [ "$case" = swap ] && [ -z "$host_swap$guest_swap" ]; then
        echo "the swap case needs --host-swap and --guest-swap" >&2
        exit 2
    fi
done
host_press=$(awk 'BEGIN { for (t = 4; t <= 70; t += 3.5) printf "a:%.1f,", t; for (t = 60; t <= 140; t += 6) printf "lright:%d:1.2,", t; for (t = 142; t <= 164; t += 2) printf "y:%d,", t }')
guest_press=$(awk 'BEGIN { for (t = 22; t <= 150; t += 5) printf "lleft:%d:1.0,", t; for (t = 24; t <= 150; t += 7) printf "a:%d,", t; for (t = 30; t <= 150; t += 9) printf "x:%d,", t }')
[ -n "$host_presses" ] && host_press=$host_presses,
[ -n "$guest_presses" ] && guest_press=$guest_presses,
mkdir -p "$work"
results="$work/results.tsv"
printf 'case\tverdict\tdetail\n' > "$results"

spec() {
    case $1 in
        clean | slow | desync | swap | badpass | fpsmix) echo "" ;;
        rtt50) echo "delay=25,jitter=5" ;;
        rtt150) echo "delay=75,jitter=15" ;;
        rtt250) echo "delay=125,jitter=20" ;;
        loss2) echo "delay=25,jitter=5,loss=2" ;;
        loss5) echo "delay=25,jitter=5,loss=5" ;;
        cut5) echo "delay=25,cut=30000-35000" ;;
        cut60) echo "delay=25,cut=25000-95000" ;;
        *) echo "unknown case $1" >&2; exit 2 ;;
    esac
}

# place <collection dir> <figures> <first second>: copies or makes each figure in the collection and prints the Toy Box
# script items that place them, one a second.
place() {
    local dir=$1 list=$2 at=$3 item name items=()
    IFS=, read -ra items <<< "$list"
    for item in ${items[@]+"${items[@]}"}; do
        case $item in
            new:*)
                local type=${item#new:} variant=0
                case $type in */*) variant=${type#*/} type=${type%/*} ;; esac
                name=new_${type}_${variant}.sky
                [ -f "$dir/$name" ] || "$python" -I "$here/blank_figure.py" "$dir/$name" "$type" --variant "$variant" --seed matrix
                ;;
            *)
                name=$(basename "$item")
                cp "$item" "$dir/$name"
                ;;
        esac
        printf 'place=%s:%s,' "$name" "$at"
        at=$((at + 1))
    done
}

# run <dir> <host|join> <net spec> <slow ms> <case>: one isolated instance, stopped after $seconds.
run() {
    local dir=$1 role=$2 net=$3 slow=$4 case=$5
    rm -rf "${dir:?}"
    mkdir -p "$dir/collection" "$dir/save" "$dir/data"
    local rate=$fps
    [ "$role" = join ] && [ "$case" = fpsmix ] && rate=$((fps == 30 ? 60 : 30))
    printf '[video]\nfps_limit=%s\nresolution_scale=1\n' "$rate" > "$dir/settings.ini"
    (
        export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_OUTPUT_FILE=$null \
            ARKEYAN_SETTINGS="$dir/settings.ini" ARKEYAN_LAUNCHER_INI="$dir/settings.ini" ARKEYAN_COLLECTION="$dir/collection" \
            ARKEYAN_SAVE_DIR="$dir/save" ARKEYAN_DATA="$dir/data" ARKEYAN_LOG="$dir/game.log" \
            ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_PORTAL=emulated ARKEYAN_SKIP_MOVIES=1 \
            ARKEYAN_NETPLAY_DETERMINISTIC=1 ARKEYAN_NETPLAY_DELIVERY=frame ARKEYAN_NETPLAY_SCHEDULE=cooperative \
            ARKEYAN_NETPLAY_PASSWORD=matrix ARKEYAN_NETPLAY_FPS="$rate" ARKEYAN_NETPLAY_TEST=1 \
            ARKEYAN_NETPLAY_HASH="$dir/hash.txt" ARKEYAN_NETPLAY_HASH_EVERY=30 ARKEYAN_NETPLAY_DESYNC_DUMP="$dir/desync.blk"
        [ -n "$net" ] && export ARKEYAN_NETPLAY_TEST_NET="$net"
        # Two builds report two platforms: both sides opt in, as two players with two systems would.
        [ -n "$guest_exe" ] && export ARKEYAN_NETPLAY_CROSS_PLATFORM=1
        [ "$slow" != 0 ] && export ARKEYAN_NETPLAY_TEST_SLOW="$slow"
        [ -n "$level" ] && export ARKEYAN_LEVEL="$level"
        if [ "$role" = join ]; then
            # A checkpoint every 30 frames: the 60th second of the game's time, at either frame rate.
            [ "$case" = desync ] && export ARKEYAN_NETPLAY_TEST_DESYNC=$((fps * 60))
            [ "$case" = badpass ] && export ARKEYAN_NETPLAY_PASSWORD=another
        fi
        local figure=$host_figure swap=$host_swap press=$host_press at=12
        [ "$role" = join ] && figure=$guest_figure swap=$guest_swap press=$guest_press at=16
        if [ -n "$figure" ]; then
            local script
            script=$(place "$dir/collection" "$figure" "$at")
            if [ "$case" = swap ]; then
                local half=$((base_seconds * 35 / 100 + (at - 12)))
                script+="remove=all:$half,$(place "$dir/collection" "$swap" $((half + 2)))"
            fi
            export ARKEYAN_FIGURES="$dir/collection" ARKEYAN_TOYBOX_SCRIPT="${script%,}" ARKEYAN_PRESS="${press%,}"
        fi
        if [ "$role" = host ]; then
            export ARKEYAN_NETPLAY_HOST=$port
            for kv in ${host_env[@]+"${host_env[@]}"}; do export "$kv"; done
        else
            export ARKEYAN_NETPLAY_JOIN=127.0.0.1:$port
        fi
        local bin=$exe
        [ "$role" = join ] && [ -n "$guest_exe" ] && bin=$guest_exe
        nice "$bin" "$iso" > "$dir/stderr.log" 2>&1 &
        local pid=$!
        (sleep "$seconds"; kill "$pid" 2>/dev/null || true; sleep 5; kill -9 "$pid" 2>/dev/null || true) &
        local status=0
        wait "$pid" || status=$?
        echo "$status" > "$dir/status"
    )
}

median_fps() {
    { grep -a "fps; frame median" "$1" || true; } | tail -n +2 | sed -E 's/^.*\[perf\] ([0-9.]+) fps.*$/\1/' | sort -n |
        awk '{ v[NR] = $1 } END { if (NR) print v[int((NR + 1) / 2)]; else print 0 }'
}

base_seconds=$seconds
for case in "${cases[@]}"; do
    net=$(spec "$case")
    # The minute-long cut: lost at 28 s, asked at 88 s, back at 95 s.
    seconds=$base_seconds
    [ "$case" = cut60 ] && [ "$seconds" -lt 115 ] && seconds=115
    [ "$case" = desync ] && [ "$seconds" -lt 100 ] && seconds=100
    # No session forms: the refusal, or the 15 s without an answer, comes in the first minute.
    case $case in badpass | fpsmix) [ "$seconds" -gt 60 ] && seconds=60 ;; esac
    slow=0
    [ "$case" = slow ] && slow=$((fps == 60 ? 12 : 25))
    host="$work/$case-host" guest="$work/$case-guest"
    run "$host" host "$net" 0 "$case" &
    sleep 2
    run "$guest" join "$net" "$slow" "$case"
    wait
    detail="" verdict=PASS
    # The desync case: the checkpoints from the changed byte to its repair differ, and only those.
    window="0 -1" repaired=""
    if [ "$case" = desync ]; then
        repaired=$(grep -a -h -o "state repaired at frame [0-9]*" "$host/stderr.log" "$guest/stderr.log" 2>/dev/null |
            head -1 | grep -o "[0-9]*$" || true)
        window="$((fps * 60)) ${repaired:--1}"
    fi
    # shellcheck disable=SC2086
    same=$("$python" -I - "$host/hash.txt" "$guest/hash.txt" $window <<'EOF'
import sys
def load(path):
    try:
        return dict(line.split()[:2] for line in open(path) if line.strip())
    except OSError:
        return {}
a, b = load(sys.argv[1]), load(sys.argv[2])
first, last = int(sys.argv[3]), int(sys.argv[4])
# The last checkpoint both reached can come after the first game stopped: the other one is then playing alone.
common = sorted(set(a) & set(b), key=int)[:-1]
differ = [int(k) for k in common if a[k] != b[k]]
print(len(common), sum(not first <= k <= last for k in differ), common[-1] if common else 0, len(differ))
EOF
)
    read -r compared differing last differ_all <<< "$same"
    detail="$compared checkpoints to frame $last, $differing differing"
    [ "$case" = desync ] && detail="$detail ($differ_all from the changed byte to the repair at frame ${repaired:-none})"
    if [ "$case" = badpass ] || [ "$case" = fpsmix ]; then
        # Another password (no packet authenticates) or another frame rate (the hello refuses it): no session forms; each
        # game must say so, not fault.
        [ "$compared" -eq 0 ] || { verdict=FAIL; detail="$detail; a session formed"; }
        for side in "$host" "$guest"; do
            grep -aq "session refused\|session ended\|waiting for the other player" "$side/stderr.log" ||
                { verdict=FAIL; detail="$detail; $(basename "$side") said nothing of the session"; }
        done
    else
        [ "$compared" -ge 20 ] && [ "$differing" -eq 0 ] || verdict=FAIL
        for side in "$host" "$guest"; do
            if grep -aq "session ended\|session refused" "$side/stderr.log" &&
                ! grep -a "session ended" "$side/stderr.log" | grep -q "other player quit"; then
                verdict=FAIL
                detail="$detail; $(basename "$side") ended early: $(grep -a 'session ended\|session refused' "$side/stderr.log" | head -1)"
            fi
        done
    fi
    # A fault, a call to code the recompiler did not translate or a bad indirect call: the game is broken, whatever the
    # checkpoints say.
    for side in "$host" "$guest"; do
        fault=$(grep -a -m1 "Fault (\|Indirect call to unrecompiled\|SIGSEGV\|SIGBUS\|SIGABRT\|assertion failed\|\[guard\]" \
            "$side/stderr.log" "$side/game.log" 2>/dev/null | head -1 || true)
        if [ -n "$fault" ]; then
            verdict=FAIL
            detail="$detail; $(basename "$side") faulted: ${fault#*:}"
        fi
    done
    # A thread that never hands over freezes both games at the same frame: their checkpoints stay equal, so the watchdog's
    # reports say it (one every 2 s of a holder that keeps the baton; a level load makes one or two, and the first run of
    # a kit-built game more while its loading waits for the pipeline list, which ends that count). A frame rate line
    # between two reports ends it too: the game still shows frames, so its thread runs (the main thread can keep the
    # baton 2 s at a time while the game plays on).
    for side in "$host" "$guest"; do
        stall=$(LC_ALL=C awk '
            function keep() { if (n > most) { most = n; who = last } }
            /scheduler watchdog: holder [0-9]+/ {
                h = $0; sub(/.*holder /, "", h); sub(/[^0-9].*/, "", h)
                if (h == last) n++; else { keep(); n = 1; last = h }
                next
            }
            /waited [0-9]+ ms for [0-9]+ of the [0-9]+ listed pipelines/ || /^\[perf\] [0-9.]+ fps/ { n = 0; last = ""; next }
            END { keep(); if (most >= 10) print who }' "$side/game.log" 2>/dev/null || true)
        if [ -n "$stall" ]; then
            verdict=FAIL
            detail="$detail; $(basename "$side") stalled: guest thread $stall kept the baton 20 s"
        fi
    done
    low=$((fps == 60 ? 50 : 25))
    for side in "$host" "$guest"; do
        rate=$(median_fps "$side/game.log")
        detail="$detail; $(basename "$side") ${rate} FPS"
        case $case in slow | rtt250 | cut60 | desync | swap | badpass | fpsmix) continue ;; esac
        if awk -v r="$rate" -v l="$low" 'BEGIN { exit !(r < l) }'; then
            verdict=FAIL
        fi
    done
    case $case in
        cut5) grep -aq "reconnected after" "$host/stderr.log" || { verdict=FAIL; detail="$detail; no reconnection"; } ;;
        cut60)
            grep -aq "asking the player" "$host/stderr.log" || { verdict=FAIL; detail="$detail; the player was not asked"; }
            grep -aq "reconnected after" "$host/stderr.log" || { verdict=FAIL; detail="$detail; no reconnection"; } ;;
        desync)
            grep -aq "test: changed one byte" "$guest/stderr.log" || { verdict=FAIL; detail="$detail; no byte changed"; }
            grep -aq "state repaired at frame" "$host/stderr.log" "$guest/stderr.log" ||
                { verdict=FAIL; detail="$detail; no repair"; } ;;
        swap)
            for side in "$host" "$guest"; do
                # The removal, then a placing after it: the script reached its swap in the run's time.
                awk '/\[toybox\] script: remove=all/ { r = 1 } r && /\[toybox\] script: place=/ { found = 1 }
                    END { exit !found }' "$side/stderr.log" ||
                    { verdict=FAIL; detail="$detail; $(basename "$side") swapped nothing"; }
            done ;;
    esac
    printf '%s\t%s\t%s\n' "$case" "$verdict" "$detail" | tee -a "$results"
done
! grep -q "	FAIL	" "$results"
