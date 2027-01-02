#!/bin/sh
# Checks the runtime on an arm64 Android device or emulator over adb (docs/release/launcher/android.md), from what
# tools/android/build.sh tests made in dist/:
#
#   tools/android/runtime_test.sh [tests] [display]      (default: both)
#
#   tests    the runtime's host tests (dist/arkeyan-android-tests/), each run in adb's shell, or in the test app
#            (dist/arkeyan-test-app.apk) for those that need SDL's Java side; a test that fails runs once more, alone,
#            at the end
#   display  the runtime-only build (dist/arkeyan-display-check.apk): SDL's activity starts it, it writes the game log
#            in the app's storage, opens its window and presents through Vulkan for 5 seconds; the log must show the
#            [device] lines, a swapchain output and "[check] PASS"
#
# ADB (default: adb on PATH), ANDROID_SERIAL (adb's own) for one device of several. Exit 0 when every check passed.
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
adb=${ADB:-adb}
steps=${*:-tests display}
failed=0

tests() {
    t=$root/dist/arkeyan-android-tests
    [ -f "$t/tests.txt" ] || { echo "FAIL no $t/tests.txt (tools/android/build.sh tests)" >&2; exit 1; }
    d=/data/local/tmp/arkeyan-tests
    app=org.arkeyan.testapp
    $adb shell rm -rf $d
    $adb push "$t" $d > /dev/null
    $adb shell "chmod 755 $d/*"
    $adb uninstall $app > /dev/null 2>&1 || :
    $adb install "$root/dist/arkeyan-test-app.apk" > /dev/null
    sep=$(printf '\037')
    rm -f "$t/failed.txt" "$t/again.txt"
    passed=0
    skipped=0
    count=0
    while IFS="$sep" read -r name env timeout skip mode command; do
        count=$((count + 1))
        run "$name" "$env" "$timeout" "$mode" "$command"
        if [ "$code" = 0 ]; then
            passed=$((passed + 1))
        elif [ -n "$skip" ] && [ "$code" = "$skip" ]; then
            skipped=$((skipped + 1))
            echo "skipped: $name"
        else
            printf '%s\n' "$name$sep$env$sep$timeout$sep$skip$sep$mode$sep$command" >> "$t/again.txt"
        fi
    done < "$t/tests.txt"
    [ ! -f "$t/again.txt" ] || while IFS="$sep" read -r name env timeout skip mode command; do
        run "$name" "$env" "$timeout" "$mode" "$command"
        if [ "$code" = 0 ]; then
            passed=$((passed + 1))
            echo "passed again, alone: $name"
        else
            echo "FAIL $name ($mode, exit ${code:-none}):"
            printf '%s\n' "$output" | tail -15
            echo "$name" >> "$t/failed.txt"
        fi
    done < "$t/again.txt"
    rm -f "$t/again.txt"
    if [ -f "$t/failed.txt" ]; then
        echo "tests: $(wc -l < "$t/failed.txt" | tr -d ' ') of $count failed"
        rm -f "$t/failed.txt"
        failed=1
    else
        echo "tests: $passed of $count passed, $skipped skipped"
    fi
}

# name env timeout mode command: sets code (the exit code, empty when the test never ended) and output.
run() {
    if [ "$4" = shell ]; then
        # The code is read from the output: adb's own exit status is not the command's on every version.
        code=$($adb shell -n "cd $d && mkdir -p out tmp/$1 && HOME=$d/tmp/$1 TMPDIR=$d/tmp/$1 $2 timeout $3 $5 \
            > out/$1.txt 2>&1; echo status=\$?" | tr -d '\r' | sed -n 's/^status=//p')
        output=$($adb shell -n cat "$d/out/$1.txt" | tr -d '\r')
        return
    fi
    # The test app: one process a test, started with the program's library, its arguments and its environment.
    program=${5%% *}
    program=${program#./}
    args=$(printf '%s' "$5" | cut -s -d ' ' -f 2- | tr ' ' ',')
    $adb shell -n am force-stop $app
    $adb shell -n run-as $app rm -f "files/out/$program.txt" "files/out/$program.status"
    # shellcheck disable=SC2086 # the optional arguments are words
    $adb shell -n am start -n $app/.TestActivity --es test "$program" ${args:+--esa args "$args"} \
        ${2:+--esa env "$(printf '%s' "$2" | tr ' ' ',')"} > /dev/null
    code=""
    waited=0
    while [ -z "$code" ] && [ $waited -lt "$3" ]; do
        sleep 1
        waited=$((waited + 1))
        code=$($adb shell -n run-as $app cat "files/out/$program.status" 2> /dev/null | tr -d '\r')
    done
    # The process writes out stdout when it exits.
    while [ $waited -lt "$3" ] && [ -n "$($adb shell -n pidof $app | tr -d '\r')" ]; do
        sleep 1
        waited=$((waited + 1))
    done
    $adb shell -n am force-stop $app
    output=$($adb shell -n run-as $app cat "files/out/$program.txt" 2> /dev/null | tr -d '\r')
}

display() {
    apk=$root/dist/arkeyan-display-check.apk
    pkg=org.arkeyan.displaycheck
    [ -f "$apk" ] || { echo "FAIL no $apk (tools/android/build.sh tests)" >&2; exit 1; }
    # Each build signs with a new key: no update over the last one. Uninstalling also clears its data, the old log.
    $adb uninstall $pkg > /dev/null 2>&1 || :
    $adb install "$apk" > /dev/null
    $adb shell am start -n $pkg/.DisplayCheckActivity --es seconds 5 > /dev/null
    # The log is wherever the runtime put its data root: the app's folder on the shared storage (adb's shell reads it,
    # run-as cannot), else its internal one (run-as only).
    external=/storage/emulated/0/Android/data/$pkg/files
    read_log() { if [ "$where" = external ]; then $adb shell cat "$log"; else $adb shell run-as $pkg cat "$log"; fi; }
    log=""
    where=""
    result=""
    tries=0
    while [ -z "$result" ] && [ $tries -lt 60 ]; do
        sleep 2
        tries=$((tries + 1))
        if [ -z "$log" ]; then
            log=$($adb shell find $external -name '*.log' 2> /dev/null | tr -d '\r' | head -1)
            where=external
            [ -n "$log" ] || { log=$($adb shell run-as $pkg find files -name '*.log' 2> /dev/null | tr -d '\r' | head -1);
                where=internal; }
        fi
        [ -z "$log" ] || result=$(read_log | tr -d '\r' | grep '^\[check\]' || :)
    done
    [ -n "$log" ] || { echo "FAIL display: no game log after 2 minutes"; $adb logcat -d -s SDL:V DEBUG:V | tail -30; failed=1; return; }
    read_log | tr -d '\r' > "$root/dist/arkeyan-display-check.log"
    echo "display: log $log ($where storage)"
    grep -E '^\[(system|device|display|gpu|check)\]' "$root/dist/arkeyan-display-check.log"
    ok=1
    grep -q '^\[device\] SoC ' "$root/dist/arkeyan-display-check.log" || { echo "FAIL display: no [device] lines"; ok=0; }
    grep -q '^\[gpu\] Vulkan on .*, swapchain output' "$root/dist/arkeyan-display-check.log" ||
        { echo "FAIL display: no Vulkan swapchain"; ok=0; }
    case $result in "[check] PASS"*) ;; *) echo "FAIL display: ${result:-no [check] line}"; ok=0 ;; esac
    [ $ok = 1 ] && echo "display: PASS" || failed=1
}

for step in $steps; do
    case $step in
        tests | display) $step ;;
        *) echo "usage: tools/android/runtime_test.sh [tests] [display]" >&2; exit 2 ;;
    esac
done
[ $failed = 0 ] && echo PASS || { echo FAIL; exit 1; }
