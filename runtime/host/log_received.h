#pragma once

// The game log inside what a player sent (tools/read_log.cpp): a log file, a report, a whole issue or comment, in one
// or several parts. Text in, text out.
#include "host/log_text.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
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

    // The game's log of a report with several files ("===== name ====="), its crash report added when the log misses it.
    inline Log FromReport(const std::string& text)
    {
        Log log;
        std::string before, crash, left;
        std::string* into = &before;
        bool found = false;
        for (size_t at = 0; at < text.size();)
        {
            const size_t end = std::min(text.find('\n', at), text.size());
            const std::string_view line = std::string_view(text).substr(at, end - at);
            at = end + 1;
            if (line.starts_with("===== ") || line.starts_with("=== "))
            {
                const std::string_view name = line.substr(line.find(' ') + 1);
                const bool game = name.starts_with("Game log: ") || name.starts_with("Arkeyan.log") ||
                                  name.starts_with("arkeyan-game.log");
                into = game && !found ? &log.text : name.starts_with("last crash (this run)") ? &crash : &left;
                found = found || game;
                if (into == &log.text && name.starts_with("Game log: "))
                {
                    log.about.game = name.substr(10, name.find(',') - 10);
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
            }
            into->append(line) += '\n';
        }
        if (!found)
            log.text = before;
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
                          logtext::WithoutTime(line).size() != line.size() || line.starts_with("Launcher: ") ||
                          line.starts_with("Kit: ");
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
