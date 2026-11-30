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
    };

    int ResolveLaunchPaths(int argc, char** argv, std::string_view game, LaunchPaths& paths, std::string& error);
}
