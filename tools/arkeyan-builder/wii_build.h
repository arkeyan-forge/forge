#pragma once

#include "game_config.h"
#include <functional>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace arkeyan_builder
{
    using WiiFileReader = std::function<std::vector<uint8_t>(const std::string&)>;

    bool PrepareWiiDisc(
        const Game& game, const std::filesystem::path& work, const std::string& discStamp, const WiiFileReader& read);
    std::filesystem::path TranslationPath(const std::filesystem::path& root, const std::string& relative);
    void StageWiiTranslation(const std::filesystem::path& work, const std::filesystem::path& root,
        const std::string& input, const std::string& output);
    std::string WiiTranslationInventory(const std::filesystem::path& folder);
}
