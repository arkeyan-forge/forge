// An Android game's files as the player has them: an .xapk (a zip of the APK and its OBB), or the .apk with the .obb
// beside it. Errors are std::runtime_error, worded for the player.
#pragma once

#include "game_config.h"
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace arkeyan_builder
{
    // By its name's end, in any case.
    bool IsAndroidPackage(const std::filesystem::path& file);

    // The SHA-256 of `file`, or of each APK in an .xapk, which are unpacked in `scratch` for that and deleted.
    std::vector<std::string> ApkHashes(const std::filesystem::path& file, const std::filesystem::path& scratch);

    // The player's OBB, to read: the one beside the .apk, or the .xapk's, unpacked in `scratch`. Throws when there is none.
    std::filesystem::path AndroidData(
        const Game& game, const std::filesystem::path& input, const std::filesystem::path& scratch);

    // Checks the player's files against game.txt, then puts the code and the icon in work/disc (game.so, icon.png) and
    // what the game reads in `files` (assets/, the OBB). False when `stamp`, which names the player's file, says that it
    // is done already.
    bool PrepareAndroidPackage(const Game& game, const std::filesystem::path& input, const std::filesystem::path& work,
        const std::filesystem::path& files, const std::string& stamp,
        const std::function<void(uint64_t, uint64_t)>& progress);
}
