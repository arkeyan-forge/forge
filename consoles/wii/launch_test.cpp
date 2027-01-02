#include "wii/launch.h"
#include "host/collection/datadir.h"
#include "host/env.h"
#include "host/launcher.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    int g_checks = 0, g_failures = 0;

    void Check(bool condition, int line)
    {
        ++g_checks;
        if (!condition)
        {
            fprintf(stderr, "FAIL line %d\n", line);
            ++g_failures;
        }
    }
#define CHECK(condition) Check((condition), __LINE__)

    void Set(const char* name, const std::string& value)
    {
#ifdef _WIN32
        _wputenv_s(datadir::FromText(name).c_str(), datadir::FromText(value).c_str());
#else
        setenv(name, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    void Unset(const char* name)
    {
#ifdef _WIN32
        _putenv_s(name, "");
#else
        unsetenv(name); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    struct Run
    {
        wii::LaunchPaths paths;
        std::string error;
        int code;
    };

    Run Resolve(std::vector<std::string> arguments = {})
    {
        std::vector<char*> argv{ const_cast<char*>("host") };
        for (auto& argument : arguments)
            argv.push_back(argument.data());
        Run run;
        run.code = wii::ResolveLaunchPaths(int(argv.size()), argv.data(), "racing", run.paths, run.error);
        return run;
    }

    void WriteConfig(const fs::path& path, const fs::path& disc)
    {
        CHECK(SaveLauncherConfig(datadir::Text(path),
            { { "racing", { { "iso", datadir::Text(disc) } } }, { "ssa", { { "iso", "unused.iso" } } } }));
    }
}

int main()
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("wii-launch-test-" + std::to_string(stamp));
    if (!fs::create_directory(root))
        return 1;
    Set("ARKEYAN_DATA", datadir::Text(root));
    for (const char* variable :
        { "ARKEYAN_SETTINGS", "ARKEYAN_LAUNCHER_INI", "ARKEYAN_SAVE_DIR", "ARKEYAN_PROFILE_DIR" })
        for (const std::string& name : arkeyanenv::AllNames(variable))
            if (!name.empty())
                Unset(name.c_str());

    const fs::path disc = root / "disc image.rvz", alternate = root / "other image.rvz";
    std::ofstream(disc).put('\0');
    std::ofstream(alternate).put('\0');
    WriteConfig(root / "launcher.ini", disc);
    Run run = Resolve();
    CHECK(run.code == 0 && run.error.empty() && run.paths.disc == disc);
    CHECK(run.paths.nand == root / "Racing" / "saves" / "nand");
    CHECK(run.paths.saves == root / "Racing" / "saves"); // backups and the running marker beside the NAND
    CHECK(fs::is_directory(run.paths.nand));
    std::ofstream(run.paths.nand / "retained").put('\0');
    CHECK(Resolve().code == 0 && fs::exists(run.paths.nand / "retained"));

    Set("ARKEYAN_PROFILE_DIR", datadir::Text(root / "profiles" / "second"));
    CHECK(Resolve().paths.nand == root / "profiles" / "second" / "Racing" / "saves" / "nand");
    Set("SSA_SAVE_DIR", datadir::Text(root / "legacy-save"));
    CHECK(Resolve().paths.nand == root / "legacy-save" / "nand");
    Set("ARKEYAN_SAVE_DIR", datadir::Text(root / "override-save"));
    CHECK(Resolve().paths.nand == root / "override-save" / "nand");
    Unset("SSA_SAVE_DIR");
    Set("ARKEYAN_SAVE_DIR", "");
    CHECK(Resolve().paths.nand == root / "profiles" / "second" / "Racing" / "saves" / "nand");
    Unset("ARKEYAN_SAVE_DIR");
    Unset("SSA_SAVE_DIR");
    Unset("ARKEYAN_PROFILE_DIR");

    WriteConfig(root / "launcher-override.ini", alternate);
    Set("SSA_LAUNCHER_INI", datadir::Text(root / "launcher-override.ini"));
    CHECK(Resolve().paths.disc == alternate);
    Set("ARKEYAN_LAUNCHER_INI", datadir::Text(root / "launcher.ini"));
    CHECK(Resolve().paths.disc == disc);
    Set("SSA_SETTINGS", datadir::Text(root / "launcher-override.ini"));
    CHECK(Resolve().paths.disc == alternate);
    Set("ARKEYAN_SETTINGS", datadir::Text(root / "launcher.ini"));
    CHECK(Resolve().paths.disc == disc);
    Set("ARKEYAN_GAMES_DIR", datadir::Text(root / "installed"));
    CHECK(Resolve().paths.nand == root / "Racing" / "saves" / "nand");

    Set("ARKEYAN_SETTINGS", datadir::Text(root / "missing.ini"));
    Set("ARKEYAN_SAVE_DIR", datadir::Text(root / "not-created"));
    run = Resolve();
    CHECK(run.code == 1);
    CHECK(run.error == "[wii] disc image missing: start from the launcher or pass <disc.rvz> <NAND folder>");
    CHECK(run.error.find('\n') == std::string::npos);
    CHECK(!fs::exists(root / "not-created"));
    run = Resolve({ datadir::Text(alternate), datadir::Text(root / "explicit-nand") });
    CHECK(run.code == 0 && run.paths.disc == alternate && run.paths.nand == root / "explicit-nand");
    CHECK(fs::is_directory(run.paths.nand));
    CHECK(run.paths.saves.empty()); // a NAND given by hand gets no backups
    WriteConfig(root / "launcher.ini", disc);
    Set("ARKEYAN_SETTINGS", datadir::Text(root / "launcher.ini"));
    run = Resolve({ datadir::Text(alternate), datadir::Text(root / "explicit-nand") });
    CHECK(run.code == 0 && run.paths.disc == alternate && run.paths.nand == root / "explicit-nand");
    CHECK(Resolve({ datadir::Text(root / "missing.rvz"), datadir::Text(root / "unused-nand") }).code == 1);
    CHECK(!fs::exists(root / "unused-nand"));
    WriteConfig(root / "launcher.ini", root / "moved.rvz");
    CHECK(Resolve().code == 1);
    WriteConfig(root / "launcher.ini", root);
    CHECK(Resolve().code == 1);
#ifndef _WIN32
    Set("ARKEYAN_SETTINGS", "");
    CHECK(Resolve().code == 1);
#endif
    CHECK(Resolve({ datadir::Text(disc) }).code == 2);
    CHECK(Resolve({ "one", "two", "three" }).code == 2);
    std::ofstream(root / "blocked").put('\0');
    run = Resolve({ datadir::Text(disc), datadir::Text(root / "blocked" / "nand") });
    CHECK(run.code == 1 && run.error == "[wii] the NAND folder could not be made");

    fs::remove_all(root);
    printf("wii launch test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
