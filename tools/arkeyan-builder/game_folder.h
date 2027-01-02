#pragma once
#include <filesystem>
#include <stdexcept>
#include <string>

// For the tests: the folder of a game in the source tree, games/<repository>/<id>.
inline std::filesystem::path GameFolder(const std::filesystem::path& root, const std::string& id)
{
    for (const auto& repository : std::filesystem::directory_iterator(root / "games"))
        if (std::filesystem::exists(repository.path() / id / "game.txt"))
            return repository.path() / id;
    throw std::runtime_error("no games/*/" + id);
}
