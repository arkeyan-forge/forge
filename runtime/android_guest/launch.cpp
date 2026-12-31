#include "launch.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include <algorithm>
#include <charconv>
#include <system_error>

namespace android
{
    namespace fs = std::filesystem;

    int ResolveLaunchPaths(
        int argc, char** argv, std::string_view game, const fs::path& folder, LaunchPaths& paths, std::string& error)
    {
        paths = {};
        error.clear();
        std::error_code status;
        if (argc >= 5)
        {
            paths.image = datadir::FromText(argv[1]);
            paths.obb = datadir::FromText(argv[2]);
            paths.assets = datadir::FromText(argv[3]);
            paths.storage = datadir::FromText(argv[4]);
        }
        else if (argc != 1)
        {
            error = "usage: <host> [<image.bin> <OBB file> <assets folder> <data folder> [seconds]]";
            return 2;
        }
        else
        {
            const fs::path files = folder / "game-files";
            paths.image = folder / "game-image.bin";
            paths.assets = files / "assets";
            for (const auto& entry : fs::directory_iterator(files, status))
                if (entry.path().extension() == ".obb")
                    paths.obb = entry.path();
            paths.saves = savebackup::Root(game);
            if (paths.saves.empty())
            {
                error = "no saves folder: set ARKEYAN_SAVE_DIR";
                return 1;
            }
            paths.storage = paths.saves / "device";
        }
        if (!fs::is_regular_file(paths.image, status) || !fs::is_regular_file(paths.obb, status))
        {
            error = "the game's files are missing: install the game again";
            return 1;
        }
        fs::create_directories(paths.storage, status);
        if (!fs::is_directory(paths.storage, status))
        {
            error = "the saves folder could not be made";
            return 1;
        }
        return 0;
    }

    Settings ReadSettings(const std::map<std::string, std::map<std::string, std::string>>& config,
        const std::string& game, const std::string& language, std::span<const char* const> languages)
    {
        auto value = [&](const std::string& section, const char* key) {
            const auto found = config.find(section);
            if (found == config.end())
                return std::string();
            const auto entry = found->second.find(key);
            return entry != found->second.end() ? entry->second : std::string();
        };
        Settings settings;
        const std::string volume = value(game + ".audio", "volume");
        int percent = 0;
        const auto [end, error] = std::from_chars(volume.data(), volume.data() + volume.size(), percent);
        if (error == std::errc() && end == volume.data() + volume.size() && percent >= 0 && percent <= 100)
            settings.volume = percent;
        const std::string fullscreen = value(game + ".video", "fullscreen");
        settings.fullscreen = fullscreen == "1" || fullscreen == "true";
        if (value(game + ".video", "fps_limit") == "60")
            settings.frameRate = 60;
        settings.keepRealCopies = value("portal", "keep_real_copies") == "1";
        const std::string wanted = !language.empty() ? language : value(game, "language");
        if (std::find(languages.begin(), languages.end(), wanted) != languages.end())
            settings.language = wanted;
        return settings;
    }
}
