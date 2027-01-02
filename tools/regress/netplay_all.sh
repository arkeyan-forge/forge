#!/usr/bin/env bash
# Every game online, every network and session case: tools/regress/netplay_matrix.sh for each game found, at 30 and 60
# FPS, both players playing with never-played figures (no dumps needed), then one summary.
#
#   tools/regress/netplay_all.sh <disc dir> <work dir> [--games "giants trapteam ..."] [--fps "30 60"] [--seconds N]
#       [--cases30 "<cases>"] [--cases60 "<cases>"] [--real]
#
# Each game's executable: NETPLAY_EXE_<GAME> (NETPLAY_EXE_SWAPFORCE=...), else a kit-built game in $NETPLAY_GAMES/<id>/
# (Arkeyan-Builder --out <dir>/<id>), else this tree's build-<id>/ArkeyanRuntime/. Each game's disc: the first image in
# <disc dir> whose name has the game's title; a game with no executable or no disc is listed as skipped. Every case of
# docs/runtime/host/netplay.md ("Testing a bad network") runs at 30 FPS, with the session cases (a repaired desync, the
# figures swapped, a wrong password, a player at the other frame rate); at 60 the cases a faster frame changes. Per
# game: the level it starts in, the figures (SuperChargers: a SuperCharger and its vehicle for the host), the second
# figures for the swap, and the host's presses where the menus want more than A. Results: <work dir>/<game>-<fps>/results.tsv and
# <work dir>/summary.tsv (game, FPS, case, verdict, detail); exit status 1 when a case failed, 3 when one only met a busy
# machine (BUSY: netplay_matrix.sh's header). Runs on macOS, Linux and Windows (Git Bash). A run that stops can be
# started again in the same work dir: it plays only the cases missing from each results.tsv and those that were BUSY.
# `--real`: the figures are toys on both players' real portals (netplay_matrix.sh's header).
set -euo pipefail
[ $# -ge 2 ] || { sed -n 2,17p "$0"; exit 2; }
discs=$1 work=$2
shift 2
games="ssa giants trapteam swapforce superchargers imaginators" rates="30 60" seconds=200
cases30="clean rtt50 rtt150 rtt250 loss2 loss5 cut5 cut60 slow uplink spikes ipv6 desync swap badpass fpsmix"
cases60="clean rtt150 loss2 cut5 slow uplink spikes desync" real=()
while [ $# -gt 0 ]; do
    case $1 in
        --games) games=$2; shift 2 ;;
        --fps) rates=$2; shift 2 ;;
        --seconds) seconds=$2; shift 2 ;;
        --cases30) cases30=$2; shift 2 ;;
        --cases60) cases60=$2; shift 2 ;;
        --real) real=(--real); shift ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
python=$(command -v python3 || command -v python)

title() {
    case $1 in
        ssa) echo "Spyro's Adventure" ;;
        giants) echo "Giants" ;;
        trapteam) echo "Trap Team" ;;
        swapforce) echo "Swap Force" ;;
        superchargers) echo "SuperChargers" ;;
        imaginators) echo "Imaginators" ;;
    esac
}

exe_of() {
    local game=$1 var candidate
    var=NETPLAY_EXE_$(echo "$game" | tr '[:lower:]' '[:upper:]')
    if [ -n "${!var:-}" ]; then
        echo "${!var}"
        return
    fi
    for candidate in "${NETPLAY_GAMES:-/nonexistent}/$game/Skylanders "*.exe "${NETPLAY_GAMES:-/nonexistent}/$game/Skylanders "* \
        "$root/build-$game/ArkeyanRuntime/Skylanders "*; do
        case $candidate in *.app | *.log | *.txt) continue ;; esac
        [ -f "$candidate" ] && [ -x "$candidate" ] && { echo "$candidate"; return; }
    done
    return 0
}

disc_of() {
    local name candidate
    name=$(title "$1")
    for candidate in "$discs"/*; do
        case $candidate in *.iso | *.ISO) ;; *) continue ;; esac
        # Racing (a Wii disc) is not SuperChargers.
        case $(basename "$candidate") in *Racing*) continue ;; esac
        case $(basename "$candidate") in *"$name"*) echo "$candidate"; return ;; esac
    done
    return 0
}

# The per-game route: its level, both players' figures, the swap's figures, the host's presses.
route() {
    level="" host_figure="new:14" guest_figure="new:9" host_swap="new:16" guest_swap="new:30" host_press=""
    case $1 in
        ssa) level=level_027 ;;
        giants) level=level_213_tutotial host_swap="new:100" ;;
        trapteam)
            level=$("$python" -I "$here/trapteam.py" levels "$disc" 2>/dev/null | tr ' ' '\n' | grep -m1 '^level_.*_tutorial$' ||
                true)
            level=${level:-level_313_tutorial} ;;
        swapforce) level=tutorial/tutorial_a host_swap="new:3002" ;;
        # The intro: the portal's first prompt asks for a SuperCharger, then its MagicMoment; the level asks a vehicle.
        superchargers) host_figure="new:3400,new:3227" ;;
        # Start at the title, Y on the software licence, then A through the new game to the first level.
        imaginators)
            host_press=$(awk 'BEGIN { for (t = 4; t <= 40; t += 5) printf "start:%d,", t; printf "y:44,y:46,";
                for (t = 50; t <= 120; t += 4) printf "a:%d,", t; for (t = 124; t <= 180; t += 6) printf "lright:%d:1.2,", t }')
            host_press=${host_press%,} ;;
    esac
}

summary="$work/summary.tsv"
mkdir -p "$work"
printf 'game\tfps\tcase\tverdict\tdetail\n' > "$summary"
for game in $games; do
    exe=$(exe_of "$game")
    disc=$(disc_of "$game")
    if [ -z "$exe" ] || [ -z "$disc" ]; then
        printf '%s\t-\t-\tSKIP\t%s\n' "$game" "$([ -z "$exe" ] && echo "no executable" || echo "no disc in $discs")" |
            tee -a "$summary"
        continue
    fi
    route "$game"
    for fps in $rates; do
        cases=$cases30
        [ "$fps" = 60 ] && cases=$cases60
        out="$work/$game-$fps"
        # A case kept from an earlier run: a pass or a failure; one that only met a busy machine plays again.
        done_cases=" $(awk -F'\t' 'NR > 1 && $2 != "BUSY" { printf "%s ", $1 }' "$out/results.tsv" 2>/dev/null || true) "
        todo=""
        for c in $cases; do
            case $done_cases in *" $c "*) ;; *) todo="$todo $c" ;; esac
        done
        if [ -n "$todo" ]; then
            args=(--seconds "$seconds" --fps "$fps" --host-figure "$host_figure" --guest-figure "$guest_figure"
                --host-swap "$host_swap" --guest-swap "$guest_swap" ${real[@]+"${real[@]}"})
            [ -n "$level" ] && args+=(--level "$level")
            [ -n "$host_press" ] && args+=(--host-press "$host_press")
            echo "=== $game at $fps FPS:$todo ($(date +%H:%M))"
            # shellcheck disable=SC2086
            bash "$here/netplay_matrix.sh" "$exe" "$disc" "$out" "${args[@]}" $todo || true
            # Each case keeps only its logs and hashes: the saves and data of 2 x 12 runs would fill the disk.
            for side in "$out"/*-host "$out"/*-guest; do
                [ -d "$side" ] && rm -rf "${side:?}/data" "${side:?}/save" "${side:?}/save-backup"
            done
        fi
        tail -n +2 "$out/results.tsv" | sed "s/^/$game\t$fps\t/" >> "$summary"
    done
done
echo
awk -F'\t' 'NR > 1 { n[$4]++ } END { for (v in n) printf "%s %d  ", v, n[v]; print "" }' "$summary"
grep -q "	FAIL	" "$summary" && exit 1
grep -q "	BUSY	" "$summary" && exit 3
exit 0
