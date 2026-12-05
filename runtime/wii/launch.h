#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace wii
{
    struct LaunchPaths
    {
        std::filesystem::path disc;
        std::filesystem::path nand;
        // The saves folder the NAND is in, when the launcher starts the game: where its backups and running marker go
        // (save_backup.h). Empty for a NAND given by hand.
        std::filesystem::path saves;
    };

    int ResolveLaunchPaths(int argc, char** argv, std::string_view game, LaunchPaths& paths, std::string& error);
}
