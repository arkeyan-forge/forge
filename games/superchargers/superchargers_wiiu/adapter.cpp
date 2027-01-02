// The Wii U edition's adapter (runtime/game.h): the portal prompt and the menus, read from the engine's own objects; the
// actions' names on this edition's buttons. What asks an Xbox 360 picture or shader of the adapter stays empty.
#include "game.h"
#include "alchemy/wiiu/nova/objects.h"
#include "host/cheats.h"
#include "../superchargers/superchargers_portal_prompt.h"

namespace
{
    using namespace portalprompt;

    Prompt ReadPortalPrompt()
    {
        return nova::HeldPrompt([](const nova::MagicMoment& moment) {
            return ClassifySuperChargers(moment.state, moment.reason, moment.player);
        });
    }

    constexpr std::string_view IntroMovies[] = { "bumper_atvi", "bumper_vvisions" };
    constexpr std::string_view MenuLevels[] = { "ui/mainmenubackground/mainmenubackground" };
    constexpr uint16_t SkipButtonY = 0x8000; // the top button, the Xbox 360 edition's

    // The F3 menu's Commands page, by the buttons' places on a PC's pad.
    constexpr commands::Row InputRows[] = {
        { "left_up", "Move up", "Haut", nullptr },
        { "left_down", "Move down", "Bas", nullptr },
        { "left_left", "Move left", "Gauche", nullptr },
        { "left_right", "Move right", "Droite", nullptr },
        { "a", "Jump / Drift (vehicle)", "Sauter / Glissade (véhicule)", "a" },
        { "x", "Attack 1", "Attaque 1", "x" },
        { "y", "Attack 2", "Attaque 2", "y" },
        { "b", "Brake / Reverse (vehicle)", "Freiner / Reculer (véhicule)", "b" },
        { "lb", "Drift (vehicle)", "Glissade (véhicule)", "lb" },
        { "rb", "Interact", "Interagir", "rb" },
        { "lt", "Switch Driver (co-op)", "Changer de pilote (coop)", "lt" },
        { "rt", "Accelerate (vehicle)", "Accélérer (véhicule)", "rt" },
        { "back", "My Team", "Mon équipe", "back" },
        { "start", "Pause", "Pause", "start" },
    };

    const game::Adapter g_adapter = { .info = g_gameInfo,
        .ReadPortalPrompt = ReadPortalPrompt,
        .ultrawide = true,
        .SetVoiceLanguage = nullptr, // language.cpp reads the setting itself
        .glyphTextures = {},
        .introMovies = IntroMovies,
        .presentIntervalPacesGame = true,
        .inputRows = InputRows,
        .menuLevels = MenuLevels,
        .storyMovieSkipButton = SkipButtonY,
        .MenuOpen = nova::MenuOpen,
        .cheats = cheats::Gold | cheats::Invincible | cheats::Gates | cheats::Revive | cheats::Multiplier,
        .playOnline = false };
}

const game::Adapter& game::Current() { return g_adapter; }
uint32_t game::Accent() { return 0xF07008; }
bool game::FigureArriving() { return SuperChargersArriving(nova::ReadMagicMoment().state); }
