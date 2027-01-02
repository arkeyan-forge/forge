#include "launcher.h"
#include "host/env.h"
#include "host/collection/datadir.h"
#include <SDL3/SDL.h>

namespace
{
    std::string_view Trim(std::string_view text)
    {
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
            text.remove_prefix(1);
        while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
            text.remove_suffix(1);
        return text;
    }

}

std::string LauncherConfigPath()
{
    // ARKEYAN_SETTINGS=<file> (or ARKEYAN_LAUNCHER_INI): settings from that file instead (a test run's own; a missing or empty
    // value means none), so test runs do not read the player's launcher.ini.
    for (const char* name : { "ARKEYAN_SETTINGS", "ARKEYAN_LAUNCHER_INI" })
        if (const char* file = arkeyanenv::Get(name))
            return file;
    return datadir::Text(datadir::LauncherIni());
}

LauncherConfig LoadLauncherConfig(const std::string& path)
{
    LauncherConfig config;
    size_t size = 0;
    char* data = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
    if (data == nullptr)
        return config;

    std::string_view text(data, size);
    std::string section;
    while (!text.empty())
    {
        size_t end = text.find('\n');
        std::string_view line = Trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);

        if (line.empty() || line.front() == '#' || line.front() == ';')
            continue;
        if (line.front() == '[' && line.back() == ']')
        {
            section = Trim(line.substr(1, line.size() - 2));
            continue;
        }
        size_t equals = line.find('=');
        if (equals != std::string_view::npos)
            config[section][std::string(Trim(line.substr(0, equals)))] = Trim(line.substr(equals + 1));
    }
    SDL_free(data);
    return config;
}

bool SaveLauncherConfig(const std::string& path, const LauncherConfig& config)
{
    std::string text = "# Launcher settings: one [section] per game.\n";
    for (const auto& [section, values] : config)
    {
        if (values.empty())
            continue;
        if (!section.empty())
            text.append("\n[").append(section).append("]\n");
        for (const auto& [key, value] : values)
            text.append(key).append("=").append(value).append("\n");
    }
    return SDL_SaveFile(path.c_str(), text.data(), text.size());
}
