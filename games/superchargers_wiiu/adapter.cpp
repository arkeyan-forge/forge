// The Wii U edition's adapter (runtime/game.h): the portal prompt and the menus, read from the engine's own objects; the
// actions' names on this edition's buttons. What asks an Xbox 360 picture or shader of the adapter stays empty.
#include "game.h"
#include "engine.h"
#include "host/cheats.h"
#include "host/collection/presence.h"
#include "host/portal.h"
#include "host/toybox.h"
#include "memory.h"
#include "wiiu/gx2/gx2.h"
#include "../superchargers/superchargers_portal_prompt.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace
{
    using namespace portalprompt;

    // Fxaa.igz: c4.zw of the vertex shader; c1 and c2, c8.x and c9.x of the pixel shader.
    const bool g_edgeFilter =
        (wiiu::gx2::SetEdgeFilter(
             { .pixelShader = 0x29BD8AD3EE34C29B, .vertexTexel = 18, .pixelSteps = 4, .threshold = 32, .minimum = 36 }),
            true);

    // CMagicMoment, the "place your Skylander" screen: what it does, why, and for whom.
    struct MagicMoment
    {
        uint32_t state = 0, reason = 0, player = ~0u;
        bool operator==(const MagicMoment&) const = default;
    };

    MagicMoment ReadMagicMoment()
    {
        if (g_memory.base == nullptr)
            return {};
        const uint32_t instance = superchargers::Global("_Instance__12CMagicMoment");
        if (instance == 0)
            return {};
        static const uint32_t state = superchargers::FieldOffset("k_magicMomentState__Q2_12CMagicMoment10MetaFields"),
                              reason = superchargers::FieldOffset("k_reason__Q2_12CMagicMoment10MetaFields"),
                              player = superchargers::FieldOffset("k_currentPlayerId__Q2_12CMagicMoment10MetaFields");
        if (state == 0 || reason == 0 || player == 0)
            return {};
        return { g_memory.Read<uint32_t>(instance + state), g_memory.Read<uint32_t>(instance + reason),
            g_memory.Read<uint32_t>(instance + player) };
    }

    // The vehicle's intro passes through Idle for its driver even with the Skylander on the portal, and the game reads the
    // figure about a second later: a prompt counts once it has held this long (the Xbox 360 edition's measure).
    constexpr std::chrono::milliseconds PromptHold{ 2500 };

    Prompt ReadPortalPrompt()
    {
        const MagicMoment moment = ReadMagicMoment();
        static MagicMoment logged{ ~0u, ~0u, ~0u };
        if (PortalLogEnabled() && moment != logged)
            fprintf(stderr, "[toybox] portal prompt: magic moment state %u, player %d, reason %u\n", moment.state,
                int32_t(moment.player), moment.reason);
        logged = moment;
        static Prompt last;
        static std::chrono::steady_clock::time_point since;
        const auto now = std::chrono::steady_clock::now();
        const Prompt prompt = ClassifySuperChargers(moment.state, moment.reason, moment.player);
        if (!(prompt == last))
        {
            last = prompt;
            since = now;
        }
        return now - since >= PromptHold ? prompt : Prompt{};
    }

    // CGuiManager: the pause menu, the options, the shops (one flag a screen; a third context has the loading's).
    bool MenuOpen()
    {
        const uint32_t manager = g_memory.base != nullptr ? superchargers::Global("_Instance__11CGuiManager") : 0;
        if (manager == 0)
            return false;
        static const uint32_t active = superchargers::FieldOffset("k_activeContext__Q2_11CGuiManager10MetaFields"),
                              opened = superchargers::FieldOffset("k_menuOpened__Q2_11CGuiManager10MetaFields");
        if (active == 0 || opened == 0)
            return false;
        const auto context = g_memory.Read<uint32_t>(manager + active);
        return context < 2 && g_memory.Read<uint8_t>(manager + opened + context) != 0;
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
        .MenuOpen = MenuOpen,
        .cheats = cheats::Gold | cheats::Invincible | cheats::Gates,
        .playOnline = false };

    std::mutex g_levelMutex;
    std::string g_level;
    std::atomic<bool> g_inMenuLevel{ true }; // no level yet: the logos and the title
}

const game::Adapter& game::Current() { return g_adapter; }
uint32_t game::Accent() { return 0xF07008; }
bool game::FigureArriving() { return SuperChargersArriving(ReadMagicMoment().state); }
bool game::InMenuLevel() { return g_inMenuLevel; }
bool game::InMenu() { return g_inMenuLevel || MenuOpen(); }

void game::LevelStarted(std::string_view name)
{
    std::lock_guard lock(g_levelMutex);
    if (g_level == name)
        return;
    g_level = name;
    g_inMenuLevel = std::ranges::find(MenuLevels, name) != std::end(MenuLevels);
    presence::LevelStarted(name, g_inMenuLevel);
    fprintf(stderr, "[level] %.*s starts\n", int(name.size()), name.data());
    ToyboxLevelStarted();
}

void game::CopyCurrentLevel(char* text, size_t capacity)
{
    if (capacity == 0)
        return;
    std::lock_guard lock(g_levelMutex);
    text[g_level.copy(text, capacity - 1)] = 0;
}
