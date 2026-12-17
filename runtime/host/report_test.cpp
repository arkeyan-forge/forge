// Checks the game's "Report a problem" file (host/report.h) on a scratch launcher.ini and log: the online address, password,
// room and token keep their names but not their values, the disc image's folder and the Games folder (another drive, named
// after the player) are hidden in launcher.ini and in the logs, and the home folder and the account name still are.
// usage: ArkeyanReportTest [<scratch dir>] (default: the system's temporary folder)
#include "host/report.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace
{
    int g_checks = 0;
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    void Write(const std::filesystem::path& file, const std::string& text)
    {
        std::ofstream(file, std::ios::binary) << text;
    }

    bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}

int main(int argc, char** argv)
{
    namespace fs = std::filesystem;
    fs::path scratch =
        (argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path()) /
        ("arkeyan-report-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(scratch);

    report::Sources sources;
    sources.game = "Test game";
    sources.gameVersion = "1.0";
    sources.log = scratch / "Arkeyan.log";
    sources.settingsFile = scratch / "launcher.ini";
    Write(sources.settingsFile, "[launcher]\r\n"
                                "games=E:\\Zorblax Stuff\\Games\r\n"
                                "[ssa]\r\n"
                                "iso=D:\\Zorblax Discs\\spyro.iso\r\n"
                                "fullscreen=1\r\n"
                                "[ssa.online]\r\n"
                                "address = 203.0.113.5:7777\r\n"
                                "Password=hunter22\r\n"
                                "room=QWERTY\r\n"
                                "token=abc123token\r\n"
                                "secret=s3cr3tvalue\r\n"
                                "kit=D:\r\n");
    Write(sources.log, "[version] test\n"
                       "[system] Windows 10.0 build 26100, x64\n"
                       "[disc] D:/Zorblax Discs/spyro.iso\n"
                       "[games] E:/Zorblax Stuff/Games/ssa\n"
                       "[save] C:\\Users\\zorblax\\AppData\\Roaming\\Arkeyan\n"
                       "[host] zorblax-pc ready\n");

    report::Identity who;
    who.home = "C:\\Users\\zorblax";
    who.user = "zorblax";
    who.computer = "zorblax-pc";
    std::string text = report::Build(sources, who);

    for (const char* value :
        { "203.0.113.5", "hunter22", "QWERTY", "abc123token", "s3cr3tvalue", "Zorblax", "zorblax" })
    {
        CHECK(!Has(text, value));
        if (Has(text, value))
            fprintf(stderr, "  left in the report: %s\n", value);
    }
    CHECK(Has(text, "address =<hidden>"));
    CHECK(Has(text, "Password=<hidden>"));
    CHECK(Has(text, "room=<hidden>"));
    CHECK(Has(text, "fullscreen=1"));
    CHECK(Has(text, "iso=<folder>\\spyro.iso"));
    CHECK(Has(text, "[disc] <folder>/spyro.iso"));
    CHECK(Has(text, "[games] <folder>/ssa"));
    CHECK(Has(text, "[save] ~\\AppData"));
    CHECK(Has(text, "<computer> ready"));
    CHECK(Has(text, "kit=D:")); // a bare drive is not a folder to hide
    CHECK(Has(text, "[system] Windows 10.0 build 26100, x64"));

    // Redact alone: a folder named in `folders`, either separator.
    report::Identity folders;
    folders.folders = { "/Volumes/Zorblax Disk/isos" };
    CHECK(report::Redact("open /Volumes/Zorblax Disk/isos/a.iso and \\Volumes\\Zorblax Disk\\isos", folders) ==
          "open <folder>/a.iso and <folder>");

    std::error_code error;
    fs::remove_all(scratch, error);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
