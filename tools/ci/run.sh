#!/usr/bin/env bash
# The host-side checks, run on a Mac (docs/getting-started/testing.md, "Checks"): no game data, no disc. In Docker
# (tools/ci/checks.Dockerfile, amd64): clang-format and clang-tidy on the changed files, the host tests on Linux, with
# AddressSanitizer, the threaded ones with ThreadSanitizer, and on Windows (llvm-mingw) under Wine. Natively, on a Mac
# only: the host tests on macOS.
#
#   tools/ci/run.sh [--quick] [--only job,job] [--base REF] [--tidy-all] [--serial] [--force]
#   tools/ci/run.sh --flaky [history.tsv]
#
# Jobs: names, shared, format, tidy, macos, linux, sanitizers, tsan, fuzz, windows, run at the same time (--serial: one
# after the other); macos runs by default on a Mac only (--only macos runs it anywhere). A test job runs four tests at a time, and
# a test that fails once more, alone, at the end (tools/ci/job.sh). --quick runs shared, format and macos, off a Mac
# shared, format and linux (the pre-push hook; there shared only warns of a difference). The changed files are those
# since --base (default: the merge base with origin/main). --tidy-all lists clang-tidy's findings in every file, as a report. A job that passed on the same tree
# (commits, uncommitted and untracked files but the docs, submodule commits, options) is skipped; --force runs it
# again. Logs: .scratch/checks/<job>.log. Exit code 0: every job passed. The game checks stay tools/test_all.sh.
# Each job run adds a line to .scratch/checks/history.tsv (date, job, commit, result, the tests that failed first, as
# flaky:<test>:<load> or fail:<test>:<load>); --flaky reports it per job and test.
set -uo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root" || exit 1
jobs=""; base=""; serial=0; force=0; quick=0; export TIDY_ALL=0
# The macos job builds with the host's compiler: off a Mac it is a native build the tests were never meant for.
mac=""; [ "$(uname -s)" != Darwin ] || mac=macos
# flaky_report history.tsv: per job and test, first-attempt failures / runs of the job, how many passed alone on the
# rerun (load) and failed again (a race, or a real failure), and the median 1-minute load at the first failure.
flaky_report() {
    printf '%-11s %-36s %9s %6s %6s %5s\n' job test failed flaky fail load
    awk -F'\t' '
        { runs[$2]++; n = split($5, t, " ")
          for (i = 1; i <= n; i++) {
              split(t[i], f, ":"); k = $2 " " f[2]; hit[k]++; kind[k, f[1]]++; loads[k] = loads[k] " " f[3]
          } }
        END {
            for (k in hit) {
                split(k, jt, " "); m = split(loads[k], l, " ")
                for (i = 2; i <= m; i++)
                    for (j = i; j > 1 && l[j - 1] + 0 > l[j] + 0; j--) { x = l[j]; l[j] = l[j - 1]; l[j - 1] = x }
                printf "%-11s %-36s %4d/%-4d %6d %6d %5.2f\n", jt[1], jt[2], hit[k], runs[jt[1]], kind[k, "flaky"],
                    kind[k, "fail"], m % 2 ? l[(m + 1) / 2] : (l[m / 2] + l[m / 2 + 1]) / 2
            } }' "$1" | sort
}
while [ $# -gt 0 ]; do
    case $1 in
        --quick) jobs=shared,format,${mac:-linux}; quick=1 ;;
        --only) shift; jobs=${1:?--only needs a list of jobs} ;;
        --base) shift; base=${1:?--base needs a ref} ;;
        --tidy-all) TIDY_ALL=1 ;;
        --serial) serial=1 ;;
        --force) force=1 ;;
        --flaky) flaky_report "${2:-.scratch/checks/history.tsv}"; exit ;;
        *) echo "usage: tools/ci/run.sh [--quick] [--only job,job] [--base REF] [--tidy-all] [--serial] [--force]" >&2
            exit 2 ;;
    esac
    shift
done
[ -n "$jobs" ] || jobs=names,shared,format,tidy,${mac:+macos,}linux,sanitizers,tsan,fuzz,windows
[ -n "$base" ] || base=$(git merge-base HEAD origin/main)
renice -n 10 $$ >/dev/null
# One check run at a time on this machine, from any checkout of either repository (the other one's run.sh takes the
# same lock): runs side by side overload it and its timing tests miss their deadlines.
lock=${TMPDIR:-/tmp}/arkeyan-checks.lock
shown=""
until mkdir "$lock" 2>/dev/null; do
    owner=$(cat "$lock/owner" 2>/dev/null)
    # A run killed without its EXIT trap (kill -9, a restart) leaves its lock: taken over once its process is gone.
    if [ -n "$owner" ] && ! kill -0 "${owner%% *}" 2>/dev/null; then rm -rf "$lock"; continue; fi
    [ "$owner" = "$shown" ] || { shown=$owner; echo "waiting for the checks of ${owner#* } (pid ${owner%% *})" >&2; }
    sleep 5
done
echo "$$ $root" >"$lock/owner"
trap 'rm -rf "$lock"' EXIT
logs=$root/.scratch/checks
mkdir -p "$logs"
# Committed and uncommitted changes since the base, deleted files left out.
# In our other repositories (tools/repos.py), since the commit this one pinned at the base, or since their own origin/main
# when it pinned none.
ours=$(python3 -I -c 'import sys; sys.path.insert(0, "tools"); import repos
print("\n".join(path for _, path in repos.repositories()))' | tr -d '\r')
changed_in() { # folder base
    (git -C "$1" diff --name-only --diff-filter=d --ignore-submodules=all "$2"; git -C "$1" ls-files --others --exclude-standard) |
        sed "s|^|${3:-}|"
}
CHANGED=$({
    changed_in . "$base"
    for path in $ours; do
        pin=$(git ls-tree "$base" "$path" | awk '$2 == "commit" { print $3 }')
        changed_in "$path" "${pin:-$(git -C "$path" merge-base HEAD origin/main)}" "$path/"
    done
} | sort -u)
# files pathspec...: the tracked and untracked files those match, with their contents.
files() {
    git ls-files -s -- "$@"
    git diff HEAD --binary -- "$@"
    git ls-files --others --exclude-standard -- "$@"
    git ls-files -z --others --exclude-standard -- "$@" | xargs -0 git hash-object --
}
# What the jobs check; a job that passed on the same state is skipped. The docs change no result: *.md is left out,
# except the notices the builds ship.
state=$({
    for path in . $ours; do
        cd "$root/$path" || exit 1
        files . ':(exclude,glob)**/*.md'
    done
    cd "$root" || exit 1
    files ':(glob)**/THIRD_PARTY_NOTICES.md'
    git submodule status
    echo "$base $TIDY_ALL"
} | shasum | cut -c1-40)
export CHANGED # not before: a long list leaves xargs no room
# amd64 for every container job: the build runs XenosRecomp's dxc-bin (x86_64 only), and Wine runs x86_64 programs.
native=linux/amd64
# One volume per checkout and job keeps each build incremental; the compiler cache is one volume for every checkout.
key=$(printf '%s' "$root" | shasum | cut -c1-8)

# Each job volume is labelled with its checkout: those of a checkout since deleted are removed. The lock above keeps
# every other run out meanwhile.
prune_volumes() {
    local v
    for v in $(docker volume ls -q --filter label=arkeyan.root); do
        [ -d "$(docker volume inspect -f '{{index .Labels "arkeyan.root"}}' "$v")" ] || docker volume rm "$v" >/dev/null
    done
}

image() { # platform
    docker build -q --platform "$1" -t "arkeyan-checks-${1#linux/}" -f tools/ci/checks.Dockerfile tools/ci >/dev/null
}

container() { # job platform
    local image=arkeyan-checks-${2#linux/} seccomp=""
    # The tsan job turns ASLR off (job.sh), which Docker's default seccomp profile refuses.
    [ "$1" != tsan ] || seccomp="--security-opt seccomp=unconfined"
    docker volume create --label "arkeyan.root=$root" "arkeyan-checks-$key-$1" >/dev/null || return 1
    docker run --rm --init $seccomp --platform "$2" -e CHANGED -e TIDY_ALL -v "$root:/repo:ro" -v "arkeyan-checks-$key-$1:/work" \
        -v arkeyan-checks-ccache:/ccache "$image" /repo/tools/ci/job.sh "$1"
}

# No former project name outside tools/ci/naming_allow.txt (docs/naming.md); its unit test and the renamer's with it.
names() {
    python3 -I tools/ci/check_names.py && python3 -I tools/ci/check_names_test.py && python3 -I tools/rename_arkeyan_test.py
}

# The code Arkeyan Launcher keeps a copy of (tools/sync_launcher.sh) matches it, when its checkout is beside this one
# (LAUNCHER_DIR: another one, for a worktree whose sibling is not its pair).
shared() {
    local launcher=${LAUNCHER_DIR:-../Arkeyan-Launcher}
    [ -d "$launcher/src/shared" ] || { echo "no $launcher checkout: skipped"; return 0; }
    if [ $quick -eq 1 ]; then
        # --quick (pre-push, pull requests) only warns: a launcher checkout behind this branch must not stop a push.
        tools/sync_launcher.sh --check "$launcher" | sed 's/^/warning: /'
        return 0
    fi
    tools/sync_launcher.sh --check "$launcher"
}

macos() {
    # No ARKEYAN_WERROR: plume's Metal header and Mac-only unused code still warn (2026-11-15); linux and windows keep it.
    cmake -S . -B build-ci-macos -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DARKEYAN_WERROR=OFF -DARKEYAN_TESTS_ONLY=ON || return 1
    cmake --build build-ci-macos --parallel 4 || return 1
    ctest --test-dir build-ci-macos --output-on-failure --parallel 4 && return 0
    # The same lines as tools/ci/job.sh's rerun.
    local failed=build-ci-macos/Testing/Temporary/LastTestsFailed.log first again rc load t
    first=$(cut -d: -f2 "$failed" 2>/dev/null)
    [ -n "$first" ] || return 1
    load=$(uptime | sed -E 's/.*load averages?: *([0-9.]+).*/\1/')
    printf "first-fail: %s load=$load\n" $first
    rc=0
    ctest --test-dir build-ci-macos --output-on-failure --rerun-failed || rc=$?
    again=" "; [ $rc -eq 0 ] || again=" $(echo $(cut -d: -f2 "$failed")) "
    for t in $first; do
        case $again in *" $t "*) echo "fail: $t load=$load" ;; *) echo "flaky: $t load=$load" ;; esac
    done
    return $rc
}

# Parallel jobs would build the shared image at the same time: it is built once, first.
case ",$jobs," in
    *,format,* | *,tidy,* | *,linux,* | *,sanitizers,* | *,tsan,* | *,fuzz,* | *,windows,*)
        image $native >"$logs/image.log" 2>&1 ||
            { echo "error: image build failed: see $logs/image.log" >&2; exit 1; }
        prune_volumes ;;
esac
# run_job job command: the log, the result and, on a pass, the state it passed on.
run_job() {
    local start=$SECONDS result
    if $2 >"$logs/$1.log" 2>&1; then
        echo "$state" >"$logs/$1.pass"; result=PASS
    else
        rm -f "$logs/$1.pass"; result=FAIL
    fi
    echo "$result $((SECONDS - start))" >"$logs/$1.result"
}

# Background jobs ignore Ctrl-C in a script: stop the whole process group.
trap 'trap - TERM; kill -TERM 0; exit 130' INT TERM
names=(); pids=()
for job in ${jobs//,/ }; do
    case $job in
        macos) run=macos ;;
        names | shared) run=$job ;;
        format | tidy | linux | sanitizers | tsan | fuzz | windows) run="container $job $native" ;;
        *) echo "error: unknown job $job" >&2; exit 2 ;;
    esac
    rm -f "$logs/$job.result"
    names+=("$job")
    # names reads the docs too, and shared the other checkout, which the state leaves out: they always run (a second).
    if [ $force -eq 0 ] && [ "$job" != names ] && [ "$job" != shared ] &&
        [ "$(cat "$logs/$job.pass" 2>/dev/null)" = "$state" ]; then
        echo "SKIP 0" >"$logs/$job.result"
        pids+=("")
        continue
    fi
    run_job "$job" "$run" &
    pids+=($!)
    [ $serial -eq 0 ] || wait $!
done

failed=0
summary=""
for i in "${!names[@]}"; do
    job=${names[$i]}
    [ -z "${pids[$i]}" ] || wait "${pids[$i]}"
    read -r result took <"$logs/$job.result" || { result=FAIL; took=0; }
    case $result in
        SKIP) line=$(printf '%-11s SKIP (passed on this tree)' "$job") ;;
        *) line=$(printf '%-11s %s (%ss)' "$job" "$result" "$took") ;;
    esac
    echo "$line"
    summary+="$line"$'\n'
    [ "$job" != shared ] || grep -s '^warning: ' "$logs/$job.log" | sed 's/^/    /'
    if [ "$result" != SKIP ]; then
        grep -sE '^(flaky|fail): ' "$logs/$job.log" | sed 's/^/    /'
        printf '%s\t%s\t%s\t%s\t%s\n' "$(date +%Y-%m-%dT%H:%M)" "$job" "$(git rev-parse --short HEAD)" "$result" \
            "$(sed -nE 's/^(flaky|fail): ([^ ]+) load=([^ ]*)$/\1:\2:\3/p' "$logs/$job.log" | paste -sd' ' -)" \
            >>"$logs/history.tsv"
    fi
    [ "$result" = FAIL ] || continue
    failed=1
    tail -20 "$logs/$job.log" | sed 's/^/    /'
done
printf '%s' "$summary" >"$logs/summary.txt"
[ $failed -eq 0 ] && echo "all jobs passed" || echo "failed: see $logs/<job>.log"
exit $failed
