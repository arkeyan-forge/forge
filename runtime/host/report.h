#pragma once

// The "Report a problem" file of the game (docs/runtime/host/gamemenu.md): one text file with what happened, the crash,
// the system's details, the log (logtext::Report) and launcher.ini. The home folder and the account and computer names
// are replaced (Redact), so the file can be sent as it is.
#include <filesystem>
#include <string>
#include <vector>

namespace report
{
    // What identifies the player on this machine, to be removed from the text.
    struct Identity
    {
        std::string home;     // the home folder (the user's own, on any system)
        std::string user;     // the account name
        std::string computer; // the machine's name
        std::vector<std::string> folders; // other folders that name the player (launcher.ini's disc and Games folders)
    };

    // Each of `folders` as "<folder>", the home folder as "~" (every spelling of its path, and /Users/<name>, /home/<name>,
    // C:\Users\<name>), then the account name as "<user>" and the computer's name as "<computer>", whole words only,
    // case-insensitive. Nothing else changes.
    std::string Redact(const std::string& text, const Identity& who);

    // This machine's identity.
    Identity CurrentIdentity();

    // logtext::CrashDetails.
    std::string CrashDetails(const std::string& log);

    // The files a report is made of; one that is missing is left out.
    struct Sources
    {
        std::string game; // "Skylanders: Spyro's Adventure"
        std::string gameVersion;
        std::filesystem::path log, previousLog, launcherLog, settingsFile;
    };

    // The whole report, redacted: ClipboardLog's text, then launcher.ini, whose online address, password, room, token and
    // secret show as "<hidden>"; the folders it names are added to `who.folders`.
    std::string Build(const Sources& sources, const Identity& who, size_t maxBytes = 1024 * 1024);

    // The game log to paste in a bug report (logtext::Report), at most `maxBytes` in all (a GitHub issue holds about
    // 65,000 characters), redacted as Build.
    std::string ClipboardLog(const Sources& sources, const Identity& who, size_t maxBytes = 60 * 1024);

    // "<game id>-report-<yyyymmdd-hhmmss>.txt".
    std::string FileName(const std::string& gameId);
}
