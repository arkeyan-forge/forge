// A Wii U game's program: the title's folders, the translated executable, the window and the console's modules
// (docs/runtime/wiiu/). The host's main thread keeps the window's events; the game runs on threads of its own.
#include "disc/languages.h"
#include "disc/wiiu_title.h"
#include "gpu/frame_stats.h"
#include "gpu/gpu.h"
#include "gpu/metal_shaders.h"
#include "gpu/no_gpu.h"
#include "host/audio.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include "host/display.h"
#include "host/env.h"
#include "host/freeze_watch.h"
#include "host/input.h"
#include "host/launcher.h"
#include "host/log.h"
#include "host/pause.h"
#include "host/portal.h"
#include "host/second_screen.h"
#include "host/settings.h"
#include "host/shader_wait.h"
#include "host/texture_pack.h"
#include "host/window_size.h"
#include "platform/platform.h"
#include "vfs.h"
#include "wiiu/coreinit/coreinit.h"
#include "wiiu/guest.h"
#include "wiiu/gx2/gx2.h"
#include "wiiu/input/input.h"
#include "wiiu/loader/glue.h"
#include "wiiu/system/system.h"
#include "write_watch.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <thread>

namespace
{
    std::atomic<int64_t> g_exitCode{ -1 }; // set by the guest's exit; the main thread ends the process
    std::atomic<bool> g_closing{ false };  // the player closed the window
    std::thread::id g_mainThread;

    void OnFault(const char* description, const void* address)
    {
        // The game frees what its other threads still use as it ends: no crash for the player, who asked for the end. The
        // thread stops here and the main one ends the process, once no save is being written.
        if (g_closing && std::this_thread::get_id() != g_mainThread)
        {
            fprintf(stderr, "[wiiu] a thread stopped while the game closes (%s)\n", description);
            for (;;)
                std::this_thread::sleep_for(std::chrono::hours(1));
        }
        const auto* at = static_cast<const uint8_t*>(address);
        if (g_memory.base != nullptr && at >= g_memory.base && at < g_memory.base + 0x100000000ull)
            fprintf(stderr, "\n[wiiu] Fault (%s) at guest address 0x%08X\n", description, uint32_t(at - g_memory.base));
        else
            fprintf(stderr, "\n[wiiu] Fault (%s) at host address %p\n", description, address);
        wiiu::coreinit::PrintCurrentThread("crash");
    }

    // The title's folders: the command line's (the base game's, then its update's), else the launcher's settings.
    bool TitleFolders(const LauncherConfig& config, const std::vector<std::string>& arguments,
        std::filesystem::path& base, std::filesystem::path& update)
    {
        if (!arguments.empty())
        {
            base = datadir::FromText(arguments[0]);
            if (arguments.size() > 1)
                update = datadir::FromText(arguments[1]);
            return arguments.size() <= 2;
        }
        const auto section = config.find(ARKEYAN_GAME_ID);
        if (section == config.end())
            return false;
        auto value = [&section](const char* key) {
            const auto found = section->second.find(key);
            return found != section->second.end() ? datadir::FromText(found->second) : std::filesystem::path();
        };
        base = value("iso");
        update = value("update");
        return !base.empty();
    }

    // The executable's name, the first word of code/cos.xml's <argstr>.
    std::string ExecutableName(const disc::WiiUTitle& title)
    {
        std::string text;
        title.Read("code/cos.xml", text);
        const size_t tag = text.find("<argstr"), start = text.find('>', tag);
        if (tag == std::string::npos || start == std::string::npos)
            return {};
        return text.substr(start + 1, text.find_first_of(" <", start + 1) - start - 1);
    }

    bool LoadGame(const disc::WiiUTitle& title, uint32_t& entry, std::string& error)
    {
        const std::string name = ExecutableName(title);
        std::string bytes;
        if (name.empty() || !title.Read("code/" + name, bytes) || bytes.empty())
        {
            error = "no executable in the game's code folder";
            return false;
        }
        return wiiu::loader::LoadExecutable({ bytes.begin(), bytes.end() }, entry, error);
    }

    void Refuse(const std::string& message)
    {
        LogError("wiiu", "%s", message.c_str());
        const char* driver = arkeyanenv::Get("SDL_VIDEO_DRIVER");
        if (driver == nullptr || std::string_view(driver) != "offscreen")
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, ARKEYAN_WINDOW_TITLE, message.c_str(), nullptr);
    }

    [[noreturn]] void Quit(int code, logtext::Reason reason)
    {
        // A save that another of the game's threads is writing, 5 s at most.
        for (int i = 0; i < 500 && wiiu::system::WritingSaves(); i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        wiiu::input::Stop();
        wiiu::system::Shutdown();
        texpack::Flush();
        texpack::LogUse("at exit");
        // The guest's threads still run: destroying the statics under them would crash.
        LogEnd(reason, code);
        PlatformExitProcess(code);
    }
} // namespace

void wiiu::StopGame(int code)
{
    fprintf(stderr, "[wiiu] the game ends with code %d\n", code);
    coreinit::PrintCurrentThread("[wiiu] exit");
    int64_t running = -1;
    g_exitCode.compare_exchange_strong(running, uint32_t(code));
    for (;;) // the guest's thread waits here for the process to end
        std::this_thread::sleep_for(std::chrono::hours(1));
}

// The timebase, on the clock OSGetTime reads.
extern "C" uint64_t ppc_mftb() { return wiiu::Now(); }
extern "C" void ppc_spin_hint() { std::this_thread::yield(); }

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--portal-probe")
        return PortalProbeMain();
    if (argc == 2 && std::string_view(argv[1]) == "--prepare-shaders") // before any of the player's files is touched
        return gpu::PrepareShaders();
    datadir::MigrateOnce();
    const LauncherConfig config = LoadLauncherConfig(LauncherConfigPath());
    RuntimeSettings settings;
    std::vector<std::string> warnings;
    std::string error;
    if (!ParseSettings(
            config, ARKEYAN_GAME_ID, [](const char* name) { return arkeyanenv::Get(name); }, argc, argv, settings,
            warnings, error))
    {
        fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    LogInit();
    LogHeader(settings, { ARKEYAN_WINDOW_TITLE, "", "Wii U" });
    for (const std::string& warning : warnings)
        fprintf(stderr, "[settings] %s\n", warning.c_str());
    PlatformInit();
    g_mainThread = std::this_thread::get_id();
    PlatformInstallFaultHandler(OnFault, LogCrashed);

    std::filesystem::path baseFolder, updateFolder;
    if (!TitleFolders(config, settings.arguments, baseFolder, updateFolder))
    {
        Refuse("The game's files are missing: start it from Arkeyan Launcher, or give <game folder or .wua> [<its "
               "update's>].");
        return 2;
    }
    disc::WiiUTitle title;
    if (const disc::WiiUProblem problem = title.Open(baseFolder, updateFolder); problem != disc::WiiUProblem::None)
    {
        Refuse(disc::WiiUProblemText(problem));
        return 1;
    }
    fprintf(stderr, "[wiiu] title %016llX, version %u%s\n", (unsigned long long)title.TitleId(), title.Version(),
        title.HasUpdate() ? " (updated)" : "");
    LogGameFile("", baseFolder);
    g_memory.Reserve();
    uint32_t entry = 0;
    // The saves after the game: the update's start as a copy of the base's, which a refused start must not make.
    if (!LoadGame(title, entry, error) || !wiiu::system::Init(title, savebackup::Root(ARKEYAN_GAME_ID), error))
    {
        Refuse(error);
        return 1;
    }
    // No voice chosen: the text's.
    disc::LayLanguages(g_disc, disc::LanguagesFolder(ARKEYAN_GAME_ID), settings.language,
        settings.voiceLanguage.empty() ? settings.language : settings.voiceLanguage);
    writewatch::Init(g_memory.base, 0x100000000ull);

    const char* language = arkeyanenv::Get("ARKEYAN_LANGUAGE");
    if (const auto section = config.find(ARKEYAN_GAME_ID); language == nullptr && section != config.end())
        if (const auto found = section->second.find("language"); found != section->second.end())
            language = found->second.c_str();
    wiiu::system::SetLanguage(language != nullptr ? language : "");

    if (!SDL_Init(SDL_INIT_AUDIO))
        fprintf(stderr, "[audio] %s\n", SDL_GetError());
    HostAudioInit(settings.speakers, PortalGameHasSpeaker() ? settings.portalSoundDevice : std::string());
    gpu::g_settings = { .resolutionScale = settings.resolutionScale,
        .anisotropy = settings.anisotropy,
        .vsync = settings.vsync,
        .fpsLimit = settings.fpsLimit,
        .fill = settings.aspectFill,
        .edgeSmoothing = settings.edgeSmoothing,
        .backend = settings.gpuBackend };
    const windowsize::Size size = windowsize::Choose(settings.windowSize, settings.windowLast, {});
    SDL_Window* window = CreateDisplayWindow(ARKEYAN_WINDOW_TITLE, size.width, size.height, settings.fullscreen);
    if (!DisplayGpuReady())
    {
        nogpu::Report(ARKEYAN_WINDOW_TITLE, window);
        wiiu::system::Shutdown();
        return 1;
    }
    shaderwait::Wait(settings.language.starts_with("fr"));
    wiiu::input::SetMenuHost({ "WiiU-" ARKEYAN_GAME_VERSION, gpu::FramesPresented, HostAudioSetVolume,
        wiiu::gx2::SetFrameRate, [](uint32_t mode) { gpu::g_settings.edgeSmoothing = mode; }, wiiu::gx2::EdgeSmoothing,
        wiiu::coreinit::RunningThreads, wiiu::gx2::HostTextures });
    wiiu::input::Start(window);
    wiiu::gx2::SetFrameRate(settings.fpsLimit);
    texpack::ConfigureForGame(ARKEYAN_GAME_ID, settings.textureDump, settings.texturePacks, settings.hdTextures);

    wiiu::coreinit::Init();
    wiiu::coreinit::StartMain(entry, { ExecutableName(title) });

    // ARKEYAN_WIIU_THREADS=<seconds>: the guest's threads and what they wait on, every so often (a stall's report).
    const char* report = arkeyanenv::Get("ARKEYAN_WIIU_THREADS");
    const auto reportEvery = std::chrono::milliseconds(report != nullptr ? int(std::atof(report) * 1000) : 0);
    auto reported = std::chrono::steady_clock::now();
    gpu::framestats::RegisterThread(gpu::framestats::Thread::Main, PlatformThreadCpuClock());
    // A closed window: the game is told, and ends by itself; the ones that do not are stopped, never during a save.
    std::chrono::steady_clock::time_point closed{};
    while (g_exitCode < 0)
    {
        bool close = PressFileQuit() || wiiu::system::Exiting();
        for (SDL_Event event; SDL_PollEvent(&event);)
        {
            HostAudioCheckOutput(&event);
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && !secondscreen::IsFor(event)))
                close = true;
            else
                wiiu::input::OnEvent(event);
        }
        HostAudioCheckOutput(nullptr);
        if (gpu::Lost())
        {
            nogpu::ReportLost(ARKEYAN_WINDOW_TITLE, window);
            Quit(1, logtext::Reason::Error);
        }
        wiiu::input::Pump();
        secondscreen::Update();
        int width = 0, height = 0;
        if (SDL_GetWindowSizeInPixels(window, &width, &height) &&
            (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) == 0)
            wiiu::gx2::WindowSize(uint32_t(width), uint32_t(height), settings.aspectAuto, SDL_GetTicks());
        // The game's own thread presents its frames; before the first one and while the host pauses it, this one does.
        if (hostpause::Paused() && IsGameRendering())
            PresentPausedGameFrame();
        else
            PresentDisplayFrame();
        WatchFreeze(window, hostpause::Paused(), wiiu::coreinit::PrintThreads);
        const auto now = std::chrono::steady_clock::now();
        if (close && closed == std::chrono::steady_clock::time_point{})
        {
            closed = now;
            g_closing = true;
            wiiu::system::RequestExit();
        }
        if (closed != std::chrono::steady_clock::time_point{} && now - closed > std::chrono::seconds(3))
            Quit(0, logtext::Reason::Player);
        if (reportEvery.count() > 0 && now - reported >= reportEvery)
        {
            reported = now;
            wiiu::coreinit::PrintThreads("report");
        }
    }
    // Asked to end, a game may still end with an error's code.
    const bool asked = closed != std::chrono::steady_clock::time_point{};
    Quit(asked || wiiu::system::Exiting() ? 0 : int(g_exitCode),
        asked ? logtext::Reason::Player : logtext::Reason::Game);
}
