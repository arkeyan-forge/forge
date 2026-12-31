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
            Expect(summary, (std::string("Game: Some Game, ") + host.console).c_str(), "the summary's game");
            Check(Summary(lines, named) == summary, "the game named once", summary);
            Expect(summary, host.system, "the summary's system");
            Expect(summary, host.session, "the summary's session");
            Expect(summary, "Some CPU, 8 logical cores", "the summary's processor");
            Expect(summary, "fps limit 60", "the summary's settings");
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
            Expect(Summary(log, {}), "Crashed in: Draw, called from Main, guest thread 7", fault);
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
        Check(report.starts_with("---- Arkeyan Report ----\nDescription: In the run before this one: Crash: signal 11"),
            "a crash before a run that went well", report);
        Expect(report, "\n-- The run before: arkeyan-game.prev.log --\n", "that crash is added");
        Expect(report, "\n-- Log: Some Game --\n", "the log's title");

        report = Report(Run("\n# exit code 1\n"), "Some Game", {}, {}, Run(crash), 60000);
        Check(report.starts_with("---- Arkeyan Crash Report ----\nDescription: Crash: signal 11"),
            "a crash only the game's own file has", report);
        Expect(report, "\n-- Crash --\nFault (signal 11) at guest address 0x4\n[crash] guest function: Draw\n",
            "the crash in its own part");
        Expect(report, "# exit code 1\n\n-- System Details --\n", "the exit code ends the crash");

        // Each thing once, and the lines of the log: the time of day, the part of the game, the level.
        const std::string timed = "  0:00.1 [log] a.log, started 2026-12-31 23:59:58 (local time)\n"
                                  "  0:00.1 [version] ArkeyanRuntime 0.1.0, build abc\n"
                                  "  0:00.1 [system] Some OS, x64\n  0:00.1 [system] CPU Some CPU\n"
                                  "  0:00.1 [settings] changed: scale 2\n  0:00.1 [extras] none\n"
                                  "  0:01.0 [gpu] ERROR: refused\n  0:03.5 vmaCreateImage failed\n"
                                  "  0:04.0 [file] open 3 (x9 more, last at 0:03.9)\n  0:05.0 # exit code 0\n";
        report = Report(timed, "Some Game", {}, {}, "", 60000);
        Check(
            report == "---- Arkeyan Report ----\nDescription: Error: refused\n" ||
                report.ends_with("\n-- System Details --\nVersion: ArkeyanRuntime 0.1.0, build abc\n"
                                 "OS: Some OS, x64\nCPU: Some CPU\nSettings: scale 2\n"
                                 "\n-- Log: Some Game --\n[23:59:59] [gpu/ERROR]: refused\n"
                                 "[00:00:01] [main/WARN]: vmaCreateImage failed\n"
                                 "[00:00:02] [file/INFO]: open 3 (x9 more)\n[00:00:03] [launcher/INFO]: exit code 0\n"),
            "each thing once", report);
        Expect(report, "\nStarted: 2026-12-31 23:59:58\n", "the start");

        std::string words;
        for (int i = 0; i < 4000; i++) // lines of different shapes
            words += "[file] open " + std::string(size_t(i % 60 + 1), char('a' + i % 26)) +
                     std::string(size_t(i / 60), '-') + " of the level\n";
        report = Report(Run(words + "last words\n\n# exit code 1\n"), "Some Game", {}, {}, "", 20000);
        Check(report.size() <= 20000, "a long log is cut to " + std::to_string(report.size()));
        Expect(report, "lines left out here", "the cut says so");
        Expect(report, "Description: ", "a cut log's start");
        Expect(report, "last words", "a cut log's end");
        const std::string tail = words.substr(words.size() / 2) + "\n# exit code 0\n"; // an older launcher's cut
        Expect(Summary(tail, {}), "Ended: closed normally", "a log without its start");
        Expect(Summary("", {}), "Ended: the log stops", "an empty log");
        Expect(Summary("# Arkeyan Launcher 1.2\n# game some\n# kit v1.1\n" + fine, {}),
            "Launcher: 1.2\nKit: v1.1\nVersion: Arkeyan", "the kit, as the launcher writes it");
    }

    void TestOnline()
    {
        const std::string start =
            "[netplay] start: host, some 0.1.0, windows/x64, 60 FPS\n"
            "[netplay] room 0a1b2c3d, direct over the internet, IPv4\n"
            "[netplay] mark 3f2a91bc: the other game answered after 1.2 s: some 0.1.0, macos/arm64, 60 FPS\n"
            "[netplay] connected after 2.0 s: round trip 24 ms, input delay 3 frames\n";
        const char* totals =
            "[netplay] totals: %d min 0 s, 1800 frames; round trip 24 ms, 180 at worst; waited 3 %% of "
            "the time for the other player; connection cut 1 time, 6.2 s at the longest\n";
        const std::string log = Run(start + "[level] forest starts\n" +
                                    "[netplay] connection lost: nothing received for 3000 ms; trying (frame 900)\n"
                                    "[netplay] reconnected after 6.2 s (frame 901)\n"
                                    "[netplay] state repaired at frame 1200 (64 bytes sent): 1 blocks, at 82000000\n" +
                                    Repeat(totals, 9) +
                                    "[netplay] session ended: other player quit\n"
                                    "[netplay] end: the other player left the game (frame 16200)\n");
        for (const std::string& text : { log, Clear(log) })
        {
            const std::string summary = Summary(text, {});
            Expect(summary, "Online: host, room 0a1b2c3d, direct over the internet, IPv4, mark 3f2a91bc", "the game");
            Expect(summary, "\n    this PC: some 0.1.0, windows/x64, 60 FPS\n", "this side");
            Expect(summary, "the other PC: some 0.1.0, macos/arm64, 60 FPS\n", "the other side");
            Expect(summary, "    8 min 0 s, 1800 frames\n    round trip 24 ms, 180 at worst\n",
                "the last totals, not the first");
            Expect(summary, "longest\n    reconnected after 6.2 s at frame 901 in forest\n", "a cut");
            Expect(summary, "desync repaired at frame 1200 in forest\n", "a repair");
            Expect(summary, "ended: the other player left the game (frame 16200)\n", "who ended it");
        }
        Check(!Has(Summary(Run("[frame] one\n"), {}), "Online: "), "no online part in a game alone");
        Expect(Summary(Run("[netplay] session refused: room password differs\n"), {}),
            "Online: ended: refused: room password differs\n", "an older kit's end");
        for (const char* fine : { "[netplay] end: refused: not the same game (frame 0)", totals })
            Check(LevelOf(fine) == Level::None, std::string("not a problem: ") + fine);
    }

    void TestAddresses()
    {
        const std::string all =
            "a 192.0.2.7:50000 b [2001:db8::7]:29417 c fe80::1%eth0, d 198.51.100.4. "
            "e 2001:db8:1:2:3:4:5:6 f ::ffff:192.0.2.1 g http://192.0.2.9:5000/x 192.0.2.8: why ::1";
        const std::string hidden = HideAddresses(all);
        Check(hidden == "a <address> b [<address>] c <address>, d <address>. e <address> f <address> "
                        "g http://<address>/x <address>: why <address>",
            "every address", hidden);
        for (const std::string kept : { "Windows 11 (10.0 build 26100.2314)", "driver 31.0.101.2",
                 "0x82000000 1:02:33.4 [gpu]", "std::string a::b", "0.10.3, 1.2.3, 1.2.3.4.5, 10.0.26100.1", "12:30:45",
                 "[18:05:28] [gpu/INFO]: a", "guest function: Face::Add(1:2)" })
            Check(HideAddresses(kept) == kept, "not an address: " + kept, HideAddresses(kept));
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
        Check(LevelOf("[wiiu] a call to 0x00000000, which is not a function, from A") == Level::Warning &&
                  LevelOf("[wiiu] a call to 0x02001234, which is not a function, from A") == Level::Error,
            "a window the console has and the runtime does not");
        // A quiet run: the kind of line that comes all the time is still better than one from long before the end.
        const std::string quiet = Summary("  0:01.0 [toybox] ready\n  0:02.0 [gpu] step 1: device created (thread 1)\n"
                                          "  0:40.0 [gpu] step 2: command list executed (thread 1)\n",
            {});
        Expect(quiet, "0:40.0 [gpu] step 2", "what came just before, in a quiet run");
        Check(!Has(quiet, "step 1"), "a noisy line right after a telling one stays out", quiet);
        const std::string summary = Summary(Run(Repeat("[gpu] ERROR: draw %d refused\n", 40)), {});
        Expect(summary, "    x40, in one: [gpu] ERROR: draw 0 refused", "the same problem, once with its count");
        Expect(Summary(Clear(Run(Repeat("[gpu] ERROR: draw %d refused\n", 40))), {}), "    x40, in one:", "folded too");
        Check(!Has(Summary(Run(""), {}), "Problems"), "no problem");
    }
}

int main()
{
    TestHeaders();
    TestFolding();
    TestEndings();
    TestReports();
    TestProblems();
    TestOnline();
    TestAddresses();
    if (g_failures != 0)
        return 1;
    printf("ArkeyanLogTextTest: all passed\n");
    return 0;
}
