// The Wii U edition's adapter (runtime/game.h): the portal prompt and the menus, read from the engine's own objects; the
// actions' names on this edition's buttons. What asks an Xbox 360 picture or shader of the adapter stays empty.
#include "game.h"
#include "alchemy/shared/swapforce_portal_prompt.h"
#include "alchemy/wiiu/nova/objects.h"
#include "host/cheats.h"
#include "nightmare.h"

namespace
{
    using namespace portalprompt;

    Prompt ReadPortalPrompt()
    {
        return nova::HeldPrompt(
            [](const nova::MagicMoment& moment) { return ClassifySwapForce(moment.state, moment.player); });
    }

    constexpr std::string_view IntroMovies[] = { "gsbp_atvi", "gsbp_alchemy", "gsbp_vvisions" };
    constexpr std::string_view MenuLevels[] = { "ui\\mainmenubackground\\mainmenubackground" };

    // The F3 menu's Commands page, by the buttons' places on a PC's pad.
    constexpr commands::Row InputRows[] = {
        { "left_up", "Move up", "Haut", nullptr },
        { "left_down", "Move down", "Bas", nullptr },
        { "left_left", "Move left", "Gauche", nullptr },
        { "left_right", "Move right", "Droite", nullptr },
        { "a", "Jump", "Sauter", "a" },
        { "x", "Attack 1", "Attaque 1", "x" },
        { "b", "Attack 2", "Attaque 2", "b" },
        { "y", "Attack 3", "Attaque 3", "y" },
        { "rb", "Attack 2", "Attaque 2", "rb" },
        { "lb", "Attack 3", "Attaque 3", "lb" },
        { "lt", "Interact", "Interagir", "lt" },
        { "rt", "Interact", "Interagir", "rt" },
        { "back", "Skylanders Stats", "Stats Skylanders", "back" },
        { "start", "Pause", "Pause", "start" },
    };

    // The mouse once on: attack 1 on the left button, attack 2 on the right, as on the Xbox 360.
    constexpr mouse::Default MouseDefaults[] = { { "x", mouse::Left }, { "b", mouse::Right } };

    const game::Adapter g_adapter = { .info = g_gameInfo,
        .ReadPortalPrompt = ReadPortalPrompt,
        .ultrawide = true,
        .SetVoiceLanguage = nullptr, // language.cpp reads the setting itself
        .glyphTextures = {},
        .introMovies = IntroMovies,
        .presentIntervalPacesGame = true,
        .SetNightmareFromStart = swapforce::SetNightmareFromStart,
        .inputRows = InputRows,
        .mouseDefaults = MouseDefaults,
        .menuLevels = MenuLevels,
        .MenuOpen = nova::MenuOpen,
        .cheats = cheats::Gold | cheats::Invincible | cheats::Revive | cheats::Multiplier,
        .playOnline = false };
}

const game::Adapter& game::Current() { return g_adapter; }
uint32_t game::Accent() { return 0xBFE04A; }
bool game::FigureArriving() { return SwapForceArriving(nova::ReadMagicMoment().state); }
