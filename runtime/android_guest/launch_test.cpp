// Where an installed Android game finds its files, in a scratch folder: ./ArkeyanAndroidLaunchTest <folder>
#include "launch.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    int g_failures = 0;
    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL %s\n", what);
        }
    }

    void SetSaves(const fs::path& folder)
    {
#ifdef _WIN32
        _putenv_s("ARKEYAN_SAVE_DIR", folder.string().c_str());
#else
        setenv("ARKEYAN_SAVE_DIR", folder.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    int Resolve(std::vector<std::string> arguments, const fs::path& folder, android::LaunchPaths& paths)
    {
        std::string program = "host", error;
        std::vector<char*> argv{ program.data() };
        for (std::string& argument : arguments)
            argv.push_back(argument.data());
        const int code = android::ResolveLaunchPaths(int(argv.size()), argv.data(), "synthetic", folder, paths, error);
        Expect((code == 0) == error.empty(), "an error has its text");
        return code;
    }
}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    const fs::path root = argv[1], folder = root / "game", files = folder / "game-files";
    fs::remove_all(root);
    fs::create_directories(files / "assets");
    SetSaves(root / "saves");
    android::LaunchPaths paths;

    Expect(Resolve({}, folder, paths) == 1, "a game without its files does not start");
    std::ofstream(folder / "game-image.bin").put('i');
    std::ofstream(files / "main.1.synthetic.obb").put('o');
    Expect(Resolve({}, folder, paths) == 0, "an installed game");
    Expect(paths.image == folder / "game-image.bin" && paths.obb == files / "main.1.synthetic.obb" &&
               paths.assets == files / "assets",
        "its files are beside it");
    Expect(
        paths.saves == root / "saves" && paths.storage == root / "saves" / "device" && fs::is_directory(paths.storage),
        "its device storage is in the saves folder");

    const std::vector<std::string> given{ (folder / "game-image.bin").string(),
        (files / "main.1.synthetic.obb").string(), "assets", (root / "by-hand").string(), "10" };
    Expect(Resolve(given, {}, paths) == 0 && paths.saves.empty() && paths.storage == root / "by-hand", "paths by hand");
    Expect(Resolve({ "image.bin" }, folder, paths) == 2, "too few arguments");

    // The launcher's settings: a missing or wrong value leaves the default.
    const char* const languages[] = { "en", "fr" };
    std::map<std::string, std::map<std::string, std::string>> config;
    android::Settings settings = android::ReadSettings(config, "synthetic", "", languages);
    Expect(settings.volume == 100 && !settings.fullscreen && settings.language == "en" && settings.frameRate == 30 &&
               !settings.keepRealCopies,
        "no settings");
    config["portal"]["keep_real_copies"] = "1";
    config["synthetic"]["language"] = "fr";
    config["synthetic.audio"]["volume"] = "30";
    config["synthetic.video"]["fullscreen"] = "1";
    config["synthetic.video"]["fps_limit"] = "60";
    config["other.audio"]["volume"] = "10";
    settings = android::ReadSettings(config, "synthetic", "", languages);
    Expect(settings.volume == 30 && settings.fullscreen && settings.language == "fr" && settings.frameRate == 60 &&
               settings.keepRealCopies,
        "the game's settings");
    Expect(android::ReadSettings(config, "synthetic", "en", languages).language == "en", "this run's language first");
    Expect(android::ReadSettings(config, "synthetic", "nl", languages).language == "en", "a language it lacks");
    for (const char* wrong : { "", "0", "45", "120", "display" })
    {
        config["synthetic.video"]["fps_limit"] = wrong;
        Expect(android::ReadSettings(config, "synthetic", "", languages).frameRate == 30, "a rate it does not offer");
    }
    for (const char* wrong : { "", "101", "-1", "30%", "loud" })
    {
        config["synthetic.audio"]["volume"] = wrong;
        Expect(android::ReadSettings(config, "synthetic", "", languages).volume == 100, "a wrong volume");
    }

    std::ofstream(root / "file").put('f');
    SetSaves(root / "file");
    Expect(Resolve({}, folder, paths) == 1, "a saves folder that cannot be made");
    fs::remove_all(root);
    return g_failures != 0;
}
