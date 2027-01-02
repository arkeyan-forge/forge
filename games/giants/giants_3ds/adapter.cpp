// The 3DS edition's adapter (runtime/game.h). What asks an Xbox 360 picture or shader of the adapter stays empty.
#include "3ds/portal_prompt.h"
#include "3ds/screens.h"
#include "game.h"

namespace
{
    const game::Adapter g_adapter = { .info = g_gameInfo,
        .ReadPortalPrompt = ctr::ReadPortalPrompt,
        .ultrawide = true,
        .SetVoiceLanguage = nullptr,
        .glyphTextures = {},
        .introMovies = {},
        .inputRows = ctr::screens::Commands,
        .playOnline = false,
        .oneLanguage = true };
}

const game::Adapter& game::Current() { return g_adapter; }
uint32_t game::Accent() { return g_gameInfo.glow; }
bool game::FigureArriving() { return false; }
