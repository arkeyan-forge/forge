#include "host/toybox/model.h"
#include "host/audio_device.h"
#include "game.h"
#include "d3d/upscale.h"
#include "gpu/edge_smoothing.h"
#include "gpu/gpu.h"
#include "host/cheats.h"
#include "host/collection/progress.h"
#include "host/complete_save.h"
#include "host/gamemenu.h"
#include "host/settings.h"
#include "host/toybox.h"
#include "host/toybox_host.h"
#include "host/toybox/start_rows.h"
#include "host/profiles.h"
#include "host/portal.h"
#include "host/portal_setup.h"
#include "host/room_client.h"
#include "host/toybox/room_rows.h"
#include "host/screen_places.h"
#include "netplay/session_runtime.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <functional>
#include <optional>
#include <string_view>
#include <thread>

// The F3 menu's logic (docs/runtime/host/gamemenu.md): its side panel, the Settings, Achievements and Controls pages
// beside the rail. The look is draw.cpp (DrawMenu, DrawSettings, DrawAchievements, DrawCommands), the input toybox.cpp,
// what a setting changes and saves host/gamemenu.cpp.
namespace toybox
{
    namespace
    {
        // The settings, in the order their page shows them, by section (SectionOf): Game, Video, Audio, Debug on
        // Settings, Mods and Cheats on Extras (OnExtras). Report a problem (Help) is the panel's own row.
        enum Row
        {
            Commands,
            Controllers,
            ButtonPictures,
            Language,
            Voices,
            SkipIntro,
            HudEdge,
            Nightmare,
            FourPlayers,
            SharePickups,
            CheatFirst, // one row per cheats::Names entry, in its order
            CheatLast = CheatFirst + int(std::size(cheats::Names)) - 1,
            CheatXp, // the XP multiplier, a choice
            CheatGold, // the gold multiplier
            NoCheats, // the Cheats section's note when the game offers none
            CompleteSave,
            ChestFirst, // one row per kind of chest of the game (game::Adapter::chestRows), in its order
            ChestLast = ChestFirst + 8,
            Fullscreen,
            WindowSize,
            Screens,
            FrameRate,
            AutoFallback,
            Scale,
            Upscaler,
            FsrQuality,
            FrameGeneration,
            Anisotropy,
            EdgeSmoothing,
            GpuBackend,
            Vsync,
            Volume,
            PortalSound,
            PortalOutput,
            Speakers,
            AutoOpen,
            KeepCopies,
            ShareCollection,
            FpsCounter,
            DebugScreen,
            PerfLog,
            PortalTest, // the Portal page's: no section
            PortalUse,
            PortalSetup,
            RoomFirst, // the Online page's, in roomrows::Row's order
            RoomLast = RoomFirst + int(roomrows::Row::Count) - 1,
            RowCount
        };

        std::string SectionOf(int row)
        {
            if (row >= PortalTest)
                return {};
            return row <= Voices            ? L("Game", "Jeu")
                   : row <= SharePickups    ? L("Mods", "Mods")
                   : row <= CompleteSave    ? L("Cheats", "Triches")
                   : row <= ChestLast       ? L("Chests", "Coffres")
                   : row <= Vsync           ? L("Video", "Vidéo")
                   : row <= Speakers        ? L("Audio", "Audio")
                   : row <= ShareCollection ? L("Toy Box", "Toy Box")
                                            : L("Debug", "Débogage");
        }

        // The rows that only write launcher.ini, for the next start (start_rows.h).
        constexpr std::pair<int, startrows::Id> StartRows[] = { { Controllers, startrows::Id::Controllers },
            { ButtonPictures, startrows::Id::ButtonPictures }, { Language, startrows::Id::Language },
            { Voices, startrows::Id::Voices }, { Nightmare, startrows::Id::Nightmare },
            { FourPlayers, startrows::Id::FourPlayers }, { SharePickups, startrows::Id::SharePickups },
            { WindowSize, startrows::Id::WindowSize }, { PortalUse, startrows::Id::PortalMode },
            { PortalOutput, startrows::Id::PortalOutput }, { AutoOpen, startrows::Id::AutoOpen },
            { KeepCopies, startrows::Id::KeepCopies }, { ShareCollection, startrows::Id::ShareCollection } };
        startrows::Row g_startRows[size_t(startrows::Id::Count)]; // as read when the page opened

        const std::pair<int, startrows::Id>* StartRowOf(int row)
        {
            const auto* at = std::ranges::find(StartRows, row, &std::pair<int, startrows::Id>::first);
            return at == std::end(StartRows) ? nullptr : at;
        }

        // The chests to add to the save played last (collection/chests.h), and what waits, as read when the page opened.
        bool IsChest(int row) { return row >= ChestFirst && row <= ChestLast; }
        chests::Folder ChestFiles() { return chests::Folder(progress::Folder(ToyboxGameId())); }
        std::vector<std::string_view> ChestKeys()
        {
            std::vector<std::string_view> keys;
            for (const chests::MenuKind& kind : ::game::Current().chestRows)
                keys.push_back(kind.key);
            return keys;
        }
        std::optional<chests::Request> g_chestsWaiting;

        void LoadStartRows()
        {
            if (const std::vector<std::string_view> chestKeys = ChestKeys(); !chestKeys.empty())
                g_chestsWaiting = ChestFiles().Waiting(chestKeys);
            const ::game::Adapter& game = ::game::Current();
            startrows::Offer offer;
            offer.voices = !game.oneLanguage;
            offer.nightmare = game.SetNightmareFromStart != nullptr;
            offer.fourPlayers = game.LocalPlayers != nullptr;
            offer.sharePickups = game.sharePickups;
#if defined(__ANDROID__) || defined(PLUME_D3D12_COREWINDOW)
            offer.window = false;
#endif
            offer.portalOutput = gamemenu::Current().portalSoundShown;
            offer.language = gamemenu::Current().language;
            int count = 0;
            if (SDL_AudioDeviceID* ids = offer.portalOutput ? SDL_GetAudioPlaybackDevices(&count) : nullptr)
            {
                for (int i = 0; i < count; i++)
                    if (const char* name = SDL_GetAudioDeviceName(ids[i]);
                        name != nullptr && !audio_device::IsPortal(name))
                        offer.outputs.emplace_back(name);
                SDL_free(ids);
            }
            const LauncherConfig config = LoadLauncherConfig(LauncherConfigPath());
            for (const auto& [row, id] : StartRows)
                g_startRows[size_t(id)] = startrows::Read(id, config, ToyboxGameId(), offer);
        }

        // Left and Right stop at the ends, Accept goes round; false when the file could not be written.
        bool StepStartRow(startrows::Id id, int step)
        {
            startrows::Row& row = g_startRows[size_t(id)];
            const int count = int(row.choices.size());
            if (count < 2)
                return true;
            row.at = step == 0 || count == 2 ? (row.at + 1) % count : std::clamp(row.at + step, 0, count - 1);
            const std::string& value = row.choices[size_t(row.at)].value;
            fprintf(stderr, "[gamemenu] %s = %s (next start)\n", startrows::KeyOf(id), value.c_str());
            const std::string path = LauncherConfigPath();
            LauncherConfig config = LoadLauncherConfig(path);
            startrows::Write(id, config, ToyboxGameId(), value);
            return SaveLauncherConfig(path, config);
        }

        std::string LevelLabel(uint32_t level)
        {
            return level == 1 ? L("Compact", "Compact") : level == 2 ? L("Full", "Complet") : L("Off", "Non");
        }

        constexpr uint32_t Scales[] = { 0, 1, 2, 3, 4 };
        constexpr uint32_t Upscalers[] = { 0, 3, 1 }; // off, FSR 1, FSR 3 (upscalemode::Upscaler)
        constexpr uint32_t Presets[] = { 4, 0, 1, 2, 3 }; // upscalemode::Quality: native first, the full size
        // FSR 1's: no native AA (upscalemode::Preset).
        const uint32_t* PresetsOf(uint32_t upscaler) { return upscaler == 3 ? Presets + 1 : Presets; }
        size_t PresetCount(uint32_t upscaler) { return upscaler == 3 ? std::size(Presets) - 1 : std::size(Presets); }
        uint32_t PresetOf(uint32_t upscaler, uint32_t quality)
        {
            return uint32_t(upscalemode::Preset(upscalemode::Upscaler(upscaler), upscalemode::Quality(quality)));
        }
        const char* UpscalerLabel(uint32_t upscaler) { return upscaler == 3 ? "FSR 1" : "FSR 3"; }

        std::string PresetLabel(uint32_t preset)
        {
            return preset == 4   ? L("Native AA", "AA natif")
                   : preset == 1 ? L("Balanced", "Équilibré")
                   : preset == 2 ? L("Performance", "Performance")
                   : preset == 3 ? L("Ultra performance", "Ultra performance")
                                 : L("Quality", "Qualité");
        }
        constexpr uint32_t Levels[] = { 1, 2, 4, 8, 16 };
        constexpr uint32_t GpuBackends[] = { uint32_t(gpubackend::Backend::D3D12),
            uint32_t(gpubackend::Backend::Vulkan) };

        // The launcher's words for gpubackend's labels.
        const char* ApiLabel(const char* label) { return std::string_view(label) == "D3D12" ? "Direct3D 12" : label; }
        // In a corner, in a window, large, hidden; without the window where there cannot be one.
        constexpr uint32_t Views[] = { uint32_t(secondscreen::View::Inset), uint32_t(secondscreen::View::Swapped),
            uint32_t(secondscreen::View::Hidden), uint32_t(secondscreen::View::Window) };
        size_t ViewCount() { return std::size(Views) - (gamemenu::Current().screensWindow ? 0 : 1); }
        std::string ViewLabel(uint32_t view)
        {
            switch (secondscreen::View(view))
            {
            case secondscreen::View::Swapped: return L("Large", "En grand");
            case secondscreen::View::Hidden: return L("Hidden", "Caché");
            case secondscreen::View::Window: return L("In a window", "Dans une fenêtre");
            default: return L("In a corner", "Dans un coin");
            }
        }
        constexpr uint32_t SpeakerModes[] = { speakers::Auto, speakers::Stereo, speakers::Surround };

        std::string OnOff(bool on) { return on ? L("On", "Oui") : L("Off", "Non"); }

        bool IsCheat(int row) { return row >= CheatFirst && row <= CheatLast; }
        look::Page PageOf(int row)
        {
            return row >= RoomFirst                       ? look::Page::Online
                   : row >= PortalTest                    ? look::Page::Portal
                   : row >= SkipIntro && row <= ChestLast ? look::Page::Extras
                                                          : look::Page::Settings;
        }
        bool IsGpuExtra(int row)
        {
            return row == AutoFallback || (row >= Upscaler && row <= FrameGeneration) || row == Speakers;
        }
        const cheats::Name& CheatOf(int row) { return cheats::Names[size_t(row - CheatFirst)]; }

        // Online, the language and Nightmare are the session's, shown locked; the players and pickups are not offered.
        bool StartRowShown(int row)
        {
            const auto* start = StartRowOf(row);
            if (start == nullptr)
                return true;
            if (netplay::Online() && (row == Language || row == Voices || row == Nightmare))
                return true;
            return g_startRows[size_t(start->second)].choices.size() > 1 &&
                   (row != PortalOutput || gamemenu::Current().portalSound) &&
                   (!netplay::Online() || (row != FourPlayers && row != SharePickups));
        }

        // The Portal page: what keeps a plugged-in portal from the game, looked at when the page opens, on Test the portal
        // and when the setup ends; the rest is read as it is drawn.
        PortalProblem g_portalProblem = PortalProblem::None;
        PortalRealState g_portalSeen;
        portalsetup::State g_portalSetupSeen = portalsetup::State::Idle;
        void LookAtPortal()
        {
            g_portalSeen = PortalReal();
            g_portalProblem = g_portalSeen.connected ? PortalProblem::None : PortalSystemProblem();
            fprintf(stderr, "[gamemenu] portal: %s, %s, problem %d\n", g_portalSeen.real ? "real" : "virtual",
                g_portalSeen.answered    ? "answers"
                : g_portalSeen.connected ? "plugged in"
                                         : "not plugged in",
                int(g_portalProblem));
        }

        bool PortalSetupShown()
        {
            return portalsetup::Now() != portalsetup::State::Idle ||
                   (g_portalProblem == PortalProblem::NeedsWinUsb && portalsetup::Available());
        }

        // Test the portal: its state in a word or two, and what to do about it.
        std::pair<const char*, std::string> PortalVerdictText()
        {
            const PortalRealState& portal = g_portalSeen;
            if (portal.connected)
            {
                if (!portal.answered && !netplay::Online() && PortalResets() > 0)
                    return { L("Not answering", "Ne répond pas"),
                        L("The game gets no answer from it. Unplug it, then plug it in again.",
                            "Le jeu n'en reçoit aucune réponse. Débranchez-le, puis rebranchez-le.") };
                std::string text = portal.model != nullptr ? std::string(portal.model) + ". " : std::string();
                text += portal.verdict == PortalVerdict::Rejected
                            ? L("This game rejects this portal.", "Ce jeu refuse ce portail.")
                            : L("The game uses it.", "Le jeu l'utilise.");
                return { L("Real portal", "Vrai portail"), text };
            }
            switch (g_portalProblem)
            {
            case PortalProblem::NeedsWinUsb:
                return { L("Needs a driver", "Pilote à installer"),
                    portalsetup::Available()
                        ? L("This Xbox 360 portal needs a Windows driver, set once: Set up the portal, below.",
                              "Ce portail Xbox 360 a besoin d'un pilote Windows, à installer une fois : Configurer le "
                              "portail, plus bas.")
                        : L("This Xbox 360 portal needs a Windows driver, set once in Arkeyan Launcher: Settings > "
                            "Portal.",
                              "Ce portail Xbox 360 a besoin d'un pilote Windows, à installer une fois dans Arkeyan "
                              "Launcher : Réglages > Portail.") };
            case PortalProblem::OtherDriver:
                return { L("Wrong driver", "Mauvais pilote"),
                    L("In Device Manager, uninstall the portal and its driver, then plug it in again.",
                        "Dans le Gestionnaire de périphériques, désinstallez le portail et son pilote, puis "
                        "rebranchez-le.") };
            case PortalProblem::NoDriver:
                return { L("No driver", "Aucun pilote"),
                    L("Windows has no driver for this portal.", "Windows n'a pas de pilote pour ce portail.") };
            case PortalProblem::NoPermission:
                return { L("Not allowed", "Accès refusé"),
                    L("Linux needs the portal's udev rule: see the README.",
                        "Linux a besoin de la règle udev du portail : voir le README.") };
            case PortalProblem::None: break;
            }
            if (portal.real)
                return { L("Not plugged in", "Non branché"),
                    L("Plug it in to use it.", "Branchez-le pour l'utiliser.") };
            return { L("Virtual portal", "Portail virtuel"),
                L("Your figures are in the Toy Box. For a real portal, plug it in and start the game again.",
                    "Vos figurines sont dans la Toy Box. Pour un vrai portail, branchez-le et relancez le jeu.") };
        }

        // The Online page: the room as the launcher last said it, changed between two draws only (Model::FollowRoom).
        roomlink::Room g_room;
        bool g_showRoomCode = false;

        bool RoomRowShown(int row)
        {
            return row < RoomFirst || (row <= RoomLast && roomrows::Shown(roomrows::Row(row - RoomFirst), g_room));
        }

        const char* PortalSetupText()
        {
            switch (portalsetup::Now())
            {
            case portalsetup::State::Done:
                return L("The portal is ready. Start the game again to use it.",
                    "Le portail est prêt. Relancez le jeu pour l'utiliser.");
            case portalsetup::State::Replug:
                return L("Almost done: unplug the portal, plug it in, then start the game again.",
                    "Presque fini : débranchez le portail, rebranchez-le, puis relancez le jeu.");
            case portalsetup::State::Gone:
                return L("Windows sees no portal to set up. Plug it in, then test it again.",
                    "Windows ne voit aucun portail à configurer. Branchez-le, puis refaites le test.");
            case portalsetup::State::NoDriver:
                return L("This Windows doesn't have the driver. Nothing was changed.",
                    "Ce Windows n'a pas le pilote. Rien n'a été changé.");
            case portalsetup::State::Refused:
                return L("Windows refused the driver. The portal isn't set up.",
                    "Windows a refusé le pilote. Le portail n'est pas configuré.");
            case portalsetup::State::Declined:
                return L("Windows didn't get your permission. Nothing was changed.",
                    "Windows n'a pas reçu votre accord. Rien n'a été changé.");
            case portalsetup::State::Late:
                return L("Windows is taking a long time. Test the portal again in a minute.",
                    "Windows prend beaucoup de temps. Testez de nouveau le portail dans une minute.");
            case portalsetup::State::Idle:
            case portalsetup::State::Running: break;
            }
            return L("Windows will ask for your permission.", "Windows vous demandera votre accord.");
        }

        // The rows shown, as indexes of Row: the edge smoothing row only for a game with a known FXAA pass, the portal's sound
        // only for a game whose portal has a speaker, the graphics API only on desktop Windows, the cheats the game has
        // (none: a note).
        std::vector<int> ShownRows(look::Page page)
        {
            const gamemenu::Values& v = gamemenu::Current();
            const bool noCheats = (v.cheatsOffered & cheats::All) == 0 && !v.completeSaveOffered;
            std::vector<int> shown;
            for (int row = 0; row < RowCount; row++)
                if (PageOf(row) == page && (row != PortalSetup || PortalSetupShown()) && RoomRowShown(row) &&
                    (row != NoCheats || noCheats) && (row != EdgeSmoothing || gamemenu::Current().edgeSmoothingShown) &&
                    (row != PortalSound || gamemenu::Current().portalSoundShown) &&
                    (row != Screens || gamemenu::Current().screensTitle != nullptr) &&
                    (row != AutoFallback || gamemenu::Current().fpsLimit == 60) &&
                    (row != FsrQuality || gamemenu::Current().upscaler != 0) &&
                    (row != GpuBackend || gamemenu::Current().gpuBackendShown) &&
                    (gamemenu::Current().gpuExtrasShown || !IsGpuExtra(row)) &&
                    (row != HudEdge || gamemenu::Current().hudEdgeShown) &&
                    (!IsCheat(row) || (gamemenu::Current().cheatsOffered & CheatOf(row).cheat) != 0) &&
                    ((row != CheatXp && row != CheatGold) ||
                        (gamemenu::Current().cheatsOffered & cheats::Multiplier) != 0) &&
                    (row != CompleteSave || gamemenu::Current().completeSaveOffered) && StartRowShown(row) &&
                    (!IsChest(row) ||
                        (size_t(row - ChestFirst) < ::game::Current().chestRows.size() && !netplay::Online())))
                    shown.push_back(row);
            return shown;
        }

        // The launcher's words (a label of "Light" would be translated as the element in its French file).
        std::string EdgeSmoothingLabel(uint32_t mode)
        {
            return mode == edgesmoothing::Game    ? L("Game", "Jeu")
                   : mode == edgesmoothing::Light ? L("Gentle", "Doux")
                                                  : L("None", "Aucun");
        }

        // --- The Commands page ---------------------------------------------------------------------------------------
        // Its columns, in order (a header, a cell, what Accept waits for each).
        enum Column
        {
            KeyColumn,
            PadColumn,
            MouseColumn,
            ColumnCount
        };
        // Shared controls: the mouse's switch is the first line, the others follow the game rows (line rowCount + extra):
        // Toy Box keys, physical pad shortcuts, Reset, Back. A game row's line is its index + 1.
        enum Extra
        {
            MouseSwitch,
            ToyboxOpen,
            ToyboxAdd,
            ToyboxClear,
            ToyboxTakeOff,
            ScreensKey,
            PadWheel,
            PadToybox,
            PadMenu,
            PadToyboxAdd,
            PadToyboxClear,
            PadToyboxTakeOff,
            PadScreens,
            ResetLine,
            BackLine,
            ExtraCount
        };

        // The shared lines shown, in Extra's order: "Change screens" only on a console with that shortcut.
        std::vector<int> Extras()
        {
            std::vector<int> shown;
            for (int extra = 0; extra < ExtraCount; extra++)
                if ((extra != ScreensKey && extra != PadScreens) || gamemenu::Current().screensShortcut)
                    shown.push_back(extra);
            return shown;
        }
        // The Extra of a line of the page, -1: a game row's.
        int ExtraOf(int line)
        {
            if (line == 0)
                return MouseSwitch;
            const std::vector<int> extras = Extras();
            const int at = line - int(::game::Current().inputRows.size());
            return at > 0 && at < int(extras.size()) ? extras[size_t(at)] : -1;
        }

        int g_shortcutFirst = -1; // first captured button of a shared two-button shortcut
        LauncherConfig g_commands; // launcher.ini as the page last read or wrote it (commands::Migrate, in memory)

        std::span<const commands::Row> InputRows() { return ::game::Current().inputRows; }

        void LoadCommands()
        {
            g_commands = LoadLauncherConfig(LauncherConfigPath());
            commands::Migrate(g_commands);
        }

        // Reads the file again, changes it, saves it, and hands the bindings to the running game (main.cpp takes them).
        bool ChangeCommands(const std::function<void(LauncherConfig&)>& change)
        {
            std::string path = LauncherConfigPath();
            g_commands = LoadLauncherConfig(path);
            commands::Migrate(g_commands);
            change(g_commands);
            commands::Bindings bindings = commands::Read(g_commands, ToyboxGameId());
            commands::Publish(bindings);
            ToyboxSetKeys(bindings.toyboxKeys, bindings.toyboxTab);
            if (SaveLauncherConfig(path, g_commands))
                return true;
            fprintf(stderr, "[gamemenu] cannot write %s: %s\n", path.c_str(), SDL_GetError());
            return false;
        }

        // A stored key as the player reads it (Arkeyan Launcher's KeyDisplayName): the letter of its place on the keyboard's
        // layout, the named keys in the player's language.
        std::string KeyName(const std::string& sdlName)
        {
            if (sdlName == "none")
                return "-";
            std::string shown = sdlName;
            if (SDL_Scancode place = SDL_GetScancodeFromName(sdlName.c_str()); place != SDL_SCANCODE_UNKNOWN)
                if (const char* name = SDL_GetKeyName(SDL_GetKeyFromScancode(place, SDL_KMOD_NONE, false));
                    name != nullptr && *name != 0)
                    shown = name;
            static const std::pair<const char*, const char*> Words[] = { { "Space", "Espace" }, { "Return", "Entrée" },
                { "Backspace", "Retour arrière" }, { "Escape", "Échap" }, { "Up", "Flèche haut" },
                { "Down", "Flèche bas" }, { "Left", "Flèche gauche" }, { "Right", "Flèche droite" },
                { "Left Shift", "Maj gauche" }, { "Right Shift", "Maj droite" }, { "Left Ctrl", "Ctrl gauche" },
                { "Right Ctrl", "Ctrl droite" }, { "Left Alt", "Alt gauche" }, { "Right Alt", "Alt droite" },
                { "Caps Lock", "Verr. maj" }, { "Delete", "Suppr" } };
            for (const auto& [english, french] : Words)
                if (shown == english)
                    return L(english, french);
            return shown;
        }

        // A pad button as an Xbox 360 pad prints it (Arkeyan Launcher's words), in the order of g_padButtons.
        std::string PadName(int button)
        {
            if (button == toybox::pad::HomeButton)
                return "Home";
            static const std::pair<const char*, const char*> Names[PadButtonCount] = { { "A", "A" }, { "B", "B" },
                { "X", "X" }, { "Y", "Y" }, { "LB", "LB" }, { "RB", "RB" }, { "LT", "LT" }, { "RT", "RT" },
                { "Start", "Start" }, { "Back", "Back" }, { "LS", "LS" }, { "RS", "RS" }, { "D-pad up", "Croix haut" },
                { "D-pad down", "Croix bas" }, { "D-pad left", "Croix gauche" }, { "D-pad right", "Croix droite" } };
            return button >= 0 && button < PadButtonCount ? L(Names[button].first, Names[button].second) : "-";
        }

        // A stick direction's pad cell (not editable), as Arkeyan Launcher words it.
        std::string StickName(std::string_view action)
        {
            if (action.starts_with("left_"))
                return L("L stick", "stick gauche");
            return action == "right_up"     ? L("R stick up", "stick droit haut")
                   : action == "right_down" ? L("R stick down", "stick droit bas")
                   : action == "right_left" ? L("R stick left", "stick droit gauche")
                                            : L("R stick right", "stick droit droite");
        }

        // "Play online" is the last row, outside a session and for a game that plays online.
        int MainRowCount() { return look::MainRows + (!netplay::Online() && ::game::Current().playOnline ? 1 : 0); }
    }

    // --- The panel --------------------------------------------------------------------------------------------------------

    std::vector<MenuRow> Model::MainRows() const
    {
        const bool online = netplay::Online();
        using Kind = MenuRow::Kind;
        const gamemenu::Values& v = gamemenu::Current();
        int onPortal = 0;
        for (const SeatState& s : seats)
            onPortal += !s.path.empty() || s.physical ? 1 : 0;
        auto row = [](Kind kind, std::string label, std::string value, int percent = 0) {
            MenuRow r;
            r.kind = kind;
            r.label = std::move(label);
            r.value = std::move(value);
            r.percent = percent;
            return r;
        };
        std::vector<MenuRow> rows(MainRowCount());
        rows[MainVolume] = row(Kind::Slider, L("Volume", "Volume"), std::to_string(v.volume), int(v.volume));
        rows[MainResume] = row(Kind::Action, L("Resume", "Reprendre"), "");
        rows[MainToyBox] = row(Kind::Action, "Toy Box",
            onPortal == 0 ? std::string() : std::to_string(onPortal) + L(" on the portal", " sur le portail"));
        rows[MainAchievements] = row(Kind::Action, L("Achievements", "Succès"),
            achievementRows.empty()
                ? std::string()
                : std::to_string(AchievementsUnlocked()) + " / " + std::to_string(achievementRows.size()));
        rows[MainSettings] = row(Kind::Action, L("Settings", "Réglages"), "");
        rows[MainPerformance] = row(Kind::Choice, L("Performance", "Performances"), LevelLabel(v.debugScreen));
        rows[MainReport] = row(Kind::Action, L("Report a problem", "Signaler un problème"), "");
        rows[MainQuit] = row(Kind::Action, L("Quit to the launcher", "Quitter vers le launcher"), "");
        if (online)
            rows[MainQuit].label = L("Leave the session", "Quitter la session");
        else if (rows.size() > look::MainRows)
            // After a session that ended, the same row sets the room up again for both players.
            rows[MainPlayOnline] = row(Kind::Action,
                netplay::SessionContinues() ? L("Play together again", "Rejouer ensemble")
                                            : L("Play online", "Jouer en ligne"),
                "");
        return rows;
    }

    void Model::OpenMenu()
    {
        open = true;
        screen = Screen::Menu;
        dialogs.clear();
        fromMenu = false;
        menuRow = MainResume;
        waiting = Waiting::None;
        RefreshSeats(SDL_GetTicksNS());
        achievementRows = ToyboxAchievements();
        m_dirty = true;
        fprintf(stderr, "[gamemenu] opened\n");
    }

    void Model::FocusMenuRow(int row, int step)
    {
        menuRow = std::clamp(row, 0, MainRowCount() - 1);
        MainStep(menuRow, step);
        m_dirty = true;
    }

    void Model::SetVolumeAt(int percent)
    {
        menuRow = MainVolume;
        uint32_t volume = uint32_t(std::clamp((percent + 5) / 10 * 10, 0, 100));
        if (volume != gamemenu::Current().volume && !gamemenu::SetVolume(volume))
            Toast(L("Could not save the setting (it applies to this run)",
                      "Réglage non enregistré (valable pour cette partie)"),
                4);
        m_dirty = true;
    }

    // `step` -1 / +1 changes the volume by 10 or flips the Performance switch; 0 does the row.
    void Model::MainStep(int row, int step)
    {
        const gamemenu::Values& v = gamemenu::Current();
        switch (row)
        {
        case MainVolume:
            if (step != 0 && !gamemenu::SetVolume(uint32_t(std::clamp(int(v.volume) / 10 * 10 + step * 10, 0, 100))))
                Toast(L("Could not save the setting (it applies to this run)",
                          "Réglage non enregistré (valable pour cette partie)"),
                    4);
            return;
        case MainResume:
            if (step == 0)
                Close();
            return;
        case MainToyBox:
            if (step == 0)
                OpenPage(look::Page::ToyBox);
            return;
        case MainAchievements:
            if (step == 0)
                OpenPage(look::Page::Achievements);
            return;
        case MainSettings:
            if (step == 0)
                OpenPage(look::Page::Settings);
            return;
        case MainPerformance:
            // The debug screen's three levels (off, compact, full): A and Right move on, Left back, round the ends.
            if (!gamemenu::SetDebugScreen((v.debugScreen + uint32_t(step < 0 ? 2 : 1)) % 3))
                Toast(L("Could not save the setting (it applies to this run)",
                          "Réglage non enregistré (valable pour cette partie)"),
                    4);
            return;
        case MainReport:
            if (step == 0)
                OpenReport();
            return;
        case MainQuit:
        case MainPlayOnline:
            if (step == 0)
            {
                const bool online = netplay::Online(), playOnline = row == MainPlayOnline;
                const bool again = playOnline && netplay::SessionContinues();
                if (playOnline && online)
                    return;
                if (playOnline && !again && roomclient::Available())
                {
                    OpenPage(look::Page::Online);
                    return;
                }
                Ask({ again        ? L("Close the game and play together again?", "Fermer le jeu et rejouer ensemble ?")
                      : playOnline ? L("Close the game and open Online in the launcher?",
                                         "Fermer le jeu et ouvrir En ligne dans le launcher ?")
                      : online     ? L("Leave the session?", "Quitter la session ?")
                                   : L("Quit to the launcher?", "Quitter vers le launcher ?"),
                    L("What the game has not saved is lost.", "Ce que le jeu n'a pas enregistré est perdu."),
                    { online ? L("Leave", "Quitter") : L("Quit", "Quitter"), L("Keep playing", "Continuer") }, 1, false,
                    [this, online, playOnline, again](int choice) {
                        if (choice != 0)
                            return;
                        if (again)
                        {
                            netplay::PlayTogetherAgain();
                            return;
                        }
                        if (playOnline && !netplay::WriteOpenOnlineFile(PortalSessionFolder(), game))
                        {
                            Toast(L("Could not open Online in the launcher",
                                      "Impossible d'ouvrir En ligne dans le launcher"),
                                4);
                            return;
                        }
                        if (online)
                            netplay::LeaveSession();
                        fprintf(stderr, "[gamemenu] quit to the launcher\n");
                        SDL_Event quit{};
                        quit.type = SDL_EVENT_QUIT;
                        SDL_PushEvent(&quit);
                    } });
            }
            return;
        default: return;
        }
    }

    void Model::RunMenu(Command command)
    {
        switch (command)
        {
        case Command::Up: menuRow = (menuRow + MainRowCount() - 1) % MainRowCount(); break;
        case Command::Down: menuRow = (menuRow + 1) % MainRowCount(); break;
        case Command::Left:
        case Command::Right:
            if (menuRow == MainVolume || menuRow == MainPerformance)
                MainStep(menuRow, command == Command::Left ? -1 : 1);
            break;
        case Command::Accept:
            if (menuRow == MainVolume)
                break;
            MainStep(menuRow, 0);
            break;
        case Command::Back: Close(); break;
        default: break;
        }
    }

    // --- The pages beside the rail ---------------------------------------------------------------------------------------

    look::Page Model::CurrentPage() const
    {
        switch (screen)
        {
        case Screen::Settings: return listPage;
        case Screen::Achievements: return look::Page::Achievements;
        case Screen::Commands: return look::Page::Controls;
        default: return look::Page::ToyBox;
        }
    }

    void Model::OpenPage(look::Page page)
    {
        // A page reached from the panel (or from another page that was) comes back to the panel with B.
        bool back = screen == Screen::Menu || fromMenu;
        railFocus = false;
        dialogs.clear();
        waiting = Waiting::None;
        switch (page)
        {
        case look::Page::ToyBox:
            if (screen != Screen::Home)
                Open(Screen::Home, seat);
            break;
        case look::Page::Achievements:
            achievementRows = ToyboxAchievements();
            achievementCursor = achievementFirstRow = 0;
            achievementFollowed = -1;
            open = true;
            screen = Screen::Achievements;
            fprintf(stderr, "[gamemenu] achievements opened (%d of %d unlocked)\n", AchievementsUnlocked(),
                int(achievementRows.size()));
            break;
        case look::Page::Settings:
        case look::Page::Extras:
        case look::Page::Portal:
        case look::Page::Online:
            open = true;
            screen = Screen::Settings;
            listPage = page;
            settingsRow = 0;
            settingsScroll = 0;
            settingsFollowed = -1;
            LoadStartRows();
            fprintf(stderr, "[gamemenu] %s opened\n",
                page == look::Page::Extras   ? "extras"
                : page == look::Page::Portal ? "portal"
                : page == look::Page::Online ? "online"
                                             : "settings");
            if (page == look::Page::Portal)
                LookAtPortal();
            g_showRoomCode = false;
            break;
        case look::Page::Controls: OpenCommands(); break;
        case look::Page::Performance:
        {
            // The debug screen is over the game: turning it on (compact) goes back there to show it.
            bool on = gamemenu::Current().debugScreen == 0;
            gamemenu::SetDebugScreen(on ? 1 : 0);
            if (on)
                Close();
            m_dirty = true;
            return;
        }
        case look::Page::Count: break;
        }
        fromMenu = back;
        m_dirty = true;
    }

    void Model::FollowPortal()
    {
        if (!open || screen != Screen::Settings || listPage != look::Page::Portal)
            return;
        const portalsetup::State setup = portalsetup::Now();
        if (setup == g_portalSetupSeen && PortalReal() == g_portalSeen)
            return;
        g_portalSetupSeen = setup;
        LookAtPortal();
        m_dirty = true;
    }

    void Model::FollowRoom()
    {
        if (roomclient::TakeOpen())
        {
            OpenMenu();
            OpenPage(look::Page::Online);
        }
        const bool shown = open && screen == Screen::Settings && listPage == look::Page::Online;
        for (std::string text; roomclient::TakeToast(text);)
            Toast(text, 5);
        roomlink::Room room;
        if (!roomclient::TakeRoom(room))
        {
            if (shown && !roomclient::Available())
                OpenMenu(); // the launcher is gone, and the room with it
            return;
        }
        // The focus stays on its row while others come and go; a row that went gives it to the first.
        const std::vector<int> before = shown ? ShownRows(listPage) : std::vector<int>();
        const std::string note = g_room.note;
        g_room = std::move(room);
        if (!shown)
            return;
        const std::vector<int> after = ShownRows(listPage);
        const auto at = settingsRow < int(before.size())
                            ? std::find(after.begin(), after.end(), before[size_t(settingsRow)])
                            : after.end();
        settingsRow = at != after.end() ? int(at - after.begin()) : 0;
        if (!g_room.note.empty() && g_room.note != note)
            Toast(g_room.note, 8);
        m_dirty = true;
    }

    void Model::OpenRoomCode()
    {
        NameEntry entry;
        entry.purpose = NameEntry::Purpose::RoomCode;
        entry.title = L("ROOM CODE", "CODE DU SALON");
        char* clipboard = SDL_GetClipboardText();
        entry.text = clipboard != nullptr ? roomrows::CodeIn(clipboard) : std::string();
        SDL_free(clipboard);
        if (entry.text.empty())
            entry.text = g_room.code;
        entry.limit = 259; // the longest code
        entry.done = [this](bool keep, const std::string& text) {
            screen = Screen::Settings;
            if (keep && !text.empty())
                roomclient::Send({ "join", { text } });
        };
        OpenName(entry);
        name.shift = true;
    }

    // The other pages are the F3 menu's; Online, the last, needs a launcher that keeps the room.
    int Model::RailPages() const
    {
        return ToyboxHasGameMenu() ? int(look::Page::Count) - (roomclient::Available() ? 0 : 1) : 1;
    }

    int Model::RailRows() const { return RailPages() + (ToyboxHasGameMenu() ? 1 : 0); }

    namespace
    {
        // The game's own picture beside the report `path`, under the same name; without the menu, never the desktop.
        void SaveReportPicture(const std::string& path)
        {
            const std::string file = path.substr(0, path.rfind('.')) + ".png";
            gpu::RequestPicture([file](std::vector<uint32_t> rgba, uint32_t width, uint32_t height) {
                // Off the GPU thread: a PNG takes longer than a frame.
                std::thread([file, rgba = std::move(rgba), width, height]() mutable {
                    // Every nth pixel: a 4x picture is over 10 MB, the most an issue takes.
                    const uint32_t step = (width + 1919) / 1920, w = width / step, h = height / step;
                    for (uint32_t y = 0; y < h; y++)
                        for (uint32_t x = 0; x < w; x++)
                            rgba[size_t(y) * w + x] = rgba[size_t(y) * step * width + size_t(x) * step] | 0xFF000000u;
                    SDL_Surface* image =
                        SDL_CreateSurfaceFrom(int(w), int(h), SDL_PIXELFORMAT_RGBA32, rgba.data(), int(w * 4));
                    const bool saved = image != nullptr && SDL_SavePNG(image, file.c_str());
                    fprintf(stderr, "[report] picture: %s\n", saved ? "saved" : SDL_GetError());
                    SDL_DestroySurface(image);
                }).detach();
            });
        }
    }

    std::string Model::ToysForReport() const
    {
        std::string out;
        for (size_t i = 0; i < seats.size(); i++)
        {
            const SeatState& place = seats[i];
            const collection::Toy* toy = nullptr;
            if (place.physical)
                toy = place.physicalKnown ? collection::Catalogue::Get().Find(place.physicalType) : nullptr;
            else if (const collection::Figure* placed = SeatFigure(int(i)))
                toy = placed->toy;
            else
                continue;
            out += (out.empty() ? "" : " + ") + (toy != nullptr ? toy->name : std::string("an unknown toy")) + " (" +
                   place.seat.id + (place.physical ? ", real portal)" : ")");
        }
        return out;
    }

    void Model::OpenReport(int focused)
    {
        railFocus = false;
        Ask({ L("Report a problem", "Signaler un problème"),
            std::string(L("Open GitHub or join the Discord and post in #bug-reports, with the report or the log.",
                "Ouvrez GitHub ou rejoignez le Discord et écrivez dans #bug-reports, avec le rapport ou le journal.")) +
                "\n\ngithub.com/mflr0/Arkeyan-Launcher\ndiscord.gg/ZUvxZyydnp",
            { L("Save the report", "Enregistrer le rapport"), L("Copy game log", "Copier le journal du jeu"),
                L("Open GitHub", "Ouvrir GitHub"), L("Join the Discord", "Rejoindre le Discord") },
            focused, false, [this](int choice) {
                auto browse = [this](const char* url) {
                    bool opened = SDL_OpenURL(url);
                    fprintf(stderr, "[gamemenu] report: %s %s\n", url, opened ? "opened" : "not opened");
                    Toast(opened ? L("Opened in your browser", "Ouvert dans votre navigateur")
                                 : L("Could not open the browser", "Navigateur impossible à ouvrir"),
                        5);
                };
                switch (choice)
                {
                case 0:
                {
                    gamemenu::LogMoment(ToysForReport());
                    gamemenu::ReportResult result = gamemenu::WriteProblemReport();
                    if (result.ok)
                        SaveReportPicture(result.path);
                    size_t slash = result.path.find_last_of("/\\");
                    std::string file = slash == std::string::npos ? result.path : result.path.substr(slash + 1);
                    std::string folder;
                    if (slash != std::string::npos && slash > 0)
                    {
                        size_t before = result.path.find_last_of("/\\", slash - 1);
                        folder = result.path.substr(before == std::string::npos ? 0 : before + 1,
                            slash - (before == std::string::npos ? 0 : before + 1));
                    }
                    if (result.ok)
                        Toast(std::string(L("Report saved in ", "Rapport enregistré dans ")) + folder + ": " + file, 6);
                    else
                        Toast(std::string(L("Could not save the report: ", "Rapport impossible : ")) + result.error, 6);
                    break;
                }
                case 1:
                    gamemenu::LogMoment(ToysForReport());
                    // Back to the dialog on Open GitHub: the log is pasted there next.
                    if (gamemenu::CopyGameLog())
                    {
                        Toast(L("Game log copied to the clipboard", "Journal du jeu copié"), 5);
                        OpenReport(2);
                    }
                    else
                        Toast(L("Could not copy the game log", "Copie du journal impossible"), 5);
                    break;
                case 2: browse("https://github.com/mflr0/Arkeyan-Launcher/issues/new?template=bug_report.yml"); break;
                case 3: browse("https://discord.gg/ZUvxZyydnp"); break;
                default: break;
                }
            } });
        fprintf(stderr, "[gamemenu] report dialog opened\n");
    }

    void Model::FocusRail()
    {
        railFocus = true;
        railRow = int(CurrentPage());
        m_dirty = true;
    }

    void Model::RunRail(Command command)
    {
        switch (command)
        {
        case Command::Up: railRow = std::max(railRow - 1, 0); break;
        case Command::Down: railRow = std::min(railRow + 1, RailRows() - 1); break;
        case Command::Accept:
            if (railRow == RailPages())
                OpenReport();
            else
                OpenPage(look::Page(railRow));
            break;
        case Command::Right:
        case Command::Back: railFocus = false; break;
        default: break;
        }
    }

    void Model::Leave()
    {
        if (!fromMenu)
        {
            Close();
            return;
        }
        int row = screen == Screen::Settings       ? MainSettings
                  : screen == Screen::Achievements ? MainAchievements
                  : screen == Screen::Commands     ? MainSettings
                                                   : MainToyBox;
        if ((screen == Screen::Stats || screen == Screen::Pick) && stats.Changed())
            SaveStats();
        OpenMenu();
        menuRow = row;
    }

    // --- Settings --------------------------------------------------------------------------------------------------------

    namespace
    {
        template <class T>
        int IndexOf(const T* list, size_t count, T value)
        {
            for (size_t i = 0; i < count; i++)
                if (list[i] == value)
                    return int(i);
            return 0;
        }

        // The frame rates under the game's cap (game::Adapter::maxFpsLimit).
        size_t CappedRates(uint32_t (&rates)[std::size(gamemenu::FrameRates)])
        {
            size_t count = 0;
            for (uint32_t rate : gamemenu::FrameRates)
                if (gamemenu::CapFrameRate(rate, ::game::Current().maxFpsLimit) == rate)
                    rates[count++] = rate;
            return count;
        }
    }

    int Model::SettingsRowTotal() const { return int(ShownRows(listPage).size()); }

    std::vector<MenuRow> Model::SettingsRows() const
    {
        std::vector<MenuRow> all = MenuRows();
        std::vector<MenuRow> rows;
        for (int row : ShownRows(listPage))
        {
            MenuRow shown = all[size_t(row)];
            shown.section = SectionOf(row);
            if (rows.empty() || rows.back().section != shown.section)
                shown.heading = shown.section;
            rows.push_back(std::move(shown));
        }
        return rows;
    }

    namespace
    {
        void AddRoomRows(std::vector<MenuRow>& rows)
        {
            using roomrows::Row;
            using State = roomlink::Room::State;
            const roomlink::Room& room = g_room;
            auto set = [&](Row which, MenuRow::Kind kind, const char* label, std::string value, std::string help) {
                MenuRow& row = rows[size_t(RoomFirst) + size_t(which)];
                row.kind = kind;
                row.label = label;
                row.value = std::move(value);
                row.help = std::move(help);
            };
            using Kind = MenuRow::Kind;
            // What went wrong comes first, on the rows the focus is likely on.
            const std::string note = room.note.empty() ? std::string() : room.note + " ";
            const std::string& name = room.friendName;
            set(Row::Host, Kind::Action, L("Open a room", "Ouvrir un salon"), "",
                note + L("You get a code to send to your friend. The session uses your save.",
                           "Vous recevez un code à envoyer à votre ami. La session utilise votre sauvegarde."));
            set(Row::Join, Kind::Action, L("Join a room", "Rejoindre un salon"), "",
                note + L("With the code your friend sent you. Copy it first: it is filled in for you.",
                           "Avec le code envoyé par votre ami. Copiez-le d'abord : il sera déjà rempli."));
            set(Row::Friend, Kind::Action, L("Your friend", "Votre ami"),
                room.state == State::Connecting ? L("Connecting...", "Connexion...")
                : room.state == State::Starting ? L("Starting...", "Lancement...")
                : !room.friendHere              ? L("Not here yet", "Pas encore là")
                : room.friendReady              ? L("Ready", "Prêt")
                                                : L("Not ready", "Pas prêt"),
                note + (!room.friendHere ? std::string(L("Keep this game open. You can play while you wait.",
                                               "Gardez ce jeu ouvert. Vous pouvez jouer en attendant."))
                           : room.friendFigures.empty() ? name
                                                        : name + ": " + room.friendFigures));
            set(Row::Ready, Kind::Toggle, L("I'm ready", "Je suis prêt"), OnOff(room.ready),
                note + L("The game closes when the session starts. Save first.",
                           "Le jeu se ferme au début de la session. Sauvegardez d'abord."));
            set(Row::Start, Kind::Action, L("Start", "Commencer"), "",
                L("Both games start again, together.", "Les deux jeux redémarrent, ensemble."));
            if (!room.canStart)
                rows[size_t(RoomFirst) + size_t(Row::Start)].unavailable =
                    L("Both players must be ready.", "Les deux joueurs doivent être prêts.");
            set(Row::Figures, Kind::Action, L("Your figures", "Vos figurines"), "",
                L("Player 1's figures on your portal come with you.",
                    "Les figurines du joueur 1 sur votre portail viennent avec vous."));
            set(Row::Code, Kind::Action, L("Copy the room code", "Copier le code du salon"),
                room.code.empty() ? L("Getting it...", "En cours...") : "",
                L("It holds your addresses: send it only to your friend.",
                    "Il contient vos adresses : envoyez-le seulement à votre ami."));
            set(Row::ShowCode, Kind::Toggle, L("Show the code", "Afficher le code"), OnOff(g_showRoomCode),
                g_showRoomCode ? roomrows::Spaced(room.code)
                               : std::string(L("To read it out, with no keyboard.", "Pour le dicter, sans clavier.")));
            set(Row::NewCode, Kind::Action, L("New code", "Nouveau code"), "",
                L("The old code stops working.", "L'ancien code ne marche plus."));
            set(Row::Connection, Kind::Action, L("Connection", "Connexion"), room.connection,
                L("The time to your friend's device and back.", "Le temps d'un aller-retour jusqu'à l'appareil de "
                                                                "votre ami."));
            set(Row::Router, Kind::Toggle, L("Open my router", "Ouvrir mon routeur"), OnOff(room.router),
                L("Lets friends outside your home in. Most routers allow it.",
                    "Laisse entrer vos amis de l'extérieur. La plupart des routeurs l'acceptent."));
            set(Row::Cross, Kind::Toggle, L("Cross-platform sessions", "Sessions entre systèmes"), OnOff(room.cross),
                L("Play with a friend on another system. Not tested yet: both must turn it on.",
                    "Jouer avec un ami sur un autre système. Pas encore testé : chacun doit l'activer."));
            set(Row::Leave, Kind::Action, L("Leave the room", "Quitter le salon"), "", "");
        }
    }

    std::vector<MenuRow> Model::MenuRows() const
    {
        using Kind = MenuRow::Kind;
        const gamemenu::Values& v = gamemenu::Current();
        std::vector<MenuRow> rows(RowCount);
        uint32_t rates[std::size(gamemenu::FrameRates)];
        const size_t rateCount = CappedRates(rates);
        const uint32_t edge = gamemenu::EdgeSmoothingNow();
        static const uint32_t Modes[] = { edgesmoothing::Game, edgesmoothing::Light, edgesmoothing::Off };
        auto row = [](Kind kind, const char* label, std::string value, const char* help, int cost = -1,
                       bool nextStart = false) {
            MenuRow r;
            r.kind = kind;
            r.label = label;
            r.value = std::move(value);
            r.help = help;
            r.cost = cost;
            r.nextStart = nextStart;
            return r;
        };
        rows[Volume] = row(Kind::Slider, L("Volume", "Volume"), std::to_string(v.volume) + " %",
            L("The game's music, voices and effects together.", "La musique, les voix et les effets du jeu ensemble."));
        rows[Volume].percent = int(v.volume);
        rows[PortalSound] = row(Kind::Toggle, L("Portal sound", "Son du portail"), OnOff(v.portalSound),
            L("The traps' voices from the portal's speaker.", "La voix des pièges dans le haut-parleur du portail."));
        auto layoutLabel = [](uint32_t mode) {
            return std::string(mode == speakers::Surround ? "5.1" : L("Stereo", "Stéréo"));
        };
        rows[Speakers] = row(Kind::Choice, L("Speakers", "Enceintes"),
            v.speakers == speakers::Auto ? std::string(L("Auto", "Auto")) + " (" + layoutLabel(v.speakersNow) + ")"
                                         : layoutLabel(v.speakers),
            L("Stereo or 5.1 surround. Auto: 5.1 on a 6-channel output.",
                "Stéréo ou 5.1. Auto : 5.1 sur une sortie à 6 canaux."),
            -1, true);
        rows[Speakers].option = IndexOf(SpeakerModes, std::size(SpeakerModes), v.speakers);
        rows[Speakers].options = int(std::size(SpeakerModes));
        rows[FpsCounter] = row(Kind::Toggle, L("FPS counter", "Compteur d'images"), OnOff(v.showFps),
            L("A small counter in the corner.", "Un petit compteur dans le coin."));
        rows[DebugScreen] = row(Kind::Choice, L("Debug screen", "Écran de débogage"), LevelLabel(v.debugScreen),
            L("Frame times, CPU and GPU over the game. Shift+F3 in play.",
                "Temps d'image, CPU et GPU par-dessus le jeu. Maj+F3 en jeu."));
        rows[DebugScreen].option = int(std::min<uint32_t>(v.debugScreen, 2));
        rows[DebugScreen].options = 3;
        rows[PerfLog] = row(Kind::Toggle, L("Record a performance log", "Enregistrer les performances"),
            OnOff(gamemenu::PerfLogOn()),
            L("A CSV line per frame in the logs folder, for a report.",
                "Une ligne CSV par image dans le dossier des journaux, pour un rapport."));
        const auto [portalState, portalHelp] = PortalVerdictText();
        rows[PortalTest] = row(Kind::Action, L("Test the portal", "Tester le portail"), portalState, "");
        rows[PortalTest].help = portalHelp;
        rows[PortalSetup] = row(Kind::Action, L("Set up the portal", "Configurer le portail"),
            portalsetup::Now() == portalsetup::State::Running ? L("Setting up...", "Configuration...") : "",
            PortalSetupText());
        AddRoomRows(rows);
        rows[Commands] = row(Kind::Action, L("Commands", "Commandes"), "",
            L("The keyboard, pad and mouse keys of the game.",
                "Les touches du clavier, de la manette et de la souris."));
        rows[Fullscreen] = row(Kind::Toggle, L("Fullscreen", "Plein écran"), OnOff(v.fullscreen),
            L("The game fills the screen.", "Le jeu occupe tout l'écran."));
        if (v.screensTitle != nullptr)
        {
            rows[Screens] = row(Kind::Choice, L(v.screensTitle, v.screensFrench), ViewLabel(v.screens),
                L("The console's second screen. Change screens switches it in play.",
                    "Le second écran de la console. Changer d'écran le change en jeu."));
            rows[Screens].option = IndexOf(Views, ViewCount(), v.screens);
            rows[Screens].options = int(ViewCount());
        }
        rows[FrameRate] = row(Kind::Choice, L("Frame rate", "Images par seconde"), std::to_string(v.fpsLimit),
            L("Smoother above 30: more work for the whole machine.",
                "Plus fluide au-delà de 30 : plus de travail pour toute la machine."),
            v.fpsLimit == 30 ? 1 : 3);
        rows[FrameRate].option = IndexOf(rates, rateCount, v.fpsLimit);
        rows[FrameRate].options = int(rateCount);
        rows[AutoFallback] =
            row(Kind::Toggle, L("Drop to 30 FPS when needed", "Passer à 30 FPS si besoin"), OnOff(v.fpsAutoFallback),
                L("30 while 60 cannot be held, back to 60 when it can.",
                    "30 tant que 60 ne tient pas, puis 60 dès que possible."));
        // With FSR on, the sizes it renders the scene at and upscales it to.
        std::string scaleText = v.scale == 0 ? std::string(L("Auto", "Auto")) : "x" + std::to_string(v.scale);
        if (v.upscaler != 0 && (upscale::Active() || upscale::SwitchesLive()))
        {
            const upscale::Sizes sizes = upscale::PresetSizes(upscalemode::Quality(PresetOf(v.upscaler, v.fsrQuality)));
            scaleText = std::to_string(sizes.sceneWidth) + "x" + std::to_string(sizes.sceneHeight) + ", " +
                        UpscalerLabel(v.upscaler) + L(" to ", " vers ") + std::to_string(sizes.outputWidth) + "x" +
                        std::to_string(sizes.outputHeight);
        }
        rows[Scale] = row(Kind::Choice, L("Resolution scale", "Échelle de résolution"), scaleText,
            L("Sharper picture, more work for the graphics card.",
                "Image plus nette, plus de travail pour la carte graphique."),
            v.scale == 0   ? 3
            : v.scale == 1 ? 1
            : v.scale == 2 ? 3
            : v.scale == 3 ? 4
                           : 5,
            true);
        rows[Scale].option = IndexOf(Scales, std::size(Scales), v.scale);
        rows[Scale].options = int(std::size(Scales));
        rows[Upscaler] = row(Kind::Choice, L("Upscaling", "Mise à l'échelle"),
            v.upscaler != 0 ? std::string(UpscalerLabel(v.upscaler)) : std::string(L("Off", "Non")),
            v.upscaler == 3 ? L("AMD FSR 1: fewer pixels drawn, the picture enlarged and sharpened. Light.",
                                  "AMD FSR 1 : moins de pixels dessinés, l'image agrandie et affinée. Léger.")
                            : L("AMD FSR 3: fewer pixels drawn, a sharp picture rebuilt.",
                                  "AMD FSR 3 : moins de pixels dessinés, une image nette reconstruite."),
            v.upscaler == 1 ? 1 : -1, !upscale::SwitchesLive());
        rows[Upscaler].option = IndexOf(Upscalers, std::size(Upscalers), v.upscaler);
        rows[Upscaler].options = int(std::size(Upscalers));
        rows[FsrQuality] =
            row(Kind::Choice, L("FSR quality", "Qualité FSR"), PresetLabel(PresetOf(v.upscaler, v.fsrQuality)),
                L("Lower: fewer pixels, faster, softer.", "Plus bas : moins de pixels, plus rapide, plus doux."));
        rows[FsrQuality].option =
            IndexOf(PresetsOf(v.upscaler), PresetCount(v.upscaler), PresetOf(v.upscaler, v.fsrQuality));
        rows[FsrQuality].options = int(PresetCount(v.upscaler));
        rows[FrameGeneration] =
            row(Kind::Toggle, L("Frame generation", "Génération d'images"), OnOff(v.frameGeneration),
                L("FSR 3 makes a frame between two: twice the frames shown, a little more delay.",
                    "FSR 3 crée une image entre deux : deux fois plus d'images, un peu plus de délai."),
                v.frameGeneration ? 1 : -1);
        switch (gamemenu::FrameGenerationBlocked())
        {
        case gamemenu::FrameGenerationBlock::Later:
            rows[FrameGeneration].unavailable = L("Coming later.", "Bientôt disponible.");
            rows[FrameGeneration].value = OnOff(false); // the setting is ignored meanwhile
            rows[FrameGeneration].cost = -1;
            break;
        case gamemenu::FrameGenerationBlock::Device:
            rows[FrameGeneration].unavailable =
                L("Not available on this graphics card.", "Indisponible sur cette carte graphique.");
            break;
        case gamemenu::FrameGenerationBlock::Game:
            rows[FrameGeneration].unavailable =
                L("Not available in this game yet.", "Pas encore disponible dans ce jeu.");
            break;
        case gamemenu::FrameGenerationBlock::Upscaler:
            rows[FrameGeneration].unavailable = L("Needs Upscaling on FSR 3.", "Demande la mise à l'échelle FSR 3.");
            break;
        case gamemenu::FrameGenerationBlock::None: break;
        }
        rows[Anisotropy] = row(Kind::Choice, L("Texture filtering", "Filtrage des textures"),
            v.anisotropy == 1 ? std::string(L("Off", "Non")) : std::to_string(v.anisotropy) + "x",
            L("Keeps the ground sharp in the distance.", "Garde le sol net au loin."),
            v.anisotropy <= 1   ? 0
            : v.anisotropy <= 4 ? 1
                                : 2,
            true);
        rows[Anisotropy].option = IndexOf(Levels, std::size(Levels), v.anisotropy);
        rows[Anisotropy].options = int(std::size(Levels));
        rows[EdgeSmoothing] = row(Kind::Choice, L("Edge smoothing", "Lissage des bords"), EdgeSmoothingLabel(edge),
            L("Softens jagged edges. Gentle keeps more detail.",
                "Adoucit les bords en escalier. Doux garde plus de détails."),
            edge == edgesmoothing::Off ? 0 : 1);
        rows[EdgeSmoothing].option = IndexOf(Modes, std::size(Modes), edge);
        rows[EdgeSmoothing].options = int(std::size(Modes));
        // The chosen one, and the one that runs when they differ (a change waits for the next start, or a fallback).
        {
            const char* chosen = gpubackend::Label(gpubackend::Backend(v.gpuBackend));
            std::string value = ApiLabel(chosen);
            if (std::string_view(chosen) != gpu::BackendName())
                value += std::string(L(" (now ", " (actuel : ")) + ApiLabel(gpu::BackendName()) + ")";
            rows[GpuBackend] = row(Kind::Choice, L("Graphics API", "API graphique"), value,
                L("Direct3D 12 by default; the game uses the other if it cannot start.",
                    "Direct3D 12 par défaut ; le jeu prend l'autre s'il ne démarre pas."),
                -1, true);
            rows[GpuBackend].option = IndexOf(GpuBackends, std::size(GpuBackends), v.gpuBackend);
            rows[GpuBackend].options = int(std::size(GpuBackends));
        }
        rows[Vsync] = row(Kind::Toggle, L("VSync", "VSync"), OnOff(v.vsync),
            L("Waits for the display: no tearing.", "Attend l'écran : pas de déchirure."), -1, true);
        rows[SkipIntro] = row(Kind::Toggle, L("Skip the start-up logos", "Passer les logos de départ"),
            OnOff(v.skipIntroMovies),
            L("Straight to the title when the game starts.", "Directement à l'écran titre au démarrage."), -1, true);
        rows[HudEdge] = row(Kind::Slider, L("HUD position", "Position de l'interface"), std::to_string(v.hudEdge),
            L("The players' panels, from their own place (0) to the corners of the screen (100).",
                "Les cadres des joueurs, de leur place d'origine (0) aux coins de l'écran (100)."));
        rows[HudEdge].percent = int(v.hudEdge);
        // The settings for the next start: the value saved, which can differ from the one this run started with.
        auto startRow = [&](int at, const char* label, const char* help) {
            const startrows::Row& saved = g_startRows[size_t(StartRowOf(at)->second)];
            if (saved.choices.size() < 2)
                return;
            const startrows::Choice& choice = saved.choices[size_t(saved.at)];
            const bool toggle = saved.choices.size() == 2 && saved.choices[1].value == "1";
            rows[size_t(at)] = row(toggle ? Kind::Toggle : Kind::Choice, label,
                toggle                      ? OnOff(saved.at == 1)
                : choice.english != nullptr ? L(choice.english, choice.french)
                                            : choice.value,
                help, -1, true);
            rows[size_t(at)].option = saved.at;
            rows[size_t(at)].options = int(saved.choices.size());
        };
        startRow(Controllers, L("Controllers", "Manettes"),
            L("Automatic: the keyboard and the first controller are Player 1. Separated: each one is a player.",
                "Automatique : le clavier et la première manette sont le joueur 1. Séparés : chacun est un joueur."));
        startRow(ButtonPictures, L("Button pictures", "Images des boutons"),
            L("The buttons the game shows. Automatic: those of the controller in use.",
                "Les boutons affichés par le jeu. Automatique : ceux de la manette utilisée."));
        startRow(Language, L("Game language", "Langue du jeu"),
            L("The languages on your copy of the game.", "Les langues de votre copie du jeu."));
        startRow(Voices, L("Voices", "Voix"),
            L("The voices can have another language.", "Les voix peuvent avoir une autre langue."));
        startRow(Nightmare, L("Nightmare from start", "Cauchemar dès le début"),
            L("Before you beat the game. Your save is untouched.",
                "Avant d'avoir fini le jeu. La sauvegarde ne change pas."));
        startRow(FourPlayers, L("Players 3 and 4", "Joueurs 3 et 4"),
            L("Two more players, each with their own controller.", "Deux joueurs de plus, chacun avec sa manette."));
        startRow(SharePickups, L("Shared pickups", "Butin partagé"),
            L("Gold, experience and food go to every player.",
                "L'or, l'expérience et la nourriture vont à tous les joueurs."));
        startRow(WindowSize, L("Window size", "Taille de la fenêtre"),
            L("Last used: as it was when the game closed.",
                "La dernière : celle qu'elle avait à la fermeture du jeu."));
        startRow(PortalUse, L("Portal to use", "Portail à utiliser"),
            L("Automatic: a real portal if one is plugged in when the game starts, else the virtual one.",
                "Automatique : un vrai portail s'il est branché au démarrage du jeu, sinon le portail virtuel."));
        startRow(PortalOutput, L("Portal sound output", "Sortie du son du portail"),
            L("Where the computer plays the traps' voices, such as a controller's speaker.",
                "Où l'ordinateur joue la voix des pièges, comme le haut-parleur d'une manette."));
        startRow(AutoOpen, L("Auto-open Toy Box", "Ouvrir la Toy Box seule"),
            L("Opens the Toy Box when the game asks for a figure.",
                "Ouvre la Toy Box quand le jeu demande une figurine."));
        startRow(KeepCopies, L("Keep a copy of real toys", "Garder une copie des vrais jouets"),
            L("Play each toy later without it, and change its stats in the Toy Box.",
                "Jouez chaque jouet plus tard sans lui, et changez ses stats dans la Toy Box."));
        startRow(ShareCollection, L("Share the collection", "Partager la collection"),
            L("A figure played in one game joins the collection of the others when a save loads.",
                "Une figurine jouée dans un jeu rejoint la collection des autres au chargement d'une sauvegarde."));
        if (netplay::Online())
        {
            rows[Language] = row(Kind::Choice, L("Game language", "Langue du jeu"), v.language, "");
            rows[Voices] = row(Kind::Choice, L("Voices", "Voix"), v.voiceLanguage, "");
            rows[Nightmare] =
                row(Kind::Toggle, L("Nightmare from start", "Cauchemar dès le début"), OnOff(v.nightmareFromStart), "");
        }
        for (int cheat = CheatFirst; cheat <= CheatLast; cheat++)
            rows[size_t(cheat)] = row(Kind::Toggle, L(CheatOf(cheat).english, CheatOf(cheat).french),
                OnOff((v.cheats & CheatOf(cheat).cheat) != 0),
                CheatOf(cheat).cheat == cheats::Gold ? L("Your gold stays full. The gold is kept by your figures.",
                                                           "Votre or reste au maximum. Vos figurines gardent cet or.")
                : CheatOf(cheat).cheat == cheats::Revive
                    ? L("A Skylander out of health: take it off the portal and put it back.",
                          "Un Skylander sans vie : retirez-le du portail et remettez-le.")
                    : L("Changes the game while on; the save is not changed.",
                          "Change le jeu tant qu'il est actif ; la sauvegarde ne change pas."));
        rows[CheatXp] = row(Kind::Choice, L("XP multiplier", "Multiplicateur d'XP"), "x" + std::to_string(v.cheatXp),
            L("Every gain of experience, multiplied. x0: no XP, the level stays. Your figures keep it.",
                "Chaque gain d'expérience, multiplié. x0 : pas d'XP, le niveau ne bouge pas. Vos figurines le "
                "gardent."));
        rows[CheatXp].option = IndexOf(cheats::Multipliers, std::size(cheats::Multipliers), v.cheatXp);
        rows[CheatGold] =
            row(Kind::Choice, L("Gold multiplier", "Multiplicateur d'or"), "x" + std::to_string(v.cheatGold),
                L("Every gain of gold, multiplied. x0: no gold. Your figures keep it.",
                    "Chaque gain d'or, multiplié. x0 : pas d'or. Vos figurines le gardent."));
        rows[CheatGold].option = IndexOf(cheats::Multipliers, std::size(cheats::Multipliers), v.cheatGold);
        rows[CheatXp].options = rows[CheatGold].options = int(std::size(cheats::Multipliers));
        for (size_t i = 0; i < ::game::Current().chestRows.size(); i++)
        {
            const chests::MenuKind& kind = ::game::Current().chestRows[i];
            MenuRow& chest = rows[ChestFirst + i];
            chest = row(Kind::Choice, L(kind.english, kind.french),
                std::to_string(g_chestsWaiting ? g_chestsWaiting->counts[i] : 0),
                L("How many to add. They appear the next time this save reaches the Academy.",
                    "Combien en ajouter. Ils apparaissent la prochaine fois que cette sauvegarde atteint l'Académie."));
            if (!g_chestsWaiting)
                chest.unavailable = L("Reach the Academy once first.", "Atteignez d'abord une fois l'Académie.");
        }
        rows[NoCheats] =
            row(Kind::Action, L("No cheats for this game yet", "Pas encore de triches pour ce jeu"), "", "");
        rows[NoCheats].unavailable = L("Nothing to turn on here.", "Rien à activer ici.");
        rows[CompleteSave] = row(Kind::Action, L("Complete this save", "Terminer cette sauvegarde"),
            completesave::Requested() ? L("Asked", "Demandé") : "",
            L("The story and all it counts toward 100% done in the slot you play. That slot earns no more "
              "achievements.",
                "L'histoire et tout ce qui compte pour les 100 % finis dans l'emplacement joué. Il ne gagne plus de "
                "succès."));
        if (netplay::Online())
        {
            rows[CompleteSave].unavailable = L("Not online", "Pas en ligne");
            rows[HudEdge].unavailable = L("Not online", "Pas en ligne");
            for (int locked : { FrameRate, AutoFallback, SkipIntro, Language, Voices, Nightmare })
                rows[locked].unavailable = L("Set by the host", "Défini par l'hôte");
            for (int cheat = CheatFirst; cheat <= CheatLast; cheat++)
                rows[size_t(cheat)].unavailable = L("Set by the host", "Défini par l'hôte");
            rows[CheatXp].unavailable = rows[CheatGold].unavailable = L("Not online", "Pas en ligne");
        }
        return rows;
    }

    void Model::FocusSettingsRow(int row, int step)
    {
        settingsRow = std::clamp(row, 0, SettingsRowTotal() - 1);
        MenuStep(ShownRows(listPage)[size_t(settingsRow)], step);
        m_dirty = true;
    }

    void Model::RunSettings(Command command)
    {
        const int total = SettingsRowTotal();
        switch (command)
        {
        case Command::Up: settingsRow = (settingsRow + total - 1) % total; break;
        case Command::Down: settingsRow = (settingsRow + 1) % total; break;
        case Command::Left:
        case Command::Right:
        case Command::Accept:
            // Left on a row without a value to change goes into the rail.
            if (command == Command::Left && SettingsRows()[size_t(settingsRow)].kind == MenuRow::Kind::Action)
            {
                FocusRail();
                break;
            }
            MenuStep(ShownRows(listPage)[size_t(settingsRow)], command == Command::Left    ? -1
                                                               : command == Command::Right ? 1
                                                                                           : 0);
            break;
        case Command::PreviousSection:
        case Command::NextSection:
            OpenPage(look::PageStep(CurrentPage(), command == Command::NextSection ? 1 : -1, roomclient::Available()));
            break;
        case Command::Back: Leave(); break;
        default: break;
        }
    }

    // `row` is a Row; `step` -1 / +1 changes a value (a toggle flips, a choice moves along its list, the
    // volume by 10), 0 does the row.
    void Model::MenuStep(int row, int step)
    {
        if (netplay::Online() && (row == Language || row == Voices || row == Nightmare || row == FrameRate ||
                                     row == AutoFallback || row == SkipIntro || IsCheat(row) || row == CheatXp ||
                                     row == CheatGold || row == CompleteSave || row == HudEdge))
            return;
        const gamemenu::Values& v = gamemenu::Current();
        bool saved = true;
        auto flip = [&](bool value, bool (*set)(bool)) { saved = set(!value); };
        auto along = [&](const uint32_t* list, size_t count, uint32_t value, bool (*set)(uint32_t)) {
            if (count == 0)
                return;
            int at = 0;
            for (size_t i = 0; i < count; i++)
                if (list[i] == value)
                    at = int(i);
            // Accept (0) moves on and wraps; Left / Right stop at the ends.
            int to = step == 0 ? (at + 1) % int(count) : std::clamp(at + step, 0, int(count) - 1);
            saved = set(list[to]);
        };
        switch (row)
        {
        case Volume:
            if (step != 0)
                saved = gamemenu::SetVolume(uint32_t(std::clamp(int(v.volume) / 10 * 10 + step * 10, 0, 100)));
            break;
        case PortalSound: flip(v.portalSound, gamemenu::SetPortalSound); break;
        case HudEdge:
            if (step != 0)
                saved = gamemenu::SetHudEdge(uint32_t(std::clamp(int(v.hudEdge) / 10 * 10 + step * 10, 0, 100)));
            break;
        case CheatXp:
            along(cheats::Multipliers, std::size(cheats::Multipliers), v.cheatXp, gamemenu::SetCheatXp);
            break;
        case CheatGold:
            along(cheats::Multipliers, std::size(cheats::Multipliers), v.cheatGold, gamemenu::SetCheatGold);
            break;
        case Speakers: along(SpeakerModes, std::size(SpeakerModes), v.speakers, gamemenu::SetSpeakers); break;
        case FpsCounter: flip(v.showFps, gamemenu::SetShowFps); break;
        case DebugScreen:
        {
            static const uint32_t DebugLevels[] = { 0, 1, 2 };
            along(DebugLevels, 3, v.debugScreen, gamemenu::SetDebugScreen);
            break;
        }
        case PerfLog:
            if (gamemenu::SetPerfLog(!gamemenu::PerfLogOn()))
            {
                if (gamemenu::PerfLogOn())
                    Toast(L("Recording: a CSV file in the logs folder",
                              "Enregistrement : un fichier CSV dans le dossier des journaux"),
                        4);
            }
            else
                Toast(L("Could not create the performance log", "Impossible de créer le journal de performances"), 4);
            return;
        case Commands:
            if (step == 0)
                OpenPage(look::Page::Controls);
            return;
        case Fullscreen: flip(v.fullscreen, gamemenu::SetFullscreen); break;
        case Screens: along(Views, ViewCount(), v.screens, gamemenu::SetScreens); break;
        case FrameRate:
        {
            uint32_t rates[std::size(gamemenu::FrameRates)];
            along(rates, CappedRates(rates), v.fpsLimit, gamemenu::SetFpsLimit);
            break;
        }
        case AutoFallback: flip(v.fpsAutoFallback, gamemenu::SetFpsAutoFallback); break;
        case Scale: along(Scales, std::size(Scales), v.scale, gamemenu::SetScale); break;
        case Upscaler: along(Upscalers, std::size(Upscalers), v.upscaler, gamemenu::SetUpscaler); break;
        case FsrQuality:
            along(PresetsOf(v.upscaler), PresetCount(v.upscaler), PresetOf(v.upscaler, v.fsrQuality),
                gamemenu::SetFsrQuality);
            break;
        case FrameGeneration:
            if (gamemenu::FrameGenerationBlocked() != gamemenu::FrameGenerationBlock::None)
                return;
            flip(v.frameGeneration, gamemenu::SetFrameGeneration);
            break;
        case Anisotropy: along(Levels, std::size(Levels), v.anisotropy, gamemenu::SetAnisotropy); break;
        case EdgeSmoothing:
        {
            static const uint32_t Modes[] = { edgesmoothing::Game, edgesmoothing::Light, edgesmoothing::Off };
            along(Modes, 3, gamemenu::EdgeSmoothingNow(), gamemenu::SetEdgeSmoothing);
            break;
        }
        case GpuBackend: along(GpuBackends, std::size(GpuBackends), v.gpuBackend, gamemenu::SetGpuBackend); break;
        case Vsync: flip(v.vsync, gamemenu::SetVsync); break;
        case SkipIntro: flip(v.skipIntroMovies, gamemenu::SetSkipIntroMovies); break;
        case CompleteSave:
            if (step != 0 || completesave::Requested())
                return;
            Ask({ L("Complete this save?", "Terminer cette sauvegarde ?"),
                L("Every chapter is marked done, with all it counts toward 100%, in the save slot you are playing, "
                  "at once in a level or, in some games, the next time you are in the hub. "
                  "This cannot be undone, and that slot earns no more achievements (your other slots still do). The "
                  "save as it was stays in the saves backups.",
                    "Tous les chapitres sont marqués finis, avec tout ce qu'ils comptent pour les 100 %, dans "
                    "l'emplacement de sauvegarde joué, tout de suite dans un niveau ou, dans certains jeux, la "
                    "prochaine fois que vous êtes au hub. C'est irréversible, et "
                    "cet emplacement ne gagne plus de succès (vos autres "
                    "emplacements, si). La sauvegarde d'avant reste dans les copies de sauvegarde."),
                { L("Complete", "Terminer"), L("Cancel", "Annuler") }, 1, true, [this](int choice) {
                    if (choice != 0)
                        return;
                    completesave::Request();
                    fprintf(stderr, "[gamemenu] complete this save: asked\n");
                    Toast(L("The save will be completed", "La sauvegarde va être terminée"), 5);
                } });
            return;
        case PortalTest: LookAtPortal(); return;
        case PortalSetup:
            if (step == 0)
                portalsetup::Start();
            return;
        case RoomFirst + int(roomrows::Row::Host):
            if (step == 0)
                roomclient::Send({ "host", {} });
            return;
        case RoomFirst + int(roomrows::Row::Join):
            if (step == 0)
                OpenRoomCode();
            return;
        case RoomFirst + int(roomrows::Row::Ready):
            if (g_room.ready)
            {
                roomclient::Send({ "ready", { "0" } });
                return;
            }
            Ask({ L("Ready to start?", "Prêt à commencer ?"),
                L("The game closes when the session starts. What it has not saved is lost.",
                    "Le jeu se ferme au début de la session. Ce qu'il n'a pas enregistré est perdu."),
                { L("I'm ready", "Je suis prêt"), L("Not yet", "Pas encore") }, 1, false, [](int choice) {
                    if (choice == 0)
                        roomclient::Send({ "ready", { "1" } });
                } });
            return;
        case RoomFirst + int(roomrows::Row::Start):
            if (step == 0 && g_room.canStart)
                roomclient::Send({ "start", {} });
            return;
        case RoomFirst + int(roomrows::Row::Figures):
            if (step == 0)
                OpenPage(look::Page::ToyBox);
            return;
        case RoomFirst + int(roomrows::Row::Code):
            if (step == 0 && !g_room.code.empty())
                Toast(SDL_SetClipboardText(g_room.code.c_str())
                          ? L("Room code copied: paste it in a message to your friend",
                                "Code copié : collez-le dans un message à votre ami")
                          : L("Could not copy the code", "Impossible de copier le code"),
                    5);
            return;
        case RoomFirst + int(roomrows::Row::ShowCode): g_showRoomCode = !g_showRoomCode; return;
        case RoomFirst + int(roomrows::Row::NewCode):
            if (step == 0)
                roomclient::Send({ "newcode", {} });
            return;
        case RoomFirst + int(roomrows::Row::Router):
            roomclient::Send({ "router", { g_room.router ? "0" : "1" } });
            return;
        case RoomFirst + int(roomrows::Row::Cross): roomclient::Send({ "cross", { g_room.cross ? "0" : "1" } }); return;
        case RoomFirst + int(roomrows::Row::Leave):
            if (step == 0)
                roomclient::Send({ "leave", {} });
            return;
        case RoomFirst + int(roomrows::Row::Friend):
        case RoomFirst + int(roomrows::Row::Connection): return; // only say how it is
        default:
            if (const auto* start = StartRowOf(row))
            {
                saved = StepStartRow(start->second, step);
                break;
            }
            if (IsChest(row))
            {
                const std::vector<std::string_view> keys = ChestKeys();
                ChestFiles().Ask(size_t(row - ChestFirst), step == 0 ? 1 : step, keys);
                g_chestsWaiting = ChestFiles().Waiting(keys);
                return;
            }
            if (!IsCheat(row))
                return;
            saved = gamemenu::SetCheat(CheatOf(row).cheat, (v.cheats & CheatOf(row).cheat) == 0);
            break;
        }
        if (!saved)
            Toast(L("Could not save the setting (it applies to this run)",
                      "Réglage non enregistré (valable pour cette partie)"),
                4);
    }

    void Model::OpenCommands()
    {
        LoadCommands();
        open = true;
        screen = Screen::Commands;
        commandRow = commandColumn = 0;
        waiting = Waiting::None;
        fprintf(stderr, "[gamemenu] commands opened\n");
    }

    // --- Achievements ----------------------------------------------------------------------------------------------------

    int Model::AchievementsUnlocked() const
    {
        int count = 0;
        for (const ToyboxAchievementRow& row : achievementRows)
            count += row.unlocked != 0 ? 1 : 0;
        return count;
    }

    std::vector<int> Model::AchievementsShown() const
    {
        std::vector<int> shown;
        for (size_t i = 0; i < achievementRows.size(); i++)
        {
            bool unlocked = achievementRows[i].unlocked != 0;
            if (achievementTab == 0 || (achievementTab == 1) == unlocked)
                shown.push_back(int(i));
        }
        return shown;
    }

    void Model::SetAchievementTab(int tab)
    {
        achievementTab = std::clamp(tab, 0, 2);
        achievementCursor = achievementFirstRow = 0;
        achievementFollowed = -1;
        m_dirty = true;
    }

    void Model::ScrollPage(float rows)
    {
        // The drawing keeps both within the list's ends.
        if (screen == Screen::Settings)
            settingsScroll += rows * (look::SettingsRowHeight + look::SettingsRowGap);
        else if (screen == Screen::Achievements)
            achievementFirstRow = std::max(achievementFirstRow + (rows > 0 ? 1 : -1), 0);
        else
            return;
        m_dirty = true;
    }

    void Model::FocusAchievement(int index)
    {
        achievementCursor = index;
        m_dirty = true;
    }

    void Model::RunAchievements(Command command)
    {
        const int count = int(AchievementsShown().size()), columns = look::AchievementColumns;
        auto move = [&](int to) {
            if (count > 0)
                achievementCursor = std::clamp(to, 0, count - 1);
        };
        switch (command)
        {
        case Command::Left:
            if (achievementCursor % columns > 0)
                move(achievementCursor - 1);
            else
                FocusRail();
            break;
        case Command::Right:
            if (achievementCursor % columns < columns - 1 && achievementCursor + 1 < count)
                move(achievementCursor + 1);
            break;
        case Command::Up:
            if (achievementCursor >= columns)
                move(achievementCursor - columns);
            break;
        case Command::Down:
            if (achievementCursor / columns < (count - 1) / columns)
                move(achievementCursor + columns);
            break;
        case Command::PreviousSection: SetAchievementTab((achievementTab + 2) % 3); break;
        case Command::NextSection: SetAchievementTab((achievementTab + 1) % 3); break;
        case Command::Back: Leave(); break;
        default: break;
        }
    }

    namespace
    {
        const char* ToyboxLabel(int which)
        {
            return which == 0   ? L("Open the Toy Box", "Ouvrir la Toy Box")
                   : which == 1 ? L("Add a figure", "Ajouter une figurine")
                   : which == 2 ? L("Clear the figures", "Retirer les figurines")
                   : which == 3 ? L("Take off your Skylander", "Retirer votre Skylander")
                                : L("Change screens", "Changer d'écran");
        }

        std::string MouseName(mouse::Button button)
        {
            switch (button)
            {
            case mouse::Left: return L("Left click", "Clic gauche");
            case mouse::Right: return L("Right click", "Clic droit");
            case mouse::Middle: return L("Middle click", "Clic molette");
            case mouse::X1: return L("Mouse 4", "Souris 4");
            case mouse::X2: return L("Mouse 5", "Souris 5");
            case mouse::WheelUp: return L("Wheel up", "Molette haut");
            case mouse::WheelDown: return L("Wheel down", "Molette bas");
            default: return "-";
            }
        }

        size_t ActionOf(const commands::Row& row)
        {
            for (size_t i = 0; i < std::size(g_keyActions); i++)
                if (std::string_view(row.action) == g_keyActions[i].name)
                    return i;
            return 0;
        }

        void SaveFailed(const std::function<void(const std::string&)>& toast)
        {
            toast(L("Could not save the setting (it applies to this run)",
                "Réglage non enregistré (valable pour cette partie)"));
        }
    }

    std::vector<std::string> Model::CommandHeaders() const
    {
        std::vector<std::string> headers(ColumnCount);
        headers[KeyColumn] = L("Keyboard", "Clavier");
        headers[PadColumn] = L("Controller", "Manette");
        headers[MouseColumn] = L("Mouse", "Souris");
        return headers;
    }

    std::vector<CommandLine> Model::CommandLines() const
    {
        std::vector<CommandLine> lines;
        const bool mouseOn = commands::MouseOn(g_commands, game);
        lines.push_back({ L("Mouse", "Souris"), {}, mouseOn ? L("On", "Oui") : L("Off", "Non") });
        mouse::Button buttons[mouse::ActionCount];
        mouse::Effective(commands::MouseLines(g_commands, game), ::game::Current().mouseDefaults, buttons);
        const std::span<const commands::Row> rows = InputRows();
        for (size_t slot = 0; slot < rows.size(); slot++)
        {
            const commands::Row& row = rows[slot];
            CommandLine line{ L(row.label, row.french), std::vector<CommandLine::Cell>(ColumnCount), {} };
            line.cells[KeyColumn] = { KeyName(commands::Key(g_commands, game, row)), true,
                commands::SlotConflict(g_commands, game, rows, slot) };
            if (row.pad == nullptr)
                line.cells[PadColumn] = { StickName(row.action), false };
            else
            {
                std::string pads;
                for (int button = 0; button < PadButtonCount; button++)
                    if (commands::PadTarget(g_commands, game, button) == PadButtonIndex(row.pad))
                        pads += (pads.empty() ? "" : ", ") + PadName(button);
                line.cells[PadColumn] = { pads.empty() ? "-" : pads, true };
            }
            line.cells[MouseColumn] = { MouseName(buttons[ActionOf(row)]), mouseOn };
            lines.push_back(std::move(line));
        }
        const bool screens = gamemenu::Current().screensShortcut;
        for (int which = 0; which < commands::ToyboxKeyCount; which++)
        {
            if (which == commands::ScreensKey && !screens)
                continue;
            CommandLine line{ ToyboxLabel(which), std::vector<CommandLine::Cell>(ColumnCount), {} };
            line.cells[KeyColumn] = { KeyName(commands::ToyboxKey(g_commands, which)), true,
                commands::SlotConflict(g_commands, game, rows, rows.size() + size_t(which)) };
            if (which == 0 && commands::ToyboxTab(g_commands))
                line.cells[KeyColumn].text += ", " + KeyName("Tab");
            lines.push_back(std::move(line));
        }
        const auto shortcuts = commands::Read(g_commands, game).toyboxPad;
        const char* english[] = { "Quick swap wheel", "Open the Toy Box (pad)", "Open the F3 menu",
            "Add a figure (pad)", "Clear the figures (pad)", "Take off your Skylander (pad)", "Change screens (pad)" };
        const char* french[] = { "Roue de sélection", "Ouvrir la Toy Box (manette)", "Ouvrir le menu F3",
            "Ajouter une figurine (manette)", "Retirer les figurines (manette)", "Retirer votre Skylander (manette)",
            "Changer d'écran (manette)" };
        for (int action = 0; action < toybox::pad::Count; ++action)
        {
            if (action == toybox::pad::Screens && !screens)
                continue;
            const auto binding = shortcuts.buttons[size_t(action)];
            std::string text = binding.first < 0 ? "-" : PadName(binding.first);
            if (binding.first >= 0 && binding.second >= 0)
                text += " + " + PadName(binding.second);
            CommandLine line{ L(english[action], french[action]), std::vector<CommandLine::Cell>(ColumnCount), {} };
            line.cells[PadColumn] = { text, true, commands::PadConflict(g_commands, game, rows, action) >= 0 };
            lines.push_back(std::move(line));
        }
        lines.push_back({ L("Reset to defaults", "Valeurs par défaut"), {}, {} });
        lines.push_back({ L("Back", "Retour"), {}, {} });
        if (waiting != Waiting::None && commandRow < int(lines.size()) && !lines[size_t(commandRow)].cells.empty())
            lines[size_t(commandRow)].cells[size_t(commandColumn)].text =
                waiting == Waiting::Key         ? L("Press a key", "Appuyez sur une touche")
                : waiting == Waiting::PadButton ? L("Press a button", "Appuyez sur un bouton")
                                                : L("Click or scroll", "Cliquez ou tournez la molette");
        if (waiting == Waiting::PadButton && ExtraOf(commandRow) >= PadWheel && g_shortcutFirst >= 0)
            lines[size_t(commandRow)].cells[PadColumn].text = PadName(g_shortcutFirst) + " + ...";
        return lines;
    }

    bool Model::WaitsForSecondButton() const { return waiting == Waiting::PadButton && g_shortcutFirst >= 0; }

    bool Model::CanRemoveShortcut() const
    {
        const int action = ExtraOf(commandRow) - PadWheel;
        return action >= 0 && action < toybox::pad::Count && toybox::pad::CanUnbind(action) &&
               commands::Read(g_commands, game).toyboxPad.buttons[size_t(action)].first >= 0;
    }

    void Model::FocusCommand(int row, int cell)
    {
        if (waiting != Waiting::None)
            return;
        commandRow = row;
        if (cell >= 0)
            commandColumn = cell;
        RunCommands(Command::Accept);
    }

    void Model::RunCommands(Command command)
    {
        if (waiting != Waiting::None)
            return; // toybox.cpp hands the key, the button or the click to TakeKey / TakePadButton / TakeMouse
        const int rowCount = int(InputRows().size()), lineCount = rowCount + int(Extras().size());
        auto notify = [this](const std::string& text) { Toast(text, 5); };
        m_dirty = true;
        switch (command)
        {
        case Command::Up: commandRow = (commandRow + lineCount - 1) % lineCount; break;
        case Command::Down: commandRow = (commandRow + 1) % lineCount; break;
        case Command::Left:
            if (commandColumn == 0)
                FocusRail();
            commandColumn = std::max(commandColumn - 1, 0);
            break;
        case Command::Right: commandColumn = std::min(commandColumn + 1, ColumnCount - 1); break;
        case Command::Back: Leave(); break;
        case Command::Options:
            if (CanRemoveShortcut())
            {
                const char* line = toybox::pad::Lines[ExtraOf(commandRow) - PadWheel];
                if (ChangeCommands([&](LauncherConfig& config) { config["input"][line] = "none"; }))
                    Toast(L("Shortcut removed", "Raccourci retiré"));
                else
                    SaveFailed(notify);
                fprintf(stderr, "[gamemenu] %s = none\n", line);
            }
            break;
        case Command::PreviousSection:
        case Command::NextSection:
            OpenPage(look::PageStep(
                look::Page::Controls, command == Command::NextSection ? 1 : -1, roomclient::Available()));
            break;
        case Command::Accept:
            if (commandRow > 0 && commandRow <= rowCount)
            {
                const commands::Row& row = InputRows()[size_t(commandRow - 1)];
                if (commandColumn == PadColumn && row.pad == nullptr)
                {
                    Toast(L("A stick's directions keep their stick", "Les directions d'un stick restent sur le stick"));
                    break;
                }
                if (commandColumn == MouseColumn && !commands::MouseOn(g_commands, game))
                {
                    Toast(L("Turn the Mouse row on first", "Activez d'abord la ligne Souris"));
                    break;
                }
                waiting = commandColumn == KeyColumn   ? Waiting::Key
                          : commandColumn == PadColumn ? Waiting::PadButton
                                                       : Waiting::MouseButton;
                fprintf(stderr, "[gamemenu] commands: waiting for a %s for %s\n",
                    waiting == Waiting::Key         ? "key"
                    : waiting == Waiting::PadButton ? "pad button"
                                                    : "mouse button",
                    row.action);
                break;
            }
            switch (const int extra = ExtraOf(commandRow))
            {
            case MouseSwitch:
            {
                bool on = !commands::MouseOn(g_commands, game);
                if (!ChangeCommands(
                        [&](LauncherConfig& config) { commands::SetMouseOn(config, game, InputRows(), on); }))
                    SaveFailed(notify);
                fprintf(stderr, "[gamemenu] mouse = %d\n", on ? 1 : 0);
                break;
            }
            case ToyboxOpen:
            case ToyboxAdd:
            case ToyboxClear:
            case ToyboxTakeOff:
            case ScreensKey:
                commandColumn = KeyColumn; // keyboard only
                waiting = Waiting::Key;
                fprintf(stderr, "[gamemenu] commands: waiting for a key for %s\n",
                    commands::ToyboxLines[extra - ToyboxOpen]);
                break;
            case PadWheel:
            case PadToybox:
            case PadMenu:
            case PadToyboxAdd:
            case PadToyboxClear:
            case PadToyboxTakeOff:
            case PadScreens:
                commandColumn = PadColumn;
                g_shortcutFirst = -1;
                waiting = Waiting::PadButton;
                break;
            case ResetLine:
            {
                bool saved =
                    ChangeCommands([&](LauncherConfig& config) { commands::Reset(config, game, InputRows()); });
                fprintf(stderr, "[gamemenu] commands reset to the defaults\n");
                if (saved)
                    Toast(L("Commands reset", "Commandes réinitialisées"), 5);
                else
                    SaveFailed(notify);
                break;
            }
            default: Leave(); break;
            }
            break;
        default: break;
        }
    }

    void Model::TakeKey(int scancode)
    {
        if (scancode == 0 && waiting != Waiting::None)
        {
            waiting = Waiting::None;
            g_shortcutFirst = -1;
            m_dirty = true;
            fprintf(stderr, "[gamemenu] commands: cancelled\n");
            return;
        }
        const char* keyName = SDL_GetScancodeName(SDL_Scancode(scancode));
        if (waiting != Waiting::Key || keyName == nullptr || *keyName == 0)
            return;
        const size_t rowCount = InputRows().size();
        // Slots: the game's rows, then the Toy Box's keys, one line below theirs (the mouse's switch comes first).
        const size_t slot = size_t(commandRow) - 1;
        // F3 opens this menu; Tab opens the Toy Box while its own key is not set.
        if (scancode == SDL_SCANCODE_F3 ||
            (scancode == SDL_SCANCODE_TAB && commands::ToyboxTab(g_commands) && slot != rowCount))
        {
            Toast(L("This key opens the menus", "Cette touche ouvre les menus"));
            return;
        }
        int other = -1;
        bool saved = ChangeCommands(
            [&](LauncherConfig& config) { other = commands::SetKey(config, game, InputRows(), slot, keyName); });
        const std::string line =
            slot < rowCount ? std::string("key_") + InputRows()[slot].action : commands::ToyboxLines[slot - rowCount];
        if (other >= 0)
        {
            const size_t shared = size_t(other);
            const std::string otherLine = shared < rowCount ? std::string("key_") + InputRows()[shared].action
                                                            : commands::ToyboxLines[shared - rowCount];
            fprintf(stderr, "[gamemenu] %s = %s (also on: %s)\n", line.c_str(), keyName, otherLine.c_str());
            if (std::string label = commands::SlotLabel(InputRows(), shared, French()); !label.empty())
                Toast(std::string(L("Also used by ", "Aussi utilisée par ")) + label);
        }
        else
        {
            toast.clear();
            fprintf(stderr, "[gamemenu] %s = %s\n", line.c_str(), keyName);
        }
        if (!saved)
            SaveFailed([this](const std::string& text) { Toast(text, 5); });
        waiting = Waiting::None;
        settle = true;
        m_dirty = true;
    }

    void Model::TakePadButton(int button)
    {
        if (waiting != Waiting::PadButton || button < 0 || button >= toybox::pad::ButtonCount)
            return;
        const int action = ExtraOf(commandRow) - PadWheel;
        if (action >= 0 && action < toybox::pad::Count)
        {
            m_dirty = true;
            if (action != toybox::pad::Wheel && g_shortcutFirst < 0)
            {
                g_shortcutFirst = button;
                return;
            }
            // The same button twice: that button alone.
            const toybox::pad::Binding binding = action == toybox::pad::Wheel || button == g_shortcutFirst
                                                     ? toybox::pad::Binding{ button, -1 }
                                                     : toybox::pad::Binding{ g_shortcutFirst, button };
            const std::string value = toybox::pad::Format(binding);
            const bool saved =
                ChangeCommands([&](LauncherConfig& config) { config["input"][toybox::pad::Lines[action]] = value; });
            const int conflict = commands::PadConflict(g_commands, game, InputRows(), action);
            if (binding.first == toybox::pad::HomeButton || binding.second == toybox::pad::HomeButton)
                Toast(L("Windows and Steam can also react to Home: turn it off in their settings.",
                    "Windows et Steam peuvent aussi réagir à Home : désactivez-le dans leurs réglages."));
            else if (conflict >= 0 && size_t(conflict) < InputRows().size())
                Toast(std::string(L("Also used by ", "Aussi utilisé par ")) +
                      commands::SlotLabel(InputRows(), size_t(conflict), French()));
            else if (conflict >= 0)
                Toast(L("Also used by the game", "Aussi utilisé par le jeu"));
            else
                toast.clear();
            fprintf(stderr, "[gamemenu] %s = %s\n", toybox::pad::Lines[action], value.c_str());
            if (!saved)
                SaveFailed([this](const std::string& text) { Toast(text, 5); });
            g_shortcutFirst = -1;
            waiting = Waiting::None;
            settle = true;
            return;
        }
        const commands::Row& row = InputRows()[size_t(commandRow - 1)];
        if (button >= PadButtonCount)
            return; // Home does no game action: still waiting
        const int job = PadButtonIndex(row.pad);
        int other = -1;
        bool saved = ChangeCommands(
            [&](LauncherConfig& config) { other = commands::SetPad(config, game, InputRows(), job, button); });
        if (other >= 0)
        {
            int moved = commands::PadTarget(g_commands, game, other);
            fprintf(stderr, "[gamemenu] pad_%s = %s (swapped: pad_%s = %s)\n", g_padButtons[button], row.pad,
                g_padButtons[other], moved < 0 ? "none" : g_padButtons[moved]);
        }
        else
            fprintf(stderr, "[gamemenu] pad_%s = %s\n", g_padButtons[button], row.pad);
        if (!saved)
            SaveFailed([this](const std::string& text) { Toast(text, 5); });
        waiting = Waiting::None;
        settle = true;
        m_dirty = true;
    }

    void Model::TakeMouse(int button)
    {
        if (waiting != Waiting::MouseButton || button <= mouse::None || button >= mouse::Count)
            return;
        const commands::Row& row = InputRows()[size_t(commandRow - 1)];
        const size_t action = ActionOf(row);
        int other = -1;
        bool saved = ChangeCommands([&](LauncherConfig& config) {
            other = commands::SetMouse(
                config, game, InputRows(), ::game::Current().mouseDefaults, action, mouse::Button(button));
        });
        if (other >= 0)
            fprintf(stderr, "[gamemenu] mouse_%s = %s (mouse_%s = none)\n", row.action,
                mouse::Name(mouse::Button(button)), g_keyActions[other].name);
        else
            fprintf(stderr, "[gamemenu] mouse_%s = %s\n", row.action, mouse::Name(mouse::Button(button)));
        if (!saved)
            SaveFailed([this](const std::string& text) { Toast(text, 5); });
        waiting = Waiting::None;
        settle = true;
        m_dirty = true;
    }
}
