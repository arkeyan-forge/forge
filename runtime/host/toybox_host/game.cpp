// The Toy Box's default host (host/toybox_host.h): a game without an adapter (no portal prompt read, no menu level).
#include "game.h"

namespace game
{
    const Adapter& Current()
    {
        static const GameInfo info{};
        static const Adapter adapter{ .info = info,
            .ReadPortalPrompt = nullptr,
            .ultrawide = false,
            .SetVoiceLanguage = nullptr,
            .glyphTextures = {},
            .introMovies = {} };
        return adapter;
    }
    bool FigureArriving() { return false; }
    bool InMenuLevel() { return false; }
    void LevelStarted(std::string_view) {}
}
