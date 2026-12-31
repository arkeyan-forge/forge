// The verdict of a report (host/log_verdict.h), one made-up log per rule, and the logs that look like it but must not
// match; then the log inside what a player sent (host/log_received.h): ./ArkeyanLogVerdictTest
#include "host/log_verdict.h"
#include "host/log_received.h"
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
        fprintf(stderr, "FAIL: %s\n%s\n", what.c_str(), text.c_str());
    }

    bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

    std::string Times(int count, const std::string& text)
    {
        std::string out;
        for (int i = 0; i < count; i++)
            out += text;
        return out;
    }

    // The start of an older game's log, kept by the launcher.
    std::string Start(const std::string& build = "2bc8fede", const std::string& settings = "fps limit 60")
    {
        return "# Arkeyan Launcher 0.10.2\n[version] ArkeyanRuntime 0.1.0, build " + build +
               "\n[system] Windows, x64\n[system] CPU Some CPU, 4 logical cores, AVX yes, AVX2 yes; 8000 MB RAM\n"
               "[settings] scale 2 (2240x1408), vsync 1, " +
               settings + "\n";
    }
    const std::string Played = "[level] level_one starts\n", Closed = "\n# exit code 0\n";

    // Ten seconds of play: 60 fps, or slow for one reason.
    std::string Perf(const char* fps, const char* median, const char* gpuWait, const char* busy)
    {
        return std::string("[perf] ") + fps + " fps; frame median " + median +
               " ms, p95 90.0 ms; per frame: 900 draws taking 3.0 ms, GPU wait 0.0 ms, present 0.4 ms\n"
               "[perf] render thread per frame: renderer 9.0 ms (ring 1.0), vblank wait 0.0 ms, waiting for the GPU "
               "thread " +
               gpuWait + " ms, guest code and other 9.0 ms\n[perf] GPU thread busy " + busy + "% (recording)\n";
    }
    const std::string Fine = Perf("60.0", "16.7", "0.0", "30");

    // The first rule that holds, its words, and what must come with it.
    void Expect(const std::string& log, const std::string& rule, Kind kind, Sureness sure, const std::string& part = {},
        const About& about = {})
    {
        const Verdict first = Verdicts(log, about)[0];
        const std::string rows = VerdictRows(log, about);
        Check(first.rule == rule, "the rule " + rule + ", not " + first.rule, rows);
        Check(first.kind == kind && first.sure == sure, "the kind and the sureness of " + rule, rows);
        Check(
            !first.cause.empty() && !first.next.empty() && Has(rows + first.next, part), "the words of " + rule, rows);
        Check(rows.starts_with("Description: " + first.cause) && !Has(rows, first.next), "the rows of " + rule, rows);
        Check(Summary(log, about).starts_with(rows), "the summary starts with the description", rows);
    }

    void TestStops()
    {
        const std::string fault = "Fault (signal 11 segv) at host address 0x60\n[crash] r3 1\n";
        const std::string phone =
            "[version] ArkeyanRuntime 0.1.0, build 945b5dc\n[system] Android (Linux 6.1, aarch64)\n";
        const std::string refused = "vmaCreateImage failed with error code 0xFFFFFFFD.\n";
        Expect(Start() + Played + fault, "crash", Kind::Crash, Sureness::Sure, "Description: Crash: signal 11 segv");
        Expect(phone + refused + fault, "phone-textures", Kind::Crash, Sureness::Likely, "Update to 0.10.2");
        std::string newer = phone;
        newer.replace(newer.find("945b5dc"), 7, "2bc8fed");
        Expect(newer + refused + fault, "phone-textures", Kind::Crash, Sureness::Likely, "Send a new report");
        Expect(Start() + refused + fault, "crash", Kind::Crash, Sureness::Sure); // not a phone
        const std::string lacks =
            "[gpu] warning: the game's shaders need what this GPU lacks: some feature, 9 textures\n";
        Expect(phone + lacks + fault, "gpu-lacks", Kind::Crash, Sureness::Likely, "lacks some feature");
        Expect(Start() + lacks + Played + Closed, "gpu-lacks", Kind::Picture, Sureness::Likely,
            "missing textures, the GPU");
        Expect(Start() + "[gpu] the GPU device is lost: no more rendering until the app restarts\n" + Closed,
            "device-lost", Kind::Picture, Sureness::Sure);
        Expect(Start() + Played + "[gpu] the GPU device is lost: no more rendering until the app restarts\n" +
                   "[end] ERROR: stopped on an error (the lines above say which), after 2 min\n\n# exit code 1\n",
            "device-lost", Kind::Picture, Sureness::Sure);
        const std::string freeze = "[stall] no new picture from the game for 15 s\n[stall] thread 1: not in a wait\n";
        Expect(Start() + Played + freeze + Closed, "frozen", Kind::Crash, Sureness::Sure, "until the end");
        Expect(Start() + Played + freeze + "[stall] the game shows pictures again, after 20 s\n" + Closed, "nothing",
            Kind::Nothing, Sureness::Likely);
        Expect(
            Start() + "[gpu] no Vulkan device\n\n# exit code 1\n", "no-graphics-card", Kind::Picture, Sureness::Sure);
        Expect(Start() + "[gpu] no D3D12 device\n[gpu] Vulkan on Card, swapchain output\n" + Played + Closed, "nothing",
            Kind::Nothing, Sureness::Likely);
        Expect(Start() + "\n# exit code -1073741819\n", "stopped", Kind::Crash, Sureness::Sure, "a bad memory access");
        Expect(Start() + "[wiiu] ERROR: something broke\n\n# exit code 1\n", "stopped-on-error", Kind::Crash,
            Sureness::Sure, "something broke");
        Expect(Start() + "[disc] ERROR: x.iso is not an Xbox 360 game disc image\n\n# exit code 1\n", "wrong-file",
            Kind::Install, Sureness::Sure);
        Expect("[android] build\nerror: the movie pass produced no new shader; install incomplete, retry the install\n",
            "install-incomplete", Kind::Install, Sureness::Sure);
        Expect(
            phone + "[device] last exit: low memory, status 9\n" + Played, "phone-memory", Kind::Crash, Sureness::Sure);
        Expect(phone + "[device] last exit: package updated, status 0\n" + Played, "end-not-told", Kind::Nothing,
            Sureness::NotKnown);
    }

    void TestSpeed()
    {
        const std::string processor = Perf("20.0", "50.0", "0.0", "60"), graphics = Perf("20.0", "50.0", "45.0", "99");
        Expect(Start() + Played + Times(9, Fine) + Times(3, processor) + Closed, "slow-processor", Kind::Slowness,
            Sureness::Likely, "20 fps instead of 60 for 3 of 12 periods of 10 s in level_one, limited by the CPU");
        Expect(Start("945b5dc") + Played + Times(3, processor) + Closed, "slow-processor", Kind::Slowness,
            Sureness::Likely, "0.10.2 needs less");
        Expect(Start() + Played + Times(3, graphics) + Closed, "slow-graphics", Kind::Slowness, Sureness::Likely);
        Expect(Start("321d4a6") + "[gpu] Vulkan on Card, swapchain output\n" + Played + Times(3, graphics) + Closed,
            "slow-0.10.0-vulkan", Kind::Slowness, Sureness::Likely, "Update to 0.10.1");
        Expect(Start() + Played + Times(3, Perf("20.0", "50.0", "12.0", "50")) + Closed, "slow", Kind::Slowness,
            Sureness::Sure, "scale at 1");
        // A clear log's lines have no median; 30 fps is slow only for a limit of 60.
        const std::string clear = "[perf] 21.0 fps (p95 60.0 ms), 900 draws, GPU thread 40% busy, 900 MB\n";
        Expect(Start() + Played + Times(4, clear) + Closed, "slow", Kind::Slowness, Sureness::Sure, "21 fps");
        const std::string thirty = Perf("30.0", "33.3", "0.0", "30");
        Expect(Start("2bc8fede", "fps limit 60, fps auto fallback on") + Played + Times(5, thirty) + Closed,
            "dropped-to-30", Kind::Slowness, Sureness::Likely);
        Expect(Start("2bc8fede", "fps limit 60, fps auto fallback off") + Played + Times(5, thirty) + Closed, "nothing",
            Kind::Nothing, Sureness::Likely); // a scene the game holds at 30
        Expect(Start("2bc8fede", "fps limit 30") + Played + Times(5, thirty) + Closed, "nothing", Kind::Nothing,
            Sureness::Likely);
        // A loading pause in a long run, and a logo with nothing to draw, are not slowness.
        std::string logo = processor;
        logo.replace(logo.find("900 draws"), 9, "9 draws");
        Expect(Start() + Played + Times(40, Fine) + Times(2, processor) + Times(5, Fine) + Times(9, logo) + Closed,
            "nothing", Kind::Nothing, Sureness::Likely);
    }

    void TestDevices()
    {
        const std::string asked = "[portal] hid: opened 1:2\n[portal] hid: wrote 'R' with hid-write\n";
        Expect(Start("321d4a6") + asked + Closed, "portal-silent", Kind::Portal, Sureness::Likely, "Update to 0.10.1");
        Expect(Start() + asked + "[portal] model: 02 18 Some portal; works\n" + Played + Closed, "nothing",
            Kind::Nothing, Sureness::Likely);
        Expect(Start() + "[portal] hid: cannot open /dev/hidraw1 (denied)\n" + Played + Closed, "portal-refused",
            Kind::Portal, Sureness::Sure);
        const std::string none = "[portal] no real portal plugged in: emulating one\n";
        Expect(Start() + "[portal] mode real (ARKEYAN_PORTAL)\n" + none + Played + Closed, "portal-missing",
            Kind::Portal, Sureness::Sure);
        Expect(Start() + "[portal] mode auto\n" + none + Played + Closed, "nothing", Kind::Nothing, Sureness::Likely,
            "If it is about a real portal");
        const std::string audio = "[audio] output: \"A\" (the default)\n[audio] cannot open \"A\": busy\n";
        Expect(Start() + Played + audio + Closed, "sound-device", Kind::Sound, Sureness::Sure);
        Expect(Start() + Played + audio + "[audio] output now: \"B\"\n" + Closed, "nothing", Kind::Nothing,
            Sureness::Likely);
        const char* gaps = "[perf] audio: longest frame 9.0 ms, 3 over the 32 ms queue, 12 underruns\n";
        Expect(
            Start() + Played + Times(2, Fine + gaps) + Closed, "sound-gaps", Kind::Sound, Sureness::Sure, "24 times");
        Expect(Start() + Played + Fine + gaps + Closed, "nothing", Kind::Nothing, Sureness::Likely);
        Expect(Start() + Played + "[input] ERROR: no pads\n" + Closed, "error", Kind::Controls, Sureness::Likely);
        const std::string online = "[netplay] session started\n";
        Expect(Start() + online + Played + Closed, "online", Kind::Online, Sureness::NotKnown);
        Expect(Start("945b5dc") + online + "[netplay] scheduler watchdog: holder 1, no handover for 2 s\n" + Closed,
            "online-stall", Kind::Online, Sureness::Sure, "update to 0.10.2");
        Expect(Start() + "[netplay] session ended: desync frame 12\n" + Closed, "online-desync", Kind::Online,
            Sureness::Sure);
        Expect(Start() + online + "[netplay] connection lost\n" + Closed, "online-lost", Kind::Online, Sureness::Sure);
        Expect(Start() + online + "[netplay] connection lost\n[netplay] reconnected after 6.2 s (frame 901)\n" + Closed,
            "online", Kind::Online, Sureness::NotKnown);
        const std::string leak = VerdictRows(Start() + online + "[netplay] ERROR: 203.0.113.5 refused\n" + Closed, {});
        Check(!Has(leak, "203.0.113.5"), "no player's address in a verdict", leak);
    }

    void TestNotInTheLog()
    {
        const std::string title = "[file] open \\movies\\logo.mov -> 0x00000000 at 91.131 s\n[level] title starts\n";
        Expect(Start() + title + Closed, "ended-at-title", Kind::Elsewhere, Sureness::Likely, "before any level");
        Expect(Start() + title + Played + Closed, "nothing", Kind::Nothing, Sureness::Likely, "the FPS limit at 30");
        Expect(Start() + title + "[file] open \\character\\100_a.arc -> 0x0 at 95.0 s\n" + Closed, "nothing",
            Kind::Nothing, Sureness::Likely); // a game that names no level
        Expect("[thread] 3 resumed\n[menu] accept\n", "one-part", Kind::Elsewhere, Sureness::Sure);
        Expect("hello\n", "not-a-log", Kind::Elsewhere, Sureness::Sure);
        Expect("", "not-a-log", Kind::Elsewhere, Sureness::Sure);
        // A game that stops before its first line.
        Expect("# Arkeyan Launcher 0.10.3\nout line\n# exit code 3\n", "stopped", Kind::Crash, Sureness::Sure,
            "stopped with exit code 3");

        // How it ended: only a version that writes an end can miss it.
        const std::string own = "[version] ArkeyanRuntime 0.1.0, build 945b5dc\n" + Played;
        Expect(own, "end-not-told", Kind::Nothing, Sureness::NotKnown, "does not log how a game ends");
        Check(Has(HowItEnded(own).text, "not told"), "an older log's end", HowItEnded(own).text);
        Check(Has(HowItEnded(Start() + Played).text, "still running"), "the launcher's copy, no code");
        const std::string newer = own + "[game] Some Game, Wii U, port 1\n";
        Expect(newer, "cut-short", Kind::Crash, Sureness::NotKnown, "killed");
        Check(Has(HowItEnded(newer).text, "the log stops without an end"), "a newer log's missing end");
        Expect("  0:01.0 [version] ArkeyanRuntime 0.1.0, build x\n", "cut-short", Kind::Crash, Sureness::NotKnown);
    }

    void TestMoment()
    {
        About running;
        running.running = true;
        const std::string log = Start("abc1234", "fps limit 60, cheats gold,gates") + Played + Times(5, Fine) +
                                Times(3, Perf("57.0", "16.7", "0.0", "30")) +
                                "[report] moment: after 1 min 2 s, level_one\n";
        const std::string rows = VerdictRows(log, running);
        Check(Has(rows, "\nReported: after 1 min 2 s, level_one, 57 fps over the last 30 s\n"), "the moment", rows);
        const std::string next = Verdicts(log, running)[0].next;
        Check(
            !Has(next, "Ask which level") && Has(next, "Try again with the cheats off, then with the FPS limit at 30"),
            "nothing asked that the report has", next);

        const std::string crash = "[version] x\nFault (signal 11 segv) at host address 0x60\n", fine = "Game   A\n";
        const std::string first = WithEarlierRun(Summary(Start() + Played + Closed, {}), crash);
        Check(
            first.starts_with("Description: In the run before this one: Crash: signal 11"), "the earlier crash", first);
        Check(Has(first, "\nThis run: No error in the log"), "then this run", first);
        const std::string second = WithEarlierRun(rows + fine, crash);
        Check(second.starts_with("Description: No error in the log") && Has(second, "\nRun before: Crash: signal 11"),
            "what the player reports comes before an earlier crash", second);
        Check(WithEarlierRun(rows, Start() + Closed) == rows, "an earlier run that ended well");
    }

    void TestReceived()
    {
        const auto whole =
            logreceived::Logs({ "**Game log, part 1/2**\n```text\n===== Game log: Some Game, last written "
                                "now, arkeyan-game.log =====\n[menu] a\n```\n",
                "**Game log, part 2/2**\n```text\n[menu] b\n```\n", "What I saw: it broke\n\n### Log\n[version] c\n" });
        Check(whole.size() == 2, "two logs, one in two parts");
        Check(whole[0].text == "[menu] a\n[menu] b\n" && whole[0].about.game == "Some Game" && whole[0].about.running,
            "the parts together", whole[0].text);
        Check(whole[1].text == "[version] c\n", "the player's words left out", whole[1].text);
        const auto report =
            logreceived::Logs({ "Launcher: 0.10.1\nKit: 945b5dc\n===== last crash (this run) =====\nFault "
                                "(signal 11) at x\n===== launcher.ini =====\n[video]\n===== Arkeyan.log "
                                "=====\n[version] a\n===== Arkeyan.prev.log =====\n[version] old\n" });
        Check(report.size() == 1 && report[0].text == "[version] a\nFault (signal 11) at x\n" &&
                  report[0].about.launcher == "0.10.1" && report[0].about.kit == "945b5dc",
            "a report's own log and its crash", report[0].text);

        // A report of today's form, read back as the game wrote it.
        const std::string log = "[log] a.log, started 2026-12-31 23:59:58 (local time)\n"
                                "  0:00.0 [version] ArkeyanRuntime 0.1.0, build abc\n  0:00.0 [game] A, Wii U, port 1\n"
                                "  0:00.0 [settings] changed: scale 2\n  0:03.0 [gpu] ERROR: refused\n"
                                "  0:04.0 vmaCreateImage failed\n  0:05.0 [level] one starts\n";
        const std::string crash = "Fault (signal 11 segv) at host address 0x60\n[crash] guest function: Draw\n";
        About sent;
        sent.kit = "0.10.3";
        const auto back = logreceived::Logs(
            { "It broke\n" + Report(log + crash, "A, last written now, a.log", sent, {}, {}, 60000) });
        Check(back.size() == 1 && back[0].about.kit == "0.10.3" && back[0].about.game == "A", "a report's header");
        Check(Verdicts(back[0].text, back[0].about)[0].rule == std::string("crash"), "its crash", back[0].text);
        for (const char* line : { "[version] ArkeyanRuntime 0.1.0, build abc\n", "[game] A, Wii U, port 1\n",
                 "[settings] changed: scale 2\n", "0:00:03.0 [gpu] ERROR: refused\n",
                 "0:00:04.0 vmaCreateImage failed\n", "0:00:05.0 [level] one starts\n", "started 2026-12-31 23:59:58",
                 "[crash] guest function: Draw\n" })
            Check(Has(back[0].text, line), std::string("read back: ") + line, back[0].text);
        for (const auto& [line, part] : { std::pair("Arkeyan.log (part 2 of 4)", 2), std::pair("Log (2/5)", 2),
                 std::pair("[menu] part 1", 0), std::pair("a part of 12/2025", 0) })
            Check(logreceived::PartOf(line) == part, line);
    }
}

int main()
{
    TestStops();
    TestSpeed();
    TestDevices();
    TestNotInTheLog();
    TestMoment();
    TestReceived();
    printf("log_verdict_test: %s\n", g_failures == 0 ? "ok" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
