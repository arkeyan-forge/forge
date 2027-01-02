// The Wii U edition's adapter (runtime/game.h). What asks an Xbox 360 picture or shader of the adapter stays empty.
#include "game.h"
#include "host/cheats.h"
#include "scripts.h"

namespace
{
    constexpr std::string_view IntroMovies[] = { "atvinewlogo_640", "tfb_logo_640x456" };
    constexpr std::string_view MenuLevels[] = { "title" };
    constexpr uint16_t SkipButtonY = 0x8000; // the top button

    // The F3 menu's Commands page, by the buttons' places on a PC's pad: the Xbox 360 edition's.
    constexpr commands::Row InputRows[] = {
        { "left_up", "Move up", "Haut", nullptr },
        { "left_down", "Move down", "Bas", nullptr },
        { "left_left", "Move left", "Gauche", nullptr },
        { "left_right", "Move right", "Droite", nullptr },
        { "a", "1st Power / Accept", "1er pouvoir / Accepter", "a" },
        { "x", "2nd Power", "2e pouvoir", "x" },
        { "y", "Use / Talk", "Utiliser / Parler", "y" },
        { "b", "Special Power / Back", "Pouvoir spécial / Retour", "b" },
        { "back", "Skylander Info", "Infos du Skylander", "back" },
        { "start", "Pause", "Pause", "start" },
    };
    constexpr mouse::Default MouseDefaults[] = { { "a", mouse::Left }, { "x", mouse::Right } };

    const game::Adapter g_adapter = { .info = g_gameInfo,
        .ReadPortalPrompt = scripts::PortalPrompt,
        .ultrawide = true,
        .SetVoiceLanguage = nullptr,
        .glyphTextures = {},
        .introMovies = IntroMovies,
        .inputRows = InputRows,
        .mouseDefaults = MouseDefaults,
        .menuLevels = MenuLevels,
        .storyMovieSkipButton = SkipButtonY,
        .MenuOpen = scripts::MenuOpen,
        .menuPointer = true,
        .cheats = cheats::Gold | cheats::Invincible | cheats::Gates | cheats::Revive | cheats::Multiplier,
        .playOnline = false };
}

const game::Adapter& game::Current() { return g_adapter; }
uint32_t game::Accent() { return 0x6BBAFF; }
bool game::FigureArriving() { return scripts::FigureArriving(); }
