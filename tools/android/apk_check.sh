#!/bin/sh
# Checks the game's APK as written by Arkeyan-Builder's own writer (tools/arkeyan-builder/game_apk.h) with the
# Android SDK's tools, in the image of tools/android/Dockerfile: apksigner verifies the v2 and v3 signatures, aapt2
# reads the binary manifest and the icon's resource table, zipalign checks the alignment (16 KB for the library).
#
#   tools/android/apk_check.sh [ArkeyanApkTest]   (default: build/tools/arkeyan-builder/ArkeyanApkTest, a host build)
set -eu

root=$(cd "$(dirname "$0")/../.." && pwd)
test=${1:-$root/build/tools/arkeyan-builder/ArkeyanApkTest}
out=$root/dist/apk-check
rm -rf "${out:?}"
mkdir -p "$out"
"$test" "$out/scratch" "$out/sample.apk"
docker build -q -t arkeyan-android -f "$root/tools/android/Dockerfile" "$root/tools/android" > /dev/null
docker run --rm -v "$out:/apk:ro" arkeyan-android sh -c '
    set -eu
    "$ANDROID_BUILD_TOOLS/apksigner" verify -v --min-sdk-version 24 /apk/sample.apk > /tmp/verify.txt
    grep -q "Verified using v2 scheme (APK Signature Scheme v2): true" /tmp/verify.txt
    grep -q "Verified using v3 scheme (APK Signature Scheme v3): true" /tmp/verify.txt
    "$ANDROID_BUILD_TOOLS/aapt2" dump badging /apk/sample.apk > /tmp/badging.txt
    grep -q "^package: name=.org.arkeyan.game.ssa." /tmp/badging.txt
    grep -q "^launchable-activity: name=.org.arkeyan.game.StartActivity." /tmp/badging.txt
    grep -q "^native-code: .arm64-v8a." /tmp/badging.txt
    grep -q "^application-icon-640:.res/mipmap-xxxhdpi-v4/icon.png." /tmp/badging.txt
    "$ANDROID_BUILD_TOOLS/zipalign" -c -P 16 4 /apk/sample.apk
    echo "apk check: v2 and v3 verify, manifest and icon read, aligned"'
