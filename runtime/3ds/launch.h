#pragma once
#include <cstdint>
#include <filesystem>
#include <string_view>
namespace ctr
{
    std::filesystem::path ResolveGamePath(int argc, char** argv, const std::filesystem::path& folder);
    std::filesystem::path ResolveSavePath(std::string_view game, uint64_t program);
}
