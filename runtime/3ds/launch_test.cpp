#include "launch.h"
#include <cstdio>
#include <cstdlib>

namespace fs = std::filesystem;
static void Set(const char* key, const fs::path& value)
{
#ifdef _WIN32
    _putenv_s(key, value.string().c_str());
#else
    setenv(key, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
}

int main()
{
    char program[] = "host", file[] = "other.cia";
    char* argv[] = { program, file };
    const bool paths = ctr::ResolveGamePath(1, argv, "installed") == "installed/game-files/game.3ds" &&
                       ctr::ResolveGamePath(2, argv, "installed") == "other.cia";
    const auto data = fs::current_path() / "synthetic-data", override = fs::current_path() / "synthetic-saves";
    Set("ARKEYAN_DATA", data);
    Set("ARKEYAN_SAVE_DIR", {});
    Set("ARKEYAN_PROFILE_DIR", {});
    const bool defaults = ctr::ResolveSavePath("ssa_3ds", 0x1234) == data / "SSA3DS/saves/3ds/0000000000001234" &&
                          ctr::ResolveSavePath("giants_3ds", 0x1234) == data / "Giants3DS/saves/3ds/0000000000001234";
    Set("ARKEYAN_SAVE_DIR", override);
    const bool saves = ctr::ResolveSavePath("ssa_3ds", 0x1234) == override / "3ds/0000000000001234";
    if (!paths || !defaults || !saves)
        fprintf(stderr, "launch paths failed\n");
    return paths && defaults && saves ? 0 : 1;
}
