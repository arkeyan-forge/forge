#!/usr/bin/env bash
# The online session on a bad network, the required checks of docs/runtime/host/netplay.md ("Step 6"): two instances of
# one game on this computer, in lockstep over the loopback, each run with a simulated network (ARKEYAN_NETPLAY_TEST_NET) or a
# slowed frame (ARKEYAN_NETPLAY_TEST_SLOW), then their checkpoint hashes, frame rates and logs compared.
#
#   tools/regress/netplay_matrix.sh <runtime executable> <disc .iso> <work dir> [--seconds N] [--fps 30|60]
#       [--guest-exe <runtime executable>] [--level <name> --host-figure <dump> --guest-figure <dump>]
#       [--host-env VAR=value]... [--host-press <presses>] [--guest-press <presses>] [<case> ...]
#
# Cases (all when none is named): clean, rtt50, rtt150, rtt250, loss2, loss5, cut5, cut60, slow. Each side delays what it
# sends by half the round trip. A case passes when every checkpoint both games reached is equal, neither session ended
# before the run did, no guest thread keeps the baton for 20 s, the frame rate holds (25 at 30 FPS, 50 at 60, except `slow`
# and the 250 ms case), a 5-second cut reconnects, and a 70-second cut asks the player at the minute without ending, then
# reconnects. Results: <work dir>/results.tsv. Every run is isolated (scratch settings, saves, data, collection,
# offscreen video, disk audio).
# `--guest-exe` runs the guest from another build: two CPUs on one Mac, an x86_64 build under Rosetta against the arm64
# one (docs/runtime/host/netplay.md, "A Mac and a Windows PC"). With figures, both players play (the same page,
# "Giants"): each game starts in `--level`, a copy of its player's figure goes on its portal (the host's at 12 s, the
# guest's at 16 s, player 2's seats), the host presses A through the menus, walks right and presses Y, the guest walks
# left and presses A and X; give `--seconds 200` to play past the level's start. `--host-env` sets a variable on the
# host alone (`ARKEYAN_GLYPHS_SCRIPT=ps5:8`: the host's buttons drawn for a PlayStation pad). `--host-press` and
# `--guest-press` replace a side's presses (`ARKEYAN_PRESS`: Imaginators' title wants Start, its licence Y). The presses and
# the figures count guest time (a deterministic run): a busy computer does not move them, so a rerun goes the same way to
# the level.
set -euo pipefail
[ $# -ge 3 ] || { sed -n 2,24p "$0"; exit 2; }
exe=$1 iso=$2 work=$3
shift 3
seconds=70 fps=30 guest_exe="" level="" host_figure="" guest_figure="" host_env=() cases=() host_presses="" guest_presses=""
while [ $# -gt 0 ]; do
    case $1 in
        --seconds) seconds=$2; shift 2 ;;
        --fps) fps=$2; shift 2 ;;
        --guest-exe) guest_exe=$2; shift 2 ;;
        --level) level=$2; shift 2 ;;
        --host-figure) host_figure=$2; shift 2 ;;
        --guest-figure) guest_figure=$2; shift 2 ;;
        --host-env) host_env+=("$2"); shift 2 ;;
        --host-press) host_presses=$2; shift 2 ;;
        --guest-press) guest_presses=$2; shift 2 ;;
        *) cases+=("$1"); shift ;;
    esac
done
[ ${#cases[@]} -gt 0 ] || cases=(clean rtt50 rtt150 rtt250 loss2 loss5 cut5 cut60 slow)
if [ -n "$host_figure$guest_figure" ] && { [ ! -f "$host_figure" ] || [ ! -f "$guest_figure" ]; }; then
    echo "--host-figure and --guest-figure name two figure dumps" >&2
    exit 2
fi
host_press=$(awk 'BEGIN { for (t = 4; t <= 70; t += 3.5) printf "a:%.1f,", t; for (t = 60; t <= 140; t += 6) printf "lright:%d:1.2,", t; for (t = 142; t <= 164; t += 2) printf "y:%d,", t }')
guest_press=$(awk 'BEGIN { for (t = 22; t <= 150; t += 5) printf "lleft:%d:1.0,", t; for (t = 24; t <= 150; t += 7) printf "a:%d,", t; for (t = 30; t <= 150; t += 9) printf "x:%d,", t }')
[ -n "$host_presses" ] && host_press=$host_presses,
[ -n "$guest_presses" ] && guest_press=$guest_presses,
mkdir -p "$work"
results="$work/results.tsv"
printf 'case\tverdict\tdetail\n' > "$results"

spec() {
    case $1 in
        clean) echo "" ;;
        rtt50) echo "delay=25,jitter=5" ;;
        rtt150) echo "delay=75,jitter=15" ;;
        rtt250) echo "delay=125,jitter=20" ;;
        loss2) echo "delay=25,jitter=5,loss=2" ;;
        loss5) echo "delay=25,jitter=5,loss=5" ;;
        cut5) echo "delay=25,cut=30000-35000" ;;
        cut60) echo "delay=25,cut=25000-95000" ;;
        slow) echo "" ;;
        *) echo "unknown case $1" >&2; exit 2 ;;
    esac
}

# run <dir> <host|join> <net spec> <slow ms>: one isolated instance, stopped after $seconds.
run() {
    local dir=$1 role=$2 net=$3 slow=$4
    rm -rf "${dir:?}"
    mkdir -p "$dir/collection" "$dir/save" "$dir/data"
    printf '[video]\nfps_limit=%s\nresolution_scale=1\n' "$fps" > "$dir/settings.ini"
    (
        export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_OUTPUT_FILE=/dev/null \
            ARKEYAN_SETTINGS="$dir/settings.ini" ARKEYAN_LAUNCHER_INI="$dir/settings.ini" ARKEYAN_COLLECTION="$dir/collection" \
            ARKEYAN_SAVE_DIR="$dir/save" ARKEYAN_DATA="$dir/data" ARKEYAN_LOG="$dir/game.log" \
            ARKEYAN_LAUNCHER_NO_UPDATE_CHECK=1 ARKEYAN_PORTAL=emulated ARKEYAN_SKIP_MOVIES=1 \
            ARKEYAN_NETPLAY_DETERMINISTIC=1 ARKEYAN_NETPLAY_DELIVERY=frame ARKEYAN_NETPLAY_SCHEDULE=cooperative \
            ARKEYAN_NETPLAY_PASSWORD=matrix ARKEYAN_NETPLAY_FPS="$fps" ARKEYAN_NETPLAY_TEST=1 \
            ARKEYAN_NETPLAY_HASH="$dir/hash.txt" ARKEYAN_NETPLAY_HASH_EVERY=30 ARKEYAN_NETPLAY_DESYNC_DUMP="$dir/desync.blk"
        [ -n "$net" ] && export ARKEYAN_NETPLAY_TEST_NET="$net"
        # Two builds report two platforms: both sides opt in, as two players with two systems would.
        [ -n "$guest_exe" ] && export ARKEYAN_NETPLAY_CROSS_PLATFORM=1
        [ "$slow" != 0 ] && export ARKEYAN_NETPLAY_TEST_SLOW="$slow"
        [ -n "$level" ] && export ARKEYAN_LEVEL="$level"
        local figure=$host_figure press=$host_press at=12
        [ "$role" = join ] && figure=$guest_figure press=$guest_press at=16
        if [ -n "$figure" ]; then
            # A copy: the game writes the figure back.
            cp "$figure" "$dir/collection/"
            export ARKEYAN_FIGURES="$dir/collection" ARKEYAN_TOYBOX_SCRIPT="place=$(basename "$figure"):$at" ARKEYAN_PRESS="${press%,}"
        fi
        if [ "$role" = host ]; then
            export ARKEYAN_NETPLAY_HOST=47660
            for kv in ${host_env[@]+"${host_env[@]}"}; do export "$kv"; done
        else
            export ARKEYAN_NETPLAY_JOIN=127.0.0.1:47660
        fi
        local bin=$exe
        [ "$role" = join ] && [ -n "$guest_exe" ] && bin=$guest_exe
        nice "$bin" "$iso" > "$dir/stderr.log" 2>&1 &
        local pid=$!
        (sleep "$seconds"; kill "$pid" 2>/dev/null || true; sleep 5; kill -9 "$pid" 2>/dev/null || true) &
        wait "$pid" || true
    )
}

median_fps() {
    grep -a "fps; frame median" "$1" | tail -n +2 | sed -E 's/^.*\[perf\] ([0-9.]+) fps.*$/\1/' | sort -n |
        awk '{ v[NR] = $1 } END { if (NR) print v[int((NR + 1) / 2)]; else print 0 }'
}

base_seconds=$seconds
for case in "${cases[@]}"; do
    net=$(spec "$case")
    # The minute-long cut: lost at 28 s, asked at 88 s, back at 95 s.
    seconds=$base_seconds
    [ "$case" = cut60 ] && [ "$seconds" -lt 115 ] && seconds=115
    slow=0
    [ "$case" = slow ] && slow=$((fps == 60 ? 12 : 25))
    host="$work/$case-host" guest="$work/$case-guest"
    run "$host" host "$net" 0 &
    sleep 2
    run "$guest" join "$net" "$slow"
    wait
    detail="" verdict=PASS
    same=$(python3 -I - "$host/hash.txt" "$guest/hash.txt" <<'EOF'
import sys
def load(path):
    try:
        return dict(line.split()[:2] for line in open(path) if line.strip())
    except OSError:
        return {}
a, b = load(sys.argv[1]), load(sys.argv[2])
# The last checkpoint both reached can come after the first game stopped: the other one is then playing alone.
common = sorted(set(a) & set(b), key=int)[:-1]
print(len(common), sum(a[k] != b[k] for k in common))
EOF
)
    read -r compared differing <<< "$same"
    [ "$compared" -ge 20 ] && [ "$differing" -eq 0 ] || verdict=FAIL
    detail="$compared checkpoints, $differing differing"
    for side in "$host" "$guest"; do
        if grep -aq "session ended\|session refused" "$side/stderr.log" &&
            ! grep -a "session ended" "$side/stderr.log" | grep -q "other player quit"; then
            verdict=FAIL
            detail="$detail; $(basename "$side") ended early: $(grep -a 'session ended\|session refused' "$side/stderr.log" | head -1)"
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
        if [ "$case" != slow ] && [ "$case" != rtt250 ] && [ "$case" != cut60 ] &&
            awk -v r="$rate" -v l="$low" 'BEGIN { exit !(r < l) }'; then
            verdict=FAIL
        fi
    done
    case $case in
        cut5) grep -aq "reconnected after" "$host/stderr.log" || { verdict=FAIL; detail="$detail; no reconnection"; } ;;
        cut60)
            grep -aq "asking the player" "$host/stderr.log" || { verdict=FAIL; detail="$detail; the player was not asked"; }
            grep -aq "reconnected after" "$host/stderr.log" || { verdict=FAIL; detail="$detail; no reconnection"; } ;;
    esac
    printf '%s\t%s\t%s\n' "$case" "$verdict" "$detail" | tee -a "$results"
done
! grep -q "	FAIL	" "$results"
