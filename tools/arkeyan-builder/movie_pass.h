// The movie pass's clock (AddMovieShaders): its window and its presses count from the game's first file open, not from
// the process start. A slow start (over 90 s before the first archive on one Windows PC) used to take the whole window.
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace arkeyan_builder
{
    // The first word of the @warn event of a short movie pass that still installed the game (game.txt movie_short=warn);
    // the launcher tells the player with its own words.
    constexpr const char* MoviesIncomplete = "movies-incomplete";

    // Android: the movie pass's run of the game, which the launcher installs and starts (@run-game): one item per line,
    // "apk", "package", "argument", "environment NAME=value", "exit_file" (the game writes it when it ends). Empty when
    // a value holds a line break.
    inline std::string GameRunRequest(const std::string& apk, const std::string& package,
        const std::vector<std::string>& arguments, const std::vector<std::pair<std::string, std::string>>& environment,
        const std::string& exitFile)
    {
        std::string text = "apk " + apk + "\npackage " + package + "\n";
        for (const std::string& argument : arguments)
            text += "argument " + argument + "\n";
        for (const auto& [name, value] : environment)
            text += "environment " + name + "=" + value + "\n";
        text += "exit_file " + exitFile + "\n";
        size_t lines = 3 + arguments.size() + environment.size();
        if (std::count(text.begin(), text.end(), '\n') != std::ptrdiff_t(lines) || text.find('\r') != std::string::npos)
            return {};
        return text;
    }

    class MoviePassClock
    {
    public:
        using Clock = std::chrono::steady_clock;
        static constexpr std::chrono::seconds StartLimit{ 300 }; // from the process start to the first file open
        static constexpr std::chrono::seconds Window{ 120 }; // from the first file open
        enum class State
        {
            Starting,
            Running,
            NoStart, // no file opened within StartLimit
            TimedOut, // Window passed after the first file open
        };

        // `presses`: game.txt's movie_press, "<button>:<seconds>[:<hold>]" items separated by commas.
        MoviePassClock(const std::string& presses, Clock::time_point launch) : m_launch(launch)
        {
            size_t start = 0;
            while (start < presses.size())
            {
                size_t end = presses.find(',', start);
                std::string item = presses.substr(start, end == std::string::npos ? std::string::npos : end - start);
                size_t colon = item.find(':');
                if (colon != std::string::npos)
                {
                    size_t hold = item.find(':', colon + 1);
                    std::string line = item.substr(0, colon);
                    if (hold != std::string::npos)
                        line += item.substr(hold);
                    m_presses.push_back({ std::chrono::duration<double>(atof(item.c_str() + colon + 1)), line });
                }
                if (end == std::string::npos)
                    break;
                start = end + 1;
            }
            std::stable_sort(
                m_presses.begin(), m_presses.end(), [](const Press& a, const Press& b) { return a.at < b.at; });
        }

        // New text of the run's log; the game's first "[file] open" line starts the clock.
        void Feed(std::string_view text, Clock::time_point now)
        {
            if (m_started)
                return;
            m_line += text;
            if (m_line.find("[file] open ") != std::string::npos)
            {
                m_started = true;
                m_start = now;
                m_line.clear();
            }
            else if (size_t newline = m_line.rfind('\n'); newline != std::string::npos)
                m_line.erase(0, newline + 1); // only a line still being written can hold it
        }

        State Check(Clock::time_point now) const
        {
            if (!m_started)
                return now - m_launch > StartLimit ? State::NoStart : State::Starting;
            return now - m_start > Window ? State::TimedOut : State::Running;
        }

        // The press-file lines ("<button>[:<hold>]", host/input.cpp's ARKEYAN_PRESS_FILE) due by `now`, each given once.
        std::vector<std::string> DuePresses(Clock::time_point now)
        {
            std::vector<std::string> due;
            for (; m_started && m_next < m_presses.size() && now - m_start >= m_presses[m_next].at; m_next++)
                due.push_back(m_presses[m_next].line);
            return due;
        }

        bool Started() const { return m_started; }
        // Seconds from the process start to the first file open.
        uint64_t StartSeconds() const
        {
            return uint64_t(std::chrono::duration_cast<std::chrono::seconds>(m_start - m_launch).count());
        }
        // Seconds of the window used so far (0 before the first file open).
        uint64_t WindowSeconds(Clock::time_point now) const
        {
            return m_started ? uint64_t(std::chrono::duration_cast<std::chrono::seconds>(now - m_start).count()) : 0;
        }

    private:
        struct Press
        {
            std::chrono::duration<double> at;
            std::string line;
        };
        Clock::time_point m_launch, m_start;
        bool m_started = false;
        std::string m_line;
        std::vector<Press> m_presses;
        size_t m_next = 0;
    };
}
