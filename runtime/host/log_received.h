#pragma once

// The game log inside what a player sent (tools/read_log.cpp): a log file, a report, a whole issue or comment, in one
// or several parts. Text in, text out.
#include "host/log_text.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace logreceived
{
    // "Game log, part 2/7", "(part 2 of 4)", "Log (2/5)": the 2, or 0.
    inline int PartOf(std::string_view line)
    {
        if (line.find("part ") == std::string_view::npos && line.find("Log (") == std::string_view::npos)
            return 0;
        for (size_t at = line.find_first_of("0123456789"); at != std::string_view::npos;
            at = line.find_first_of("0123456789", at + 1))
        {
            int part = 0, count = 0;
            const std::string rest(line.substr(at, 24));
            if ((sscanf(rest.c_str(), "%d/%d", &part, &count) == 2 ||
                    sscanf(rest.c_str(), "%d of %d", &part, &count) == 2) &&
                part >= 1 && part <= count && count < 100)
                return part;
        }
        return 0;
    }

    struct Log
    {
        bool captured = false; // the launcher's copy, which says when the game is over
        std::string text;
        logtext::About about;
    };

    // A line of logtext::Report, "[18:05:28] [gpu/WARN]: text", as the game wrote it: "0:00:12.0 [gpu] WARNING: text".
    // `start`: the time of day the run started at, in seconds. Any other line comes back as it is.
    inline std::string Written(std::string_view line, int start)
    {
        const std::string whole(line);
        std::string time;
        int hour = 0, minute = 0, second = 0, used = 0;
        if (sscanf(whole.c_str(), "[%2d:%2d:%2d] %n", &hour, &minute, &second, &used) == 3 && used > 0)
        {
            const int at = (hour * 3600 + minute * 60 + second - start + 86400) % 86400;
            char text[40];
            snprintf(text, sizeof(text), "%d:%02d:%02d.0 ", at / 3600, at / 60 % 60, at % 60);
            time = text;
            line.remove_prefix(size_t(used));
        }
        const size_t slash = line.find('/'), end = line.find("]: ");
        if (!line.starts_with('[') || end == std::string_view::npos || slash > end)
            return whole;
        const std::string_view tag = line.substr(1, slash - 1), level = line.substr(slash + 1, end - slash - 1);
        const bool error = level == "ERROR", warning = level == "WARN";
        if (!error && !warning && level != "INFO")
            return whole;
        const std::string text(line.substr(end + 3));
        std::string words = tag == "main" ? "" : tag == "launcher" ? "# " : "[" + std::string(tag) + "] ";
        const logtext::Level said = logtext::LevelOf(words + text);
        if (error && said != logtext::Level::Error)
            words += "ERROR: ";
        else if (warning && said != logtext::Level::Warning)
            words += "WARNING: ";
        return time + words + text;
    }

    // The game's log of a report with several parts ("-- name --", "===== name =====" before 0.10.3), its crash report
    // added when the log misses it, and the lines its header says in their place.
    inline Log FromReport(const std::string& text)
    {
        // The header's rows, and the start of the line each one stands for.
        constexpr std::pair<std::string_view, std::string_view> Rows[] = { { "Version: ", "[version] " },
            { "OS: ", "[system] " }, { "CPU: ", "[system] CPU " }, { "Device: ", "[device] " }, { "Game: ", "[game] " },
            { "Settings: ", "[settings] changed: " } };
        Log log;
        std::string before, crash, left, header;
        const bool rows = text.starts_with("---- Arkeyan ");
        int start = 0;
        std::string* into = &before;
        bool found = false;
        for (size_t at = 0; at < text.size();)
        {
            const size_t end = std::min(text.find('\n', at), text.size());
            const std::string_view line = std::string_view(text).substr(at, end - at);
            at = end + 1;
            if (line.starts_with("===== ") || line.starts_with("=== ") || (rows && line.starts_with("-- ")))
            {
                const std::string_view name = line.substr(line.find(' ') + 1);
                const size_t title = name.starts_with("Game log: ") ? 10 : name.starts_with("Log: ") ? 5 : 0;
                const bool game = title > 0 || name.starts_with("Arkeyan.log") || name.starts_with("arkeyan-game.log");
                into = game && !found                                                              ? &log.text
                       : name.starts_with("last crash (this run)") || (rows && name == "Crash --") ? &crash
                       : rows && name == "System Details --" && !found                             ? &before
                                                                                                   : &left;
                found = found || game;
                if (into == &log.text && title > 0)
                {
                    log.about.game = name.substr(title, name.find(',') - title);
                    log.captured = name.find("arkeyan-game.log") != std::string_view::npos;
                }
                continue;
            }
            if (into == &before)
            {
                if (line.starts_with("Launcher: "))
                    log.about.launcher = line.substr(10);
                else if (line.starts_with("Kit: "))
                    log.about.kit = line.substr(5);
                else if (int hour = 0, minute = 0, second = 0;
                    rows && line.starts_with("Started: ") &&
                    sscanf(std::string(line).c_str(), "Started: %*d-%*d-%*d %d:%d:%d", &hour, &minute, &second) == 3)
                {
                    start = hour * 3600 + minute * 60 + second;
                    header.append("[log] a report, started ").append(line.substr(9)) += " (local time)\n";
                }
                for (const auto& [row, tag] : Rows)
                    if (rows && line.starts_with(row))
                        header.append(tag).append(line.substr(row.size())) += '\n';
            }
            into->append(rows && into == &log.text ? Written(line, start) : std::string(line)) += '\n';
        }
        log.text = found ? header + log.text : before;
        if (logtext::CrashDetails(log.text).empty())
            log.text += crash;
        log.about.running = log.captured && log.text.find("\n# exit code ") == std::string::npos;
        return log;
    }

    // Each log in `texts`, its parts put together: a part 1, or a text that is no part, starts another one.
    inline std::vector<Log> Logs(const std::vector<std::string>& texts)
    {
        std::vector<std::string> whole;
        for (const std::string& text : texts)
        {
            std::string kept;
            int part = 0;
            bool started = false;
            for (size_t at = 0; at < text.size();)
            {
                const size_t end = std::min(text.find('\n', at), text.size());
                std::string_view line = std::string_view(text).substr(at, end - at);
                at = end + 1;
                if (line.ends_with('\r'))
                    line.remove_suffix(1);
                if (!started && part == 0)
                    part = PartOf(line);
                if (line.starts_with("```") || line.starts_with("<details>") || line.starts_with("</details>"))
                    continue;
                // What the player wrote comes before the log.
                started = started || line.starts_with('[') || line.starts_with("# ") || line.starts_with("===") ||
                          line.starts_with("---- Arkeyan ") || logtext::WithoutTime(line).size() != line.size() ||
                          line.starts_with("Launcher: ") || line.starts_with("Kit: ");
                if (started && !line.starts_with("### "))
                    kept.append(line) += '\n';
            }
            if (part > 1 && !whole.empty())
                whole.back() += kept;
            else
                whole.push_back(std::move(kept));
        }
        std::vector<Log> logs;
        logs.reserve(whole.size());
        for (const std::string& text : whole)
            logs.push_back(FromReport(text));
        return logs;
    }
}
