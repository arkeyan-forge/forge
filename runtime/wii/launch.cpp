#include "launch.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include "host/launcher.h"
#include <system_error>

namespace wii
{
    int ResolveLaunchPaths(int argc, char** argv, std::string_view game, LaunchPaths& paths, std::string& error)
    {
        paths = {};
        error.clear();
        if (argc != 1 && argc != 3)
        {
            error = "[wii] usage: <host> [<disc.rvz> <NAND folder>]";
            return 2;
        }
        if (argc == 3)
        {
            paths.disc = datadir::FromText(argv[1]);
            paths.nand = datadir::FromText(argv[2]);
        }
        else
        {
            const LauncherConfig config = LoadLauncherConfig(LauncherConfigPath());
            if (const auto section = config.find(std::string(game)); section != config.end())
                if (const auto iso = section->second.find("iso"); iso != section->second.end())
                    paths.disc = datadir::FromText(iso->second);
            paths.saves = savebackup::Root(game);
            if (!paths.saves.empty())
                paths.nand = paths.saves / "nand";
        }
        std::error_code status;
        if (paths.disc.empty() || !std::filesystem::is_regular_file(paths.disc, status))
        {
            error = "[wii] disc image missing: start from the launcher or pass <disc.rvz> <NAND folder>";
            return 1;
        }
        if (paths.nand.empty())
        {
            error = "[wii] no NAND folder: set ARKEYAN_SAVE_DIR or pass <disc.rvz> <NAND folder>";
            return 1;
        }
        std::filesystem::create_directories(paths.nand, status);
        if (status)
        {
            error = "[wii] the NAND folder could not be made";
            return 1;
        }
        return 0;
    }
}
