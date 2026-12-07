#!/bin/sh
# Checks the Android toolchain on a device or emulator over adb: installs the toolchain test app
# (dist/arkeyan-toolchain-test.apk, tools/android/build.sh app), which compiles and links a C++ program and a shared
# library with clang and lld from its native library folder, then runs that program in adb's shell (an app may not run
# it) and checks its output.
#
#   tools/android/toolchain_test.sh [adb serial]
#
# ADB (default: adb on PATH). Exit 0 when every check passed.
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
adb=${ADB:-adb}
[ -z "${1:-}" ] || adb="$adb -s $1"
apk=$root/dist/arkeyan-toolchain-test.apk
pkg=org.arkeyan.toolchaintest
[ -f "$apk" ] || { echo "FAIL no $apk (tools/android/build.sh)" >&2; exit 1; }

$adb wait-for-device
$adb install -r -g "$apk" > /dev/null
$adb shell am force-stop $pkg
$adb shell run-as $pkg rm -rf files/work
$adb logcat -c
$adb shell am start -n $pkg/.MainActivity > /dev/null
result=""
tries=0
while [ -z "$result" ] && [ $tries -lt 900 ]; do
    sleep 2
    tries=$((tries + 1))
    result=$($adb logcat -d -s ArkeyanToolchainTest:I | grep -o 'RESULT .*' | tail -1 || :)
done
$adb logcat -d -s ArkeyanToolchainTest:I | sed -n 's/.*ArkeyanToolchainTest: //p'
[ "$result" = "RESULT PASS" ] || { echo "FAIL the app reported: ${result:-nothing after 30 minutes}"; exit 1; }

# The program the app linked, run where a shell may run programs.
$adb shell "run-as $pkg cat files/work/hello > /data/local/tmp/arkeyan-hello && chmod 755 /data/local/tmp/arkeyan-hello"
out=$($adb shell /data/local/tmp/arkeyan-hello | tr -d '\r')
$adb shell rm -f /data/local/tmp/arkeyan-hello
echo "program output: $out"
[ "$out" = "caught hello ok 60 1" ] || { echo "FAIL the linked program printed: $out"; exit 1; }
echo "PASS"
