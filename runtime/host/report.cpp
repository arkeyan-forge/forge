#include "host/report.h"
#include "host/log_text.h"
#include "host/log_verdict.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace
{
    bool WordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

    bool MatchesAt(const std::string& text, size_t at, const std::string& needle)
    {
        if (at + needle.size() > text.size())
            return false;
        for (size_t i = 0; i < needle.size(); i++)
            if (std::tolower(static_cast<unsigned char>(text[at + i])) !=
                std::tolower(static_cast<unsigned char>(needle[i])))
                return false;
        return true;
    }

    struct Rule
    {
        std::string needle, replacement;
        bool word; // a name: whole words only
    };

    void AddRule(std::vector<Rule>& rules, const std::string& needle, const std::string& replacement, bool word)
    {
        if (needle.empty())
            return;
        for (const Rule& rule : rules)
            if (rule.needle == needle)
                return;
        rules.push_back({ needle, replacement, word });
    }

    // A path with its two separator spellings, without a trailing separator.
    void AddPath(std::vector<Rule>& rules, std::string path, const std::string& replacement)
    {
        while (path.size() > 1 && (path.back() == '/' || path.back() == '\\'))
            path.pop_back();
        if (path.size() < 2)
            return;
        std::string forward = path, back = path;
        std::replace(forward.begin(), forward.end(), '\\', '/');
        std::replace(back.begin(), back.end(), '/', '\\');
        for (const std::string& spelling : { path, forward, back })
            AddRule(rules, spelling, replacement, false);
    }

    std::string Read(const fs::path& file)
    {
        std::ifstream stream(file, std::ios::binary);
        std::ostringstream text;
        text << stream.rdbuf();
        return std::move(text).str();
    }

    // The fault block of this run's log, else of the run before (a crash ends a run; the next start moves its log aside).
    std::string LastCrash(const report::Sources& sources, std::string& from)
    {
        from = "this run";
        std::string crash = report::CrashDetails(Read(sources.log));
        if (crash.empty())
        {
            crash = report::CrashDetails(Read(sources.previousLog));
            from = "the previous run";
        }
        return crash;
    }

    [[gnu::format(strftime, 1, 0)]] std::string Stamp(const char* format)
    {
        std::time_t now = std::time(nullptr);
        std::tm parts{};
#ifdef _WIN32
        localtime_s(&parts, &now);
#else
        localtime_r(&now, &parts);
#endif
        char text[32] = {};
        std::strftime(text, sizeof(text), format, &parts);
        return text;
    }

    void Section(std::string& out, const std::string& title, const std::string& text)
    {
        out += "===== " + title + " =====\n" + (text.empty() ? "(empty or not found)\n" : text);
        if (out.back() != '\n')
            out += '\n';
        out += '\n';
    }

    logtext::About AboutRun(const report::Sources& sources)
    {
        logtext::About about;
        about.game = sources.game + " " + sources.gameVersion;
        about.running = true; // the game asks for its own report
        return about;
    }

    // launcher.ini with each secret or way to reach a player as "<hidden>" (as the launcher's own report), and every absolute
    // folder it names (a disc image's own folder) added to `folders`.
    std::string HideSettings(const std::string& text, std::vector<std::string>& folders)
    {
        std::istringstream lines(text);
        std::string out;
        for (std::string line; std::getline(lines, line);)
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            size_t equals = line.find('=');
            if (equals != std::string::npos)
            {
                std::string key = line.substr(0, equals), value = line.substr(equals + 1);
                key.erase(key.find_last_not_of(" \t") + 1);
                value.erase(0, value.find_first_not_of(" \t"));
                std::transform(key.begin(), key.end(), key.begin(),
                    [](char c) { return char(std::tolower(static_cast<unsigned char>(c))); });
                for (const char* secret : { "password", "address", "room", "token", "secret" })
                    if (key == secret)
                        line = line.substr(0, equals + 1) + "<hidden>";
                bool absolute = value.starts_with('/') || value.starts_with('\\') ||
                                (value.size() > 2 && value[1] == ':' && (value[2] == '/' || value[2] == '\\'));
                if (key == "iso")
                    value.erase(std::min(value.size(), value.find_last_of("/\\")));
                if (absolute && value.size() > 3) // never a bare drive: "D:" would be all over the report
                    folders.push_back(value);
            }
            out += line + "\n";
        }
        return out;
    }
}

std::string report::Redact(const std::string& text, const Identity& who)
{
    std::vector<Rule> rules;
    for (const std::string& folder : who.folders)
        AddPath(rules, folder, "<folder>");
    AddPath(rules, who.home, "~");
    if (!who.user.empty())
    {
        AddPath(rules, "/Users/" + who.user, "~");
        AddPath(rules, "/home/" + who.user, "~");
        AddPath(rules, "C:\\Users\\" + who.user, "~");
    }
    if (!who.computer.empty())
    {
        AddRule(rules, who.computer, "<computer>", true);
        if (size_t dot = who.computer.find('.'); dot != std::string::npos && dot > 0)
            AddRule(rules, who.computer.substr(0, dot), "<computer>", true);
    }
    AddRule(rules, who.user, "<user>", true);
    // The longest first: a whole path before the name it ends with.
    std::stable_sort(
        rules.begin(), rules.end(), [](const Rule& a, const Rule& b) { return a.needle.size() > b.needle.size(); });

    std::string out;
    out.reserve(text.size());
    for (size_t at = 0; at < text.size();)
    {
        const Rule* match = nullptr;
        for (const Rule& rule : rules)
        {
            if (!MatchesAt(text, at, rule.needle))
                continue;
            if (rule.word && ((at > 0 && WordChar(text[at - 1])) ||
                                 (at + rule.needle.size() < text.size() && WordChar(text[at + rule.needle.size()]))))
                continue;
            match = &rule;
            break;
        }
        if (match != nullptr)
        {
            out += match->replacement;
            at += match->needle.size();
        }
        else
            out += text[at++];
    }
    return logtext::HideAddresses(out);
}

report::Identity report::CurrentIdentity()
{
    Identity who;
#ifdef _WIN32
    if (const char* profile = std::getenv("USERPROFILE"))
        who.home = profile;
    char name[256] = {};
    DWORD size = DWORD(sizeof(name));
    if (GetUserNameA(name, &size))
        who.user = name;
    size = DWORD(sizeof(name));
    if (GetComputerNameA(name, &size))
        who.computer = name;
#else
    if (const passwd* entry = getpwuid(getuid())) // NOLINT(concurrency-mt-unsafe)
    {
        who.user = entry->pw_name != nullptr ? entry->pw_name : "";
        who.home = entry->pw_dir != nullptr ? entry->pw_dir : "";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && who.home.empty()) // NOLINT(concurrency-mt-unsafe)
        who.home = home;
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) == 0)
        who.computer = name;
#endif
    return who;
}

std::string report::CrashDetails(const std::string& log) { return logtext::CrashDetails(log); }

std::string report::Build(const Sources& sources, const Identity& who, size_t maxLogBytes)
{
    const std::string log = Read(sources.log);
    std::string crashFrom;
    const std::string crash = LastCrash(sources, crashFrom);

    std::string out = "Game problem report\n";
    out += "Generated: " + Stamp("%Y-%m-%d %H:%M:%S") + "\n";
    out += "Game: " + sources.game + " " + sources.gameVersion + "\n";
    out += crash.empty() ? "Last crash: none in the logs\n" : "Last crash: yes (" + crashFrom + "), see below\n";
    out += "\n";

    const std::string previous = Read(sources.previousLog);
    Section(out, "Summary", logtext::WithEarlierRun(logtext::Summary(log, AboutRun(sources)), previous));
    Section(out, crash.empty() ? "last crash" : "last crash (" + crashFrom + ")",
        crash.empty() ? "(no crash in the logs)" : crash);
    Identity hidden = who;
    Section(out, "launcher.ini", HideSettings(Read(sources.settingsFile), hidden.folders));
    Section(out, "Arkeyan.log", logtext::CutMiddle(log, maxLogBytes));
    Section(out, "Arkeyan.prev.log", logtext::CutMiddle(previous, maxLogBytes));
    Section(out, "skylauncher-game.log", logtext::CutMiddle(Read(sources.launcherLog), maxLogBytes));

    while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
        out.pop_back();
    return Redact(out, hidden) + "\n";
}

std::string report::ClipboardLog(const Sources& sources, const Identity& who, size_t maxBytes)
{
    Identity hidden = who;
    HideSettings(Read(sources.settingsFile), hidden.folders);
    // Hidden before the cut to size: a name may be shorter than what stands for it.
    auto log = [&hidden](
                   const fs::path& file) { return Redact(logtext::CutMiddle(Read(file), 8 * 1024 * 1024), hidden); };
    const logtext::About about = AboutRun(sources);
    return logtext::Report(log(sources.log), about.game, about,
        { log(sources.previousLog), sources.previousLog.filename().string(), about.game }, {}, maxBytes);
}

std::string report::FileName(const std::string& gameId)
{
    return gameId + "-report-" + Stamp("%Y%m%d-%H%M%S") + ".txt";
}
