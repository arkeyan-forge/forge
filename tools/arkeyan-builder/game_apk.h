// A game's APK on Android (docs/release/launcher/android.md, "The game's APK"): libgame.so, the kit's classes.dex
// (tools/android/game/), the manifest, signed with the key the launcher keeps on the device.
#pragma once

#include "apk_package.h"

#include <ctime>
#include <filesystem>
#include <string>

namespace arkeyan_builder
{
    struct GameApk
    {
        std::string id;          // game id: the package is org.arkeyan.game.<id>
        std::string label;       // the game's name
        std::string versionName; // the game's version (game.txt)
        uint32_t versionCode = 0;
        std::filesystem::path library;    // libgame.so
        std::filesystem::path classesDex; // the kit's android/classes.dex
        std::filesystem::path icon;       // a PNG, or none: Android's default icon
    };

    constexpr uint32_t GameApkMinSdk = 28;
    constexpr uint32_t GameApkTargetSdk = 36;

    std::string GameApkPackage(const std::string& id);
    // Minutes since 2025: Android installs an update only with a version code at least the installed one's, and a
    // rebuild with an older kit is still an update.
    uint32_t GameApkVersionCode(std::time_t now);
    apk::XmlElement GameApkManifest(const GameApk& game);
    // Throws std::runtime_error.
    void WriteGameApk(const GameApk& game, const std::filesystem::path& keyFile, const std::filesystem::path& out);
}
