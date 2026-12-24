#pragma once
#include "game_config.h"

namespace arkeyan_builder
{
    bool IsCtrPackage(const std::filesystem::path& file);
    const Game* IdentifyCtr(const std::vector<Game>& games, const std::filesystem::path& input);
    bool PrepareCtrPackage(const Game& game, const std::filesystem::path& input, const std::filesystem::path& work,
        const std::filesystem::path& files, const std::string& stamp);
}
