// Checks that a crash report reaches the copy of the log on the terminal, the one the launcher keeps, and not the log
// file alone: this program starts itself, crashes, and compares the two.
// usage: ArkeyanLogTest
#include "env.h"
#include "host/log.h"
#include "platform/platform.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

static std::string Read(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}

int main(int argc, char** argv)
{
    if (argc > 1)
    {
        LogInit();
        PlatformInstallFaultHandler(
            [](const char* description, const void*) {
                for (int i = 0; i < 2000; i++)
                    fprintf(stderr, "[crash] %s, line %d of the report\n", description, i);
            },
            LogFinish);
        abort();
    }
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "arkeyan-log-test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const std::filesystem::path log = folder / "game.log", copy = folder / "copy.log";
#ifdef _WIN32
    _putenv_s("ARKEYAN_LOG", log.string().c_str());
    // cmd takes the first and last quotes away
    const std::string command = "\"\"" + std::string(argv[0]) + "\" crash 2> \"" + copy.string() + "\"\"";
#else
    setenv("ARKEYAN_LOG", log.string().c_str(), 1);
    const std::string command = "\"" + std::string(argv[0]) + "\" crash 2> \"" + copy.string() + "\"";
#endif
    const int code = std::system(command.c_str());
    const std::string written = Read(log), copied = Read(copy);
    std::filesystem::remove_all(folder);
    if (code == 0 || written.find("line 1999 of the report") == std::string::npos || copied != written)
    {
        fprintf(
            stderr, "FAIL: exit code %d, %zu bytes in the log, %zu in its copy\n", code, written.size(), copied.size());
        return 1;
    }
    printf("ArkeyanLogTest: all passed (%zu bytes)\n", written.size());
    return 0;
}
