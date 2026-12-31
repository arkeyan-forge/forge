// The clear log and the summary of a report (host/log_text.h), on made-up logs: ./ArkeyanLogTextTest
#include "host/log_text.h"
#include <cstdio>
#include <string>

using namespace logtext;

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what, const std::string& text = {})
    {
        if (ok)
            return;
        g_failures++;
        fprintf(stderr, "FAIL: %s\n%s%s", what.c_str(), text.c_str(), text.empty() ? "" : "\n");
    }

    bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

    void Expect(const std::string& text, const char* part, const std::string& what)
    {
        Check(Has(text, part), what + ": no \"" + part + "\" in", text);
    }

    std::string Repeat(const char* format, int times)
    {
        std::string out;
        for (int i = 0; i < times; i++)
        {
            char line[256];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
            snprintf(line, sizeof(line), format, i);
#pragma clang diagnostic pop
            out += line;
        }
        return out;
    }

    Header Computer()
    {
        Header header;
        header.file = "folder/Arkeyan.log";
        header.started = "2026-01-02 10:00:00";
        header.version = "0.1.0";
        header.build = "abc1234";
        header.cpu = "Some   CPU  ";
        header.cores = 8;
        header.ramMB = 16000;
        header.game = "Some Game";
        header.settings = "scale auto, vsync 1, windowed, fps limit 60, cheats gold, xp and gold x2";
        return header;
    }

    void TestHeaders()
    {
        struct Host
        {
            const char *console, *system, *session;
        };
        for (const Host& host : { Host{ "Xbox 360", "Windows 11 24H2 (10.0 build 26100.1), x64", "" },
                 Host{ "Wii U", "Linux SteamOS, kernel 6.5, x64", "wayland, KDE, Steam Deck OLED" },
                 Host{ "Wii", "macOS 15.1, arm64", "Mac14,2" }, Host{ "Nintendo 3DS", "Windows (Wine 9.0), x64", "" },
                 Host{ "Android", "Linux Debian, x64", "x11" }, Host{ "Xbox 360 on Xbox", "Xbox, x64", "" } })
        {
            Header header = Computer();
            header.console = host.console;
            header.system = host.system;
            header.session = host.session;
            const std::string lines = HeaderLines(header), summary = Summary(lines, {});
            About named;
            named.game = "Some Game";
            Expect(lines, "[version] ArkeyanRuntime 0.1.0, build abc1234\n", host.console);
            Expect(summary, (std::string("Game         Some Game, ") + host.console).c_str(), "the summary's game");
            Check(Summary(lines, named) == summary, "the game named once", summary);
            Expect(summary, host.system, "the summary's system");
            Expect(summary, host.session, "the summary's session");
            Expect(summary, "Some CPU, 8 logical cores", "the summary's processor");
            Expect(summary, "60 FPS, cheats: gold, XP and gold x2", "the summary's extras");
        }
        Header phone = Computer();
        phone.device = { "Some Phone, Android 14", "last exit: low memory" };
        Expect(Summary(HeaderLines(phone), {}), "last exit: low memory", "a phone's last exit");
    }

    void TestFolding()
    {
        Clearer clearer(true);
        std::string out = clearer.Feed(Repeat("[file] read a.bin @%d\n", 100), 1);
        Check(!Has(out, "@50"), "the repeats are folded", out);
        Expect(out, "  0:01.0 [file] read a.bin @0\n", "the time in front");
        out += clearer.Feed("[level] one starts\n", 3);
        Expect(out, "[file] read a.bin @99 (x97 more, last at 0:01.0)\n", "the count, before a level");
        out += clearer.Feed("[gpu] ERROR: half", 4);
        Check(!Has(out, "half"), "an unfinished line waits", out);
        out += clearer.Feed(" a line\n-----\n", 65);
        Expect(out, "  1:05.0 [gpu] ERROR: half a line\n", "the finished line");
        out += clearer.Finish(66);
        Expect(out, "lines are folded above", "the log says what it leaves out");
        Check(Clear(out) == out, "a clear log comes back as it is");

        const std::string perf = "[perf] display 60 Hz, vsync on: 600 frames shown, for 1 refresh 90%, 2: 10%, 3: 0%\n"
                                 "[perf] 59.8 fps; frame median 16.6 ms, p95 17.1 ms; per frame: 900 draws, resident "
                                 "memory 800 MB\n[perf] GPU thread busy 40%\n";
        const std::string clear = Clear(perf + perf);
        Expect(
            clear, "[perf] 59.8 fps (p95 17.1 ms, 10% of the frames uneven), 900 draws, GPU thread 40% busy", "perf");
        const std::string crash = "Fault (signal 11) at guest address 0x4\n" + Repeat("[crash] r%d\n", 50);
        Expect(Clear(Repeat("a %d\n", 9) + crash), crash.c_str(), "a crash report stays whole");
    }

    std::string Run(const std::string& end) { return HeaderLines(Computer()) + "[level] one starts\n" + end; }

    void TestEndings()
    {
        auto said = [](Reason reason, int code) {
            char line[160];
            EndLine(line, reason, code, 3700);
            return std::string(line);
        };
        auto check = [](const std::string& log, End end, const char* text, const About& about = {}) {
            const Ending ending = HowItEnded(log, about);
            Check(ending.end == end, std::string("the ending of: ") + text, ending.text);
            Expect(ending.text, text, "the ending's text");
        };
        check(Run(said(Reason::Player, 0)), End::Normal, "closed by the player, after 1 h 1 min");
        check(Run(said(Reason::Game, 0)), End::Normal, "ended by the game itself");
        check(Run(said(Reason::Game, 3)), End::Stopped, "code 3");
        check(Run(said(Reason::Error, 0)), End::Stopped, "stopped on an error");
        check(Run(said(Reason::Restart, 0) + "\n# exit code 75\n"), End::Normal, "again with Vulkan");
        check(Run("\n# exit code 75\n"), End::Normal, "again with Vulkan");
        check(Run("\n# exit code 0\n"), End::Normal, "closed normally");
        check(Run("\n# exit code 1\n"), End::Stopped, "exit code 1, and no reason in this log");
        check(Run("\n# exit code -1073741819\n"), End::Stopped, "a bad memory access");
        check(Run(""), End::Unknown, "stops without an end");
        About running;
        running.running = true;
        check(Run(""), End::Running, "still running", running);
        for (const char* fault : { "Fault (exception 0xC0000005) at guest address 0x4", "[wiiu] Fault (signal 11) at x",
                 "[wiiu] exception 0xC0000005 at guest address 0x4", "[3ds] signal 11 at host address 0x4, thread 2",
                 "[wii] exception 0xC0000005: an indirect call to 0x0", "[android] Fault (signal 11) at 0x4" })
        {
            const std::string log = Run(std::string("[file] open a\n") + fault +
                                        "\n[crash] where: guest thread 7\n[crash] guest function: Draw, called from "
                                        "Main\n" +
                                        said(Reason::Crash, 0));
            check(log, End::Crash, "crash: ");
            Expect(Summary(log, {}), "Crashed in   Draw, called from Main, guest thread 7", fault);
            Expect(Summary(log, {}), "[file] open a\n", fault);
            Check(CrashDetails(log).starts_with(fault), fault);
        }
    }

    void TestReports()
    {
        const std::string crash = "Fault (signal 11) at guest address 0x4\n[crash] guest function: Draw\n";
        const std::string fine = Run("\n# exit code 0\n");
        std::string report =
            Report(fine, "Some Game", {}, { Run(crash), "arkeyan-game.prev.log", "Other Game" }, "", 60000);
        Check(report.starts_with("===== Summary =====\n"), "the summary is first", report);
        Expect(report, "Earlier run  Other Game: crash: signal 11", "a crash before a run that went well");
        Expect(report, "===== The run before: arkeyan-game.prev.log =====", "that crash is added");
        Expect(report, "===== Game log: Some Game =====", "the log's title");

        report = Report(Run("\n# exit code 1\n"), "Some Game", {}, {}, Run(crash), 60000);
        Expect(report, "Ended        crash: signal 11", "a crash only the game's own file has");
        Check(report.ends_with("# exit code 1\n"), "the exit code stays last", report);

        std::string words;
        for (int i = 0; i < 4000; i++) // lines of different shapes
            words += "[file] open " + std::string(size_t(i % 60 + 1), char('a' + i % 26)) +
                     std::string(size_t(i / 60), '-') + " of the level\n";
        report = Report(Run(words + "last words\n\n# exit code 1\n"), "Some Game", {}, {}, "", 20000);
        Check(report.size() <= 20000, "a long log is cut to " + std::to_string(report.size()));
        Expect(report, "lines left out here", "the cut says so");
        Expect(report, "===== Summary =====", "a cut log's start");
        Expect(report, "last words", "a cut log's end");
        const std::string tail = words.substr(words.size() / 2) + "\n# exit code 0\n"; // an older launcher's cut
        Expect(Summary(tail, {}), "Ended        closed normally", "a log without its start");
        Expect(Summary("", {}), "Ended        the log stops", "an empty log");
        Expect(Summary("# Arkeyan Launcher 1.2\n# game some\n# kit v1.1\n" + fine, {}),
            "launcher 1.2, kit v1.1, Arkeyan", "the kit, as the launcher writes it");
    }

    void TestProblems()
    {
        Check(LevelOf("[gpu] ERROR: x") == Level::Error && LevelOf("[gpu] WARNING: x") == Level::Warning, "the levels");
        Check(LevelOf("[gpu] D3D12 device removed: reason 0x1") == Level::Error, "a lost device");
        Check(LevelOf("[wiiu] FSOpenFile a.dat: error -6") == Level::Warning, "an older kit's error");
        for (const char* fine : { "[shaders] 12 built, 0 failed", "[settings] cannot", "[perf] 60 fps, 0 errors",
                 "igCafeErrorViewer ready", "[pad] none found" })
            Check(LevelOf(fine) == Level::None, std::string("not a problem: ") + fine);
        Check(LevelOf("[shaders] 10 failed") == Level::Warning, "10 failed is a problem");
        // A quiet run: the kind of line that comes all the time is still better than one from long before the end.
        const std::string quiet = Summary("  0:01.0 [toybox] ready\n  0:02.0 [gpu] step 1: device created (thread 1)\n"
                                          "  0:40.0 [gpu] step 2: command list executed (thread 1)\n",
            {});
        Expect(quiet, "0:40.0 [gpu] step 2", "what came just before, in a quiet run");
        Check(!Has(quiet, "step 1"), "a noisy line right after a telling one stays out", quiet);
        const std::string summary = Summary(Run(Repeat("[gpu] ERROR: draw %d refused\n", 40)), {});
        Expect(summary, "  x40, in one: [gpu] ERROR: draw 0 refused", "the same problem, once with its count");
        Expect(Summary(Clear(Run(Repeat("[gpu] ERROR: draw %d refused\n", 40))), {}), "  x40, in one:", "folded too");
        Expect(Summary(Run(""), {}), "Problems     none seen in the log", "no problem");
    }
}

int main()
{
    TestHeaders();
    TestFolding();
    TestEndings();
    TestReports();
    TestProblems();
    if (g_failures != 0)
        return 1;
    printf("ArkeyanLogTextTest: all passed\n");
    return 0;
}
