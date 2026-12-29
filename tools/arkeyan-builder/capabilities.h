// Arkeyan-Builder --capabilities --json: what this builder can do, for the launcher (docs/tools/arkeyan-builder.md).
#pragma once
#include <string>
#include <string_view>

namespace capabilities
{
    // Bump only when the output's shape changes; names are only ever added, never renamed.
    constexpr int Protocol = 1;
    constexpr std::string_view Names[] = {
        "hd_textures",     // --hd-textures off|2x|auto (hd_textures.h)
        "edition_report",  // --edition-report <disc> (edition.h)
        "games_directory", // ARKEYAN_GAMES_DIR (runtime/host/collection/datadir.h)
        "languages",       // --languages <disc>|off (language_layers.h)
    };

    // One line of JSON; `version` is the kit's version, plain (no quote or backslash in a version).
    inline std::string Json(std::string_view version)
    {
        std::string text = "{\"protocol\":" + std::to_string(Protocol) + ",\"builder\":\"" + std::string(version) +
                           "\",\"capabilities\":[";
        for (std::string_view name : Names)
            text += (text.back() == '[' ? "\"" : ",\"") + std::string(name) + "\"";
        return text + "]}\n";
    }
}
