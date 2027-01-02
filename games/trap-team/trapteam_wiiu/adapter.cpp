// The Wii U edition's adapter (runtime/game.h). What asks an Xbox 360 picture or shader of the adapter stays empty.
#include "game.h"
#include "host/cheats.h"
#include "scripts.h"

namespace
{
    constexpr std::string_view IntroMovies[] = { "atvinewlogo_640", "tfb_logo_640x456", "beenoxlogo" };
    constexpr std::string_view MenuLevels[] = { "title" };
    constexpr uint16_t SkipButtonY = 0x8000; // the top button

    // The F3 menu's Commands page, by the buttons' places on a PC's pad: the Xbox 360 edition's.
    constexpr commands::Row InputRows[] = {
        { "left_up", "Move up", "Haut", nullptr },
        { "left_down", "Move down", "Bas", nullptr },
        { "left_left", "Move left", "Gauche", nullptr },
        { "left_right", "Move right", "Droite", nullptr },
        { "a", "Jump", "Sauter", "a" },
        { "x", "Attack 1", "Attaque 1", "x" },
        { "b", "Attack 2", "Attaque 2", "b" },
        { "y", "Attack 3", "Attaque 3", "y" },
        { "lb", "Attack 3", "Attaque 3", "lb" },
        { "rb", "Attack 2", "Attaque 2", "rb" },
        { "lt", "Switch Skylander / Villain", "Changer Skylander / Vilain", "lt" },
        { "rt", "Interact", "Interagir", "rt" },
        { "back", "Skylander/Villain Stats", "Stats Skylander/Vilain", "back" },
        { "start", "Pause", "Pause", "start" },
    };
    constexpr mouse::Default MouseDefaults[] = { { "x", mouse::Left }, { "b", mouse::Right } };

    const game::Adapter g_adapter = { .info = g_gameInfo,
        .ReadPortalPrompt = scripts::PortalPrompt,
        .ultrawide = true,
        .SetVoiceLanguage = nullptr,
        .glyphTextures = {},
        .introMovies = IntroMovies,
        .SetNightmareFromStart = scripts::SetNightmareFromStart,
        .inputRows = InputRows,
        .mouseDefaults = MouseDefaults,
        .menuLevels = MenuLevels,
        .storyMovieSkipButton = SkipButtonY,
        .MenuOpen = scripts::MenuOpen,
        .menuPointer = true,
        .cheats = cheats::Gold | cheats::Invincible | cheats::Multiplier,
        .playOnline = false,
        .oneLanguage = true };
}

const game::Adapter& game::Current() { return g_adapter; }
uint32_t game::Accent() { return 0xDE0018; }
// As on the Xbox 360: the Toy Box holds a swap only while its last figure is not taken.
bool game::FigureArriving() { return false; }
