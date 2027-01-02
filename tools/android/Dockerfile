# Builds the Android toolchain and kit (tools/android/build.sh): clang, lld, Arkeyan-Builder and XenonRecomp for arm64
# Android, and the kit's sysroot. The NDK's compiler runs only on x86-64 Linux, so the image is amd64 on any machine
# (emulated on Apple Silicon). The project is mounted at /src and the build dependencies at /deps, never copied in.
# The SDK's build tools and android.jar build the toolchain test app (tools/android/toolchain_test/).
FROM --platform=linux/amd64 ubuntu:24.04@sha256:168a88cc61bdd95c8f871e3903d4e0a525e340c2b28a70dadd6d1503ecc7c391

ENV DEBIAN_FRONTEND=noninteractive
ARG NDK=r30
ARG NDK_SHA256=753611f410d002cfcd3f3dc2ef49aad532089d3180b436c060a90bf0fcb64df2
ARG BUILD_TOOLS=37.0.0
ARG BUILD_TOOLS_ZIP=build-tools_r37_linux.zip
ARG BUILD_TOOLS_SHA256=01af179347cbcd9c208b7f8171f7b21f6dd1d2f85bcd15e88caa51d5d7b86060
ARG PLATFORM=android-36
ARG PLATFORM_ZIP=platform-36_r02.zip
ARG PLATFORM_SHA256=37607369a28c5b640b3a7998868d45898ebcb777565a0e85f9acf36f29631d2e

RUN set -eu; \
    apt-get update; \
    apt-get install -y --no-install-recommends \
        cmake ninja-build make pkg-config git python3 perl curl xz-utils unzip zip ca-certificates file rsync ccache \
        g++ nasm openjdk-21-jdk-headless; \
    rm -rf /var/lib/apt/lists/*; \
    get() { curl -fsSL --retry 3 -o "/tmp/$1" "https://dl.google.com/android/repository/$1"; \
        echo "$2  /tmp/$1" | sha256sum -c -; }; \
    get "android-ndk-$NDK-linux.zip" "$NDK_SHA256"; \
    unzip -q "/tmp/android-ndk-$NDK-linux.zip" -d /opt; mv "/opt/android-ndk-$NDK" /opt/android-ndk; \
    get "$BUILD_TOOLS_ZIP" "$BUILD_TOOLS_SHA256"; \
    mkdir -p /opt/android-sdk/build-tools /opt/android-sdk/platforms; \
    unzip -q "/tmp/$BUILD_TOOLS_ZIP" -d /tmp/bt; mv /tmp/bt/* "/opt/android-sdk/build-tools/$BUILD_TOOLS"; \
    get "$PLATFORM_ZIP" "$PLATFORM_SHA256"; \
    unzip -q "/tmp/$PLATFORM_ZIP" -d /tmp/pf; mv /tmp/pf/* "/opt/android-sdk/platforms/$PLATFORM"; \
    rm -rf /tmp/*.zip /tmp/bt /tmp/pf

ENV ANDROID_NDK=/opt/android-ndk ANDROID_BUILD_TOOLS=/opt/android-sdk/build-tools/$BUILD_TOOLS \
    ANDROID_JAR=/opt/android-sdk/platforms/$PLATFORM/android.jar
# The build runs as the caller's user; the configure step runs git apply in the mounted submodules.
RUN git config --system --add safe.directory '*'
ENV HOME=/tmp
WORKDIR /src
