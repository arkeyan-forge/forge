#!/bin/sh
# Packs the toolchain test app (in the image of tools/android/Dockerfile): the Java activity, the toolchain's lib*.so
# and the Android kit as an asset. Signed with a throwaway key made on each build: a test app only.
#
#   sh tools/android/toolchain_test/build_apk.sh <folder of the lib*.so> <output .apk> <kit .zip>
set -eu

here=$(cd "$(dirname "$0")" && pwd)
libs=$1
apk=$2
kit_zip=$3
[ -f "$kit_zip" ] || { echo "error: no $kit_zip (tools/android/build.sh kit)" >&2; exit 1; }
w=$(mktemp -d)
trap 'rm -rf "$w"' EXIT
mkdir -p "$w/classes" "$w/dex" "$w/pack/lib/arm64-v8a" "$w/assets"
javac --release 11 -classpath "$ANDROID_JAR" -d "$w/classes" "$here"/src/org/arkeyan/toolchaintest/*.java
"$ANDROID_BUILD_TOOLS/d8" --min-api 28 --lib "$ANDROID_JAR" --output "$w/dex" $(find "$w/classes" -name '*.class')
cp "$kit_zip" "$w/assets/kit.zip"
"$ANDROID_BUILD_TOOLS/aapt2" link -o "$w/base.apk" -I "$ANDROID_JAR" --manifest "$here/AndroidManifest.xml" \
    -A "$w/assets" -0 zip
cp "$w/dex/classes.dex" "$w/pack/"
cp "$libs"/lib*.so "$w/pack/lib/arm64-v8a/"
(cd "$w/pack" && zip -q -r "$w/base.apk" classes.dex lib)
"$ANDROID_BUILD_TOOLS/zipalign" -f -P 16 4 "$w/base.apk" "$w/aligned.apk"
keytool -genkeypair -keystore "$w/test.jks" -storepass testtest -keypass testtest -alias test -keyalg RSA \
    -keysize 2048 -validity 365 -dname CN=test > /dev/null 2>&1
"$ANDROID_BUILD_TOOLS/apksigner" sign --ks "$w/test.jks" --ks-pass pass:testtest --out "$apk" "$w/aligned.apk"
echo "app: $apk ($(du -h "$apk" | cut -f1))"
