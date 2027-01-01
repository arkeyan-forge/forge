// The F3 menu's settings on this host (host/gamemenu.h), saved in the game's sections of launcher.ini. The volume, the
// FPS counter, the debug screen, full screen, the frame rate and the cheats change at once, the others at the next start.
// shortcut: no FSR or speaker layout (their rows are hidden, gpuExtrasShown), when the host links the Xbox host's
// upscaler.
#include "host/console_input.h"
#include "host/gamemenu.h"
#include "d3d/render_stats.h"
#include "game.h"
#include "gpu/gpu_backend.h"
#include "gpu/edge_smoothing.h"
#include "host/cheats.h"
#include "host/collection/datadir.h"
#include "host/debug_screen.h"
#include "host/env.h"
#include "host/glyphs.h"
#include "host/launcher.h"
#include "host/log.h"
#include "host/machine_state.h"
#include "host/report.h"
#include "host/second_screen.h"
#include "host/settings.h"
#include "host/toybox_host.h"
#include "kernel/video.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace
{
    consoleinput::MenuHost g_host;
    gamemenu::Values g_values;
    SDL_Window* g_window = nullptr;
    windowsize::Size g_windowLast;
    bool g_restart = false;
    uint64_t g_countStart = 0, g_countFrames = 0; // the FPS counter's last half second
    std::string g_fpsText = "-- FPS";

    // The file is read and written whole: every other key stays.
    bool Save(const char* section, const char* key, const std::string& value)
    {
        const std::string path = LauncherConfigPath();
        LauncherConfig config = LoadLauncherConfig(path);
        config[std::string(ToyboxGameId()) + section][key] = value;
        fprintf(stderr, "[gamemenu] %s = %s\n", key, value.c_str());
        if (SaveLauncherConfig(path, config))
            return true;
        fprintf(stderr, "[gamemenu] cannot write %s: %s\n", path.c_str(), SDL_GetError());
        return false;
    }

    bool SaveForNextStart(const char* key, const std::string& value)
    {
        g_restart = true;
        return Save(".video", key, value);
    }

    fs::path LogFolder()
    {
        const char* chosen = arkeyanenv::Get("ARKEYAN_LAUNCHER_LOG_DIR");
        return chosen != nullptr ? datadir::FromText(chosen) : datadir::Logs();
    }
}

void consoleinput::SetMenuHost(const MenuHost& host) { g_host = host; }

void consoleinput::StartGameMenu(const RuntimeSettings& settings, SDL_Window* window)
{
    g_window = window;
    g_windowLast = settings.windowLast;
    const ::game::Adapter& game = ::game::Current();
    g_values.volume = settings.volume;
    g_values.showFps = settings.showFps;
    g_values.fullscreen = settings.fullscreen;
    g_values.fpsLimit = gamemenu::CapFrameRate(gamemenu::NormalFrameRate(settings.fpsLimit), game.maxFpsLimit);
    g_values.scale = settings.resolutionScale;
    g_values.anisotropy = settings.anisotropy;
    g_values.vsync = settings.vsync;
    g_values.edgeSmoothing = settings.edgeSmoothing;
    g_values.edgeSmoothingShown = g_host.edgeSmoothing != nullptr;
    g_values.skipIntroMovies = settings.skipIntroMovies;
    g_values.version = g_host.gameVersion;
    g_values.reduceMotion = settings.reduceMotion;
    g_values.language = settings.language.empty() ? "game" : settings.language;
    g_values.voiceLanguage = settings.voiceLanguage.empty() ? "game" : settings.voiceLanguage;
    g_values.cheatsOffered = game.cheats;
    g_values.completeSaveOffered = game.completeSave;
    cheats::Set(settings.cheats & game.cheats);
    g_values.cheats = cheats::Active();
    cheats::SetMultiplier((game.cheats & cheats::Multiplier) != 0 ? settings.cheatMultiplier : 1);
    g_values.cheatMultiplier = cheats::ActiveMultiplier();
    cheats::SetXpLock((game.cheats & cheats::Multiplier) != 0 && settings.cheatXpLock);
    g_values.cheatXpLock = cheats::XpLocked();
    if (settings.nightmareFromStart && game.SetNightmareFromStart != nullptr)
        game.SetNightmareFromStart(true);
    g_values.hudEdge = settings.hudEdge;
    g_values.hudEdgeShown = game.hudEdge;
    g_values.gpuBackend = uint32_t(settings.gpuBackend);
#if defined(_WIN32)
    g_values.gpuBackendShown = true;
#endif
    g_values.gpuExtrasShown = false;
    g_values.fpsAutoFallback = false;
    g_values.debugScreen = settings.debugScreen;
    g_values.sceneWidth = g_host.sceneWidth;
    g_values.sceneHeight = g_host.sceneHeight;
    gamemenu::InitDebugScreen(game.info.name, g_host.gameVersion, window);
    if (g_host.setVolume != nullptr)
        g_host.setVolume(settings.volume);
}

bool ToyboxHasGameMenu() { return true; }

// What the debug screen asks of every host (host/machine_state.cpp).
bool FrameRateFallbackActive() { return false; }
glyphs::Style glyphs::Current() { return MenuStyle(); }
uint32_t GuestThreadsRunning() { return g_host.guestThreads != nullptr ? g_host.guestThreads() : 0; }
bool d3d::TryCountTextures(size_t& count)
{
    if (g_host.textures != nullptr)
        count = g_host.textures();
    return g_host.textures != nullptr;
}

namespace gamemenu
{
    const Values& Current()
    {
        if (const secondscreen::Screen* screen = secondscreen::Started())
        {
            g_values.screensTitle = screen->title;
            g_values.screensFrench = screen->french;
            g_values.screensShortcut = screen->shortcut;
            g_values.screensWindow = secondscreen::WindowOffered();
            g_values.screens = uint32_t(g_values.screensWindow ? secondscreen::Chosen() : secondscreen::Current().view);
        }
        return g_values;
    }

    bool SetVolume(uint32_t percent)
    {
        g_values.volume = std::min(percent, 100u);
        if (g_host.setVolume != nullptr)
            g_host.setVolume(g_values.volume);
        return Save(".audio", "volume", std::to_string(g_values.volume));
    }

    bool SetShowFps(bool on)
    {
        g_values.showFps = on;
        g_countStart = 0;
        return Save(".video", "show_fps", on ? "1" : "0");
    }

    bool SetDebugScreen(uint32_t level)
    {
        g_values.debugScreen = level % debugscreen::LevelCount;
        g_countStart = 0;
        return Save(".video", "debug_screen", std::to_string(g_values.debugScreen));
    }

    bool CycleDebugScreen() { return SetDebugScreen(debugscreen::NextLevel(g_values.debugScreen)); }

    bool SetFullscreen(bool on)
    {
        g_values.fullscreen = on;
        if (g_window != nullptr)
            SDL_SetWindowFullscreen(g_window, on);
        return Save(".video", "fullscreen", on ? "1" : "0");
    }

    void RememberWindowSize()
    {
        if (g_window == nullptr || arkeyanenv::Get("ARKEYAN_WINDOW_SIZE") != nullptr ||
            (SDL_GetWindowFlags(g_window) &
                (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0)
            return;
        windowsize::Size size;
        if (!SDL_GetWindowSize(g_window, &size.width, &size.height) || size.width <= 0 || size.height <= 0 ||
            size == g_windowLast)
            return;
        g_windowLast = size;
        Save(".video", "window_last", windowsize::Format(size));
    }

    bool SetFpsLimit(uint32_t fps)
    {
        g_values.fpsLimit = CapFrameRate(NormalFrameRate(fps), ::game::Current().maxFpsLimit);
        if (g_host.setFrameRate == nullptr)
            return SaveForNextStart("fps_limit", std::to_string(g_values.fpsLimit));
        g_host.setFrameRate(g_values.fpsLimit);
        return Save(".video", "fps_limit", std::to_string(g_values.fpsLimit));
    }

    bool SetScale(uint32_t scale)
    {
        g_values.scale = scale;
        return SaveForNextStart("resolution_scale", scale == 0 ? "auto" : std::to_string(scale));
    }

    bool SetAnisotropy(uint32_t level)
    {
        g_values.anisotropy = level;
        return SaveForNextStart("anisotropy", std::to_string(level));
    }

    bool SetVsync(bool on)
    {
        g_values.vsync = on;
        return SaveForNextStart("vsync", on ? "1" : "0");
    }

    bool SetScreens(uint32_t view)
    {
        secondscreen::Choose(secondscreen::View(view));
        fprintf(stderr, "[gamemenu] screens = %s\n", secondscreen::ViewNames[view]);
        return secondscreen::Save();
    }
    void ChangeScreens() { secondscreen::Change(); }

    bool SetSkipIntroMovies(bool on)
    {
        g_values.skipIntroMovies = on;
        return SaveForNextStart("skip_intro_movies", on ? "1" : "0");
    }

    bool SetGpuBackend(uint32_t backend)
    {
        g_values.gpuBackend = backend;
        return SaveForNextStart("gpu_backend", gpubackend::Name(gpubackend::Backend(backend)));
    }

    bool SetCheat(uint32_t cheat, bool on)
    {
        if ((cheat & g_values.cheatsOffered) == 0)
            return false;
        g_values.cheats = on ? g_values.cheats | cheat : g_values.cheats & ~cheat;
        cheats::Set(g_values.cheats);
        return Save("", "cheats", cheats::Format(g_values.cheats));
    }

    bool SetCheatMultiplier(uint32_t factor)
    {
        if ((cheats::Multiplier & g_values.cheatsOffered) == 0)
            return false;
        g_values.cheatMultiplier = factor;
        cheats::SetMultiplier(factor);
        return Save("", "cheat_multiplier", std::to_string(factor));
    }

    bool SetCheatXpLock(bool on)
    {
        if ((cheats::Multiplier & g_values.cheatsOffered) == 0)
            return false;
        g_values.cheatXpLock = on;
        cheats::SetXpLock(on);
        return Save("", "cheat_xp_lock", on ? "1" : "0");
    }

    bool SetHudEdge(uint32_t percent)
    {
        g_values.hudEdge = std::min(percent, 100u);
        ::SetHudEdge(g_values.hudEdge);
        return Save("", "hud_edge", std::to_string(g_values.hudEdge));
    }

    bool RestartNeeded() { return g_restart; }

    std::string FpsText()
    {
        if (!g_values.showFps || g_values.debugScreen != debugscreen::Off || g_host.framesPresented == nullptr)
            return {};
        const uint64_t now = SDL_GetTicksNS(), frames = g_host.framesPresented();
        if (g_countStart != 0 && now - g_countStart < 500'000'000)
            return g_fpsText;
        if (g_countStart != 0)
        {
            char text[32];
            snprintf(text, sizeof(text), "%.0f FPS", double(frames - g_countFrames) * 1e9 / double(now - g_countStart));
            g_fpsText = text;
        }
        g_countStart = now;
        g_countFrames = frames;
        return g_fpsText;
    }

    namespace
    {
        report::Sources ReportSources()
        {
            report::Sources sources;
            if (const char* name = ::game::Current().info.name)
                sources.game = name;
            sources.gameVersion = g_values.version;
            sources.log = datadir::FromText(LogPath());
            sources.previousLog = datadir::FromText(PreviousLogPath());
            sources.launcherLog = LogFolder() / "arkeyan-game.log";
            sources.settingsFile = datadir::FromText(LauncherConfigPath());
            return sources;
        }
    }

    bool CopyGameLog()
    {
        const std::string text = report::ClipboardLog(ReportSources(), report::CurrentIdentity());
        const bool copied = SDL_SetClipboardText(text.c_str());
        fprintf(stderr, "[report] game log copied: %s (%zu bytes)\n", copied ? "yes" : "no", text.size());
        return copied;
    }

    ReportResult WriteProblemReport()
    {
        const std::string text = report::Build(ReportSources(), report::CurrentIdentity());

        // The Desktop, else the logs folder. ARKEYAN_REPORT_DIR (tests) is used alone, and no file manager opens.
        const char* forced = arkeyanenv::Get("ARKEYAN_REPORT_DIR");
        std::vector<fs::path> folders;
        if (forced != nullptr)
            folders.push_back(datadir::FromText(forced));
        else
        {
            if (const char* desktop = SDL_GetUserFolder(SDL_FOLDER_DESKTOP))
                folders.push_back(datadir::FromText(desktop));
            folders.push_back(LogFolder());
        }
        for (const fs::path& folder : folders)
        {
            std::error_code error;
            fs::create_directories(folder, error);
            const fs::path file = folder / report::FileName(ToyboxGameId());
            std::ofstream stream(file, std::ios::binary);
            stream.write(text.data(), std::streamsize(text.size()));
            stream.close();
            if (!stream)
                continue;
            if (forced == nullptr)
                SDL_OpenURL(("file://" + datadir::Text(folder)).c_str());
            return { .ok = true, .path = datadir::Text(file), .error = {} };
        }
        return { .ok = false, .path = {}, .error = "no folder could be written" };
    }

    bool SetEdgeSmoothing(uint32_t mode)
    {
        g_values.edgeSmoothing = mode;
        g_host.setEdgeSmoothing(mode);
        return Save(".video", "edge_smoothing", edgesmoothing::Name(edgesmoothing::Mode(mode)));
    }

    // The rows this host does not show.
    bool SetPortalSound(bool) { return false; }
    bool SetSpeakers(uint32_t) { return false; }
    bool SetFpsAutoFallback(bool) { return false; }
    bool SetUpscaler(uint32_t) { return false; }
    bool SetFsrQuality(uint32_t) { return false; }
    bool SetFrameGeneration(bool) { return false; }
    FrameGenerationBlock FrameGenerationBlocked() { return FrameGenerationBlock::Device; }
    uint32_t EdgeSmoothingNow()
    {
        return g_host.edgeSmoothing != nullptr ? g_host.edgeSmoothing() : edgesmoothing::Game;
    }
}
