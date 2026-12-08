#!/bin/sh
# Builds a game's APK on an Android device and starts it (docs/release/launcher/android.md, "The game's APK"):
# ArkeyanApkTest, built for the device, packs the runtime-only build (libdisplaycheck.so) as libgame.so with the kit's
# classes.dex and signs it there; the device installs it, all files access is granted as a player would, and the start
# activity hands over to SDL's, which loads libgame.so from the APK: its log in the shared Arkeyan folder must end with
# "[check] PASS". Needs `tools/android/build.sh apk` (dist/arkeyan-apk-device/).
#
#   tools/android/apk_device_test.sh [adb serial]
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
files=$root/dist/arkeyan-apk-device
adb=${ADB:-adb}
[ $# -eq 0 ] || adb="$adb -s $1"
package=org.arkeyan.game.ssa
dir=/data/local/tmp/arkeyan-apk
log=/sdcard/Arkeyan/SSA/Arkeyan.log

$adb shell "rm -rf $dir && mkdir -p $dir"
for f in ArkeyanApkTest libgame.so classes.dex; do
    $adb push "$files/$f" "$dir/$f" > /dev/null
done
$adb shell "chmod 755 $dir/ArkeyanApkTest && $dir/ArkeyanApkTest $dir/scratch $dir/game.apk $dir/libgame.so $dir/classes.dex"
$adb uninstall "$package" > /dev/null 2>&1 || true
$adb shell pm install "$dir/game.apk"
$adb shell appops set "$package" MANAGE_EXTERNAL_STORAGE allow
$adb shell rm -f "$log"
$adb shell am start -W -n "$package/org.arkeyan.game.StartActivity" > /dev/null
for _ in $(seq 1 30); do
    if $adb shell cat "$log" 2> /dev/null | grep -q '^\[check\] '; then
        break
    fi
    sleep 1
done
$adb shell cat "$log" 2> /dev/null | grep -E '^\[(device|gpu|check)\]' || true
$adb shell dumpsys package "$package" | grep -E 'versionCode|flags=' | head -3
if $adb shell cat "$log" 2> /dev/null | grep -q '^\[check\] PASS'; then
    echo "apk device test: PASS (built and signed on the device, installed, libgame.so loaded from the APK)"
else
    echo "apk device test: FAIL (no [check] PASS in $log)" >&2
    exit 1
fi
