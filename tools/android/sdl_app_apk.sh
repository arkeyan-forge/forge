#!/bin/sh
# Packs an app around SDL's activity (in the image of tools/android/Dockerfile): SDL's Java classes, the app's own
# (<app folder>/src) and manifest (<app folder>/AndroidManifest.xml), and native libraries. Signed with a throwaway key
# made on each build: test apps only (tools/android/display_check/, tools/android/test_app/).
#
#   sh tools/android/sdl_app_apk.sh <app folder> <output .apk> <lib*.so>...
set -eu

sdl_java=$(cd "$(dirname "$0")/../.." && pwd)/thirdparty/SDL/android-project/app/src/main/java
app=$1
apk=$2
shift 2
w=$(mktemp -d)
trap 'rm -rf "$w"' EXIT
mkdir -p "$w/classes" "$w/dex" "$w/pack/lib/arm64-v8a"
# shellcheck disable=SC2046
javac -nowarn --release 11 -encoding utf-8 -classpath "$ANDROID_JAR" -d "$w/classes" "$sdl_java"/org/libsdl/app/*.java \
    $(find "$app/src" -name '*.java') 2> "$w/javac.log" || { cat "$w/javac.log"; exit 1; }
# shellcheck disable=SC2046
"$ANDROID_BUILD_TOOLS/d8" --min-api 28 --lib "$ANDROID_JAR" --output "$w/dex" $(find "$w/classes" -name '*.class')
"$ANDROID_BUILD_TOOLS/aapt2" link -o "$w/base.apk" -I "$ANDROID_JAR" --manifest "$app/AndroidManifest.xml"
cp "$w/dex/classes.dex" "$w/pack/"
cp "$@" "$w/pack/lib/arm64-v8a/"
(cd "$w/pack" && zip -q -r "$w/base.apk" classes.dex lib)
"$ANDROID_BUILD_TOOLS/zipalign" -f -P 16 4 "$w/base.apk" "$w/aligned.apk"
keytool -genkeypair -keystore "$w/test.jks" -storepass testtest -keypass testtest -alias test -keyalg RSA \
    -keysize 2048 -validity 365 -dname CN=test > /dev/null 2>&1
"$ANDROID_BUILD_TOOLS/apksigner" sign --ks "$w/test.jks" --ks-pass pass:testtest --out "$apk" "$w/aligned.apk"
echo "app: $apk ($(du -h "$apk" | cut -f1))"
