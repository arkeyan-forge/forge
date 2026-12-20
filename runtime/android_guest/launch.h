#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace android
{
    struct LaunchPaths
    {
        std::filesystem::path image; // the translation's image.bin
        std::filesystem::path obb;
        std::filesystem::path assets;
        std::filesystem::path storage; // stands for the device's
        // The saves folder the storage is in, for an installed game: where its running marker goes (save_backup.h).
        // Empty for a storage given by hand.
        std::filesystem::path saves;
    };

    // Without arguments, the game as Arkeyan-Builder installs it, beside the program in `folder`; else
    // <image.bin> <OBB file> <assets folder> <data folder>. 0, or the process' exit code with `error`.
    int ResolveLaunchPaths(int argc, char** argv, std::string_view game, const std::filesystem::path& folder,
        LaunchPaths& paths, std::string& error);
}
