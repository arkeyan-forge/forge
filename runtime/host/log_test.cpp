// The log of a game that crashes, that ends and that stops early, as this program started again writes it: the file has
// every line, the terminal (the launcher's copy) the same lines or the clear log, and each says how it ended.
// usage: ArkeyanLogTest
#include "host/env.h"
#include "host/log.h"
#include "platform/platform.h"
#include <algorithm>
#include <chrono>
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

namespace
{
    constexpr int Lines = 20000;

    // As a translation's code and its table: one function that calls, one that never touches the stack.
    [[gnu::noinline]] void Leaf(int* address) { *static_cast<volatile int*>(address) = 1; }
    [[gnu::noinline]] void Caller(int* address)
    {
        Leaf(address);
        fputs("not reached\n", stderr); // so that the call is not the function's last instruction
    }
    struct Mapping
    {
        size_t guest;
        void (*host)(int*);
    };
    Mapping g_translated[] = { { 0x82001000, Caller }, { 0x82002000, Leaf }, { 0, nullptr } };

    int Play(const std::string& how)
    {
        LogInit();
        if (how == "refused")
            return 1;
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < Lines; i++)
            fprintf(stderr, "[file] read block %d of the level\n", i);
        LogError("gpu", "draw %d refused", 7);
        const std::chrono::duration<double, std::micro> spent = std::chrono::steady_clock::now() - start;
        if (how == "end")
        {
            printf("a print takes %.1f us\n", spent.count() / Lines);
            LogEnd(logtext::Reason::Player);
            LogEnd(logtext::Reason::Game, 3); // said once
            std::_Exit(0);
        }
        PlatformInstallFaultHandler(
            [](const char* description, const void*) {
                fprintf(stderr, "Fault (%s) at guest address 0x4\n", description);
                for (int i = 0; i < 2000; i++)
                    fprintf(stderr, "[crash] line %d of the report\n", i);
            },
            LogCrashed);
        PlatformNameGuestCode(GuestFunctionBefore<g_translated>);
        g_translated[0].host(nullptr);
        return 0;
    }

    void Set(const char* name, const std::string& value)
    {
#ifdef _WIN32
        _putenv_s(name, value.c_str());
#else
        setenv(name, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    int g_failures = 0;

    void Check(bool ok, const char* what, const std::string& text)
    {
        if (ok)
            return;
        g_failures++;
        fprintf(stderr, "FAIL: %s, in %zu bytes ending with\n%s\n", what, text.size(),
            text.substr(text.size() - std::min<size_t>(text.size(), 400)).c_str());
    }

    bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
}

int main(int argc, char** argv)
{
    if (argc > 1)
        return Play(argv[1]);
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "arkeyan-log-test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const std::filesystem::path log = folder / "game.log", copy = folder / "copy.log";
    Set("ARKEYAN_LOG", log.string());
    std::string written, copied;
    auto run = [&](const char* how) {
        // cmd takes the first and last quotes away
        const std::string quote = std::filesystem::path::preferred_separator == '\\' ? "\"" : "";
        const int code =
            // NOLINTNEXTLINE(concurrency-mt-unsafe)
            std::system((quote + "\"" + argv[0] + "\" " + how + " 2> \"" + copy.string() + "\"" + quote).c_str());
        written = Read(log);
        copied = Read(copy);
        return code;
    };
    Check(run("crash") != 0, "a crash has an exit code", written);
    Check(Has(written, "line 1999 of the report") && Has(written, "\n[end] crash, after "), "the crash's log", written);
    Check(copied == written, "the copy is the same as the log", copied);
#ifdef _WIN32
    Check(Has(written, "[crash] guest function: sub_82002000, called from sub_82001000\n"),
        "the translated functions of the crash", written);
#endif
    Check(Has(written, " writing) at "), "what the faulting access did", written);
    Check(Has(written, "[crash] registers: "), "the registers of the crash", written);

    Set("ARKEYAN_LOG_CLEAR", "1");
    run("crash");
    Check(Has(copied, "line 1999 of the report") && Has(copied, "[end] crash, after "), "the clear crash", copied);
    // A slow machine writes the folded lines in several parts: every line is shown or counted, whatever the speed.
    int shown = 0, counted = 0;
    for (size_t at = copied.find("[file] read block "); at != std::string::npos;
        at = copied.find("[file] read block ", at + 1))
    {
        shown++;
        const size_t end = copied.find('\n', at), more = copied.find(" (x", at);
        counted += more < end ? std::atoi(copied.c_str() + more + 3) : 1; // the line is one of those it counts
    }
    Check(shown < 100 && counted == Lines && Has(copied, " lines are folded above"), "the clear log's folded lines",
        copied.substr(0, 1000));
    Check(run("end") == 0, "a normal end", copied);
    Check(Has(copied, "[gpu] ERROR: draw 7 refused\n") && Has(copied, "[end] closed by the player, after ") &&
              !Has(copied, "code 3"),
        "the clear log's end", copied);
    Check(run("refused") != 0 && Has(copied, "[end] ERROR: stopped on an error"), "a refused start", copied);
    Check(Has(Read(folder / "game.prev.log"), "closed by the player"), "the run before is kept", written);
    std::filesystem::remove_all(folder);
    if (g_failures != 0)
        return 1;
    printf("ArkeyanLogTest: all passed\n");
    return 0;
}
