#include "launch.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include <cstdio>
namespace ctr
{
    std::filesystem::path ResolveGamePath(int argc, char** argv, const std::filesystem::path& folder)
    {
        return argc == 2 ? datadir::FromText(argv[1]) : folder / "game-files" / "game.3ds";
    }
    std::filesystem::path ResolveSavePath(std::string_view game, uint64_t program)
    {
        char id[17];
        snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(program));
        return savebackup::Root(game) / "3ds" / id;
    }
}
