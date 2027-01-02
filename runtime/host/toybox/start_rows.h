#pragma once

// The F3 menu's settings the game reads once, as it starts (docs/runtime/host/gamemenu.md, "Settings"): Arkeyan
// Launcher's own keys and values in launcher.ini, for a player who never opens it. No window, no SDL: tested alone.
#include "host/launcher.h"
#include <string>
#include <string_view>
#include <vector>

namespace startrows
{
    enum class Id
    {
        Language,
        Voices,
        Controllers,
        ButtonPictures,
        Nightmare,
        FourPlayers,
        SharePickups,
        WindowSize,
        PortalMode,
        PortalOutput,
        AutoOpen,
        KeepCopies,
        ShareCollection,
        Count
    };

    // What the game and the computer have of these settings.
    struct Offer
    {
        bool voices = true; // the voices have a language of their own (not game::Adapter::oneLanguage)
        bool nightmare = false, fourPlayers = false, sharePickups = false;
        bool window = true;
        bool portalOutput = false;
        std::vector<std::string> outputs; // the computer's sound outputs, by name
        std::string language; // the one the game runs in, shown until the player saves one
    };

    struct Choice
    {
        std::string value; // as launcher.ini has it; "" removes the key
        const char *english = nullptr, *french = nullptr; // null: the value itself
    };

    // A row's choices and the one saved (the default without one). Fewer than two: the game does not have it.
    struct Row
    {
        std::vector<Choice> choices;
        int at = 0;
    };

    // `game`: its section of launcher.ini.
    Row Read(Id id, const LauncherConfig& config, const std::string& game, const Offer& offer);
    void Write(Id id, LauncherConfig& config, const std::string& game, const std::string& value);
    // "language", "window_size": the key, for the log.
    const char* KeyOf(Id id);
}
