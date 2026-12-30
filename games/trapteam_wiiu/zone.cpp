// The levels: which one starts (the Toy Box, the launcher), and ARKEYAN_LEVEL=<level> (test aid): the level that opens
// instead of a new game's first (or of the one ARKEYAN_LEVEL_FROM names).
#include "scripts.h"
#include "alchemy/wiiu/engine.h"
#include "game.h"
#include "gpu/draw.h"
#include "host/env.h"
#include "wiiu/guest.h"
#include <cctype>
#include <cstdio>
#include <string>

namespace
{
    constexpr std::string_view FirstLevel = "level_313_tutorial";

    // The level a load names ("level/Title" at the start, then "Level_027_Tutorial" alone); empty for the other archives,
    // whose folder comes first (character/, item/).
    std::string LevelOf(uint32_t path)
    {
        std::string name;
        for (uint16_t c; path != 0 && name.size() < 128 && (c = g_memory.Read<uint16_t>(path)) != 0; path += 2)
            name += c < 0x80 ? char(std::tolower(c)) : '?';
        if (name.starts_with("level/"))
            return name.substr(6);
        return name.find('/') == std::string::npos ? name : std::string();
    }

    std::string Setting(const char* variable)
    {
        const char* value = arkeyanenv::Get(variable);
        std::string name = value != nullptr ? value : "";
        for (char& c : name)
            c = char(std::tolower(uint8_t(c)));
        return name;
    }

    // The level the test aid asks for, as the game names one; 0 without it.
    uint32_t WantedLevel()
    {
        static const uint32_t path = []() -> uint32_t {
            const std::string text = Setting("ARKEYAN_LEVEL");
            if (text.empty())
                return 0;
            const uint32_t address = g_memory.SystemAlloc(uint32_t(text.size() + 1) * 2, 4);
            for (size_t i = 0; i <= text.size(); i++)
                g_memory.Write<uint16_t>(address + uint32_t(i) * 2, uint16_t(text.c_str()[i]));
            return address;
        }();
        return path;
    }
}

// (load, the archive's path in UTF-16, which half of the memory it goes to): every level, character and item.
WIIU_ORIGINAL(convertFilename__Q2_7tfbGame11loadContextFPCUsi);
WIIU_HOOK(convertFilename__Q2_7tfbGame11loadContextFPCUsi)
{
    static const std::string from = [] {
        std::string level = Setting("ARKEYAN_LEVEL_FROM");
        return level.empty() ? std::string(FirstLevel) : level;
    }();
    std::string level = LevelOf(ctx.r4.u32);
    if (level == from && WantedLevel() != 0)
    {
        ctx.r4.u64 = WantedLevel();
        level = LevelOf(WantedLevel());
        fprintf(stderr, "[level] %s instead of %s (ARKEYAN_LEVEL)\n", level.c_str(), from.c_str());
    }
    if (!level.empty())
    {
        scripts::LevelStarted();
        game::LevelStarted(level);
        gpu::WaitForPipelineList("level");
    }
    WIIU_CALL_ORIGINAL(convertFilename__Q2_7tfbGame11loadContextFPCUsi);
}
