// A 3DS game's program: the player's file, the translated code, the window and the console's services
// (docs/runtime/3ds/README.md). The host's main thread keeps the window's events and the pads; the game runs on threads
// of its own, the screens on another (display.h). ARKEYAN_3DS_SECONDS ends a run after that many seconds.
#include "display.h"
#include "disc/ctr.h"
#include "gpu/frame_stats.h"
#include "gpu/gpu.h"
#include "gpu/no_gpu.h"
#include "host.h"
#include "host/audio.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include "host/console_input.h"
#include "host/display.h"
#include "host/env.h"
#include "host/input.h"
#include "host/launcher.h"
#include "host/log.h"
#include "host/machine_state.h"
#include "host/portal_backend.h"
#include "host/settings.h"
#include "host/texture_pack.h"
#include "host/window_size.h"
#include "kernel.h"
#include "platform/platform.h"
#include "portal_prompt.h"
#include "services.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

ArmFunc** g_armFuncTable;
uint32_t g_armCodeBase, g_armCodeSize;

namespace
{
    constexpr uint64_t AddressSpace = 0x100000000ull;
    uint8_t* g_base;
    ctr::Host g_host;
    ctr::Kernel* g_kernel;
    std::vector<ArmFunc*> g_table;
    std::atomic<int> g_exitCode{ -1 }; // set by the program's own end; the main thread ends the process

    void OnFault(const char* description, const void* address)
    {
        const auto* at = static_cast<const uint8_t*>(address);
        const ctr::Thread* thread = ctr::Kernel::Current();
        fprintf(stderr, "\n[3ds] Fault (%s) at %s 0x%llX, thread %u\n", description,
            g_base != nullptr && at >= g_base && at < g_base + AddressSpace ? "guest address" : "host address",
            static_cast<unsigned long long>(g_base != nullptr && at >= g_base && at < g_base + AddressSpace
                                                ? uint64_t(at - g_base)
                                                : reinterpret_cast<uintptr_t>(at)),
            thread != nullptr ? thread->id : 0);
    }

    // The game stops: its thread waits here for the process to end.
    [[noreturn]] void StopGame(int code, const std::string& why)
    {
        if (code == 0)
            fprintf(stderr, "[3ds] %s\n", why.c_str());
        else
            LogError("3ds", "%s", why.c_str());
        int running = -1;
        g_exitCode.compare_exchange_strong(running, code);
        for (;;)
            std::this_thread::sleep_for(std::chrono::hours(1));
    }

    void Refuse(const std::string& message)
    {
        LogError("3ds", "%s", message.c_str());
        const char* driver = arkeyanenv::Get("SDL_VIDEO_DRIVER");
        if (driver == nullptr || std::string_view(driver) != "offscreen")
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, ARKEYAN_WINDOW_TITLE, message.c_str(), nullptr);
    }

    [[noreturn]] void Quit(int code, bool closed)
    {
        // A save that one of the game's threads is writing, 5 s at most.
        for (int i = 0; i < 500 && g_host.writingSaves > 0; i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        consoleinput::Stop();
        texpack::Flush();
        texpack::LogUse("at exit");
        savebackup::SetGameRunning(false, savebackup::Root(ARKEYAN_GAME_ID));
        // The game's threads still run: destroying the statics under them would crash.
        LogEnd(closed ? logtext::Reason::Player : logtext::Reason::Game, code);
        std::_Exit(code);
    }

    // launcher.ini's line of this game, empty when there is none.
    std::string Setting(const LauncherConfig& config, const char* suffix, const char* key)
    {
        const auto section = config.find(std::string(ARKEYAN_GAME_ID) + suffix);
        if (section == config.end())
            return {};
        const auto found = section->second.find(key);
        return found != section->second.end() ? found->second : std::string();
    }

    uint32_t ConsoleLanguage(std::string_view code)
    {
        static constexpr std::string_view Codes[] = { "ja", "en", "fr", "de", "it", "es", "zh", "ko", "nl", "pt", "ru",
            "tw" };
        const auto* found = std::find(std::begin(Codes), std::end(Codes), code.substr(0, 2)); // "es-419", "pt-BR"
        return found != std::end(Codes) ? uint32_t(found - std::begin(Codes)) : 1;
    }

    ctr::display::Options DisplayOptions(const LauncherConfig& config, const RuntimeSettings& settings)
    {
        ctr::display::Options options;
        options.wide = settings.aspectAuto;
        ctr::screens::SetCorner(options.screens, Setting(config, ".video", "inset_corner"));
        if (const int size = atoi(Setting(config, ".video", "inset_size").c_str()); size > 0)
            options.screens.size = uint32_t(size);
        const std::string view = Setting(config, ".video", "screens");
        for (size_t i = 0; i < std::size(ctr::screens::ViewNames); i++)
            if (view == ctr::screens::ViewNames[i])
                options.screens.view = ctr::screens::View(i);
        return options;
    }

    // The view the player left the game with, for the next time.
    void KeepView(ctr::screens::View started)
    {
        const ctr::screens::View now = ctr::display::CurrentView();
        if (now == started)
            return;
        const std::string path = LauncherConfigPath();
        LauncherConfig config = LoadLauncherConfig(path);
        config[ARKEYAN_GAME_ID ".video"]["screens"] = ctr::screens::ViewNames[uint32_t(now)];
        SaveLauncherConfig(path, config);
    }
}

extern "C" void ArmSystemCall(ArmContext& ctx, uint32_t number) { g_kernel->Call(ctx, number); }

extern "C" void ArmBadCall(ArmContext& __restrict ctx, uint8_t*)
{
    char text[96];
    snprintf(text, sizeof(text), "a call to %08X, where there is no function (from before %08X)", ctx.r[15], ctx.r[14]);
    StopGame(3, text);
}

extern "C" void ArmTrap(ArmContext& ctx, uint32_t address)
{
    char text[96];
    snprintf(text, sizeof(text), "the program stopped itself at %08X (r0 %08X, sp %08X)", address, ctx.r[0], ctx.r[13]);
    StopGame(3, text);
}

portalprompt::Prompt ctr::ReadPortalPrompt()
{
    return g_host.portalAsked ? portalprompt::Prompt{ portalprompt::Kind::Player, 1 } : portalprompt::Prompt{};
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--prepare-shaders") // these games' own are in the program, compiled
        return 0;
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
    LogHeader(settings, { ARKEYAN_WINDOW_TITLE, "", "Nintendo 3DS" });
    for (const std::string& warning : warnings)
        fprintf(stderr, "[settings] %s\n", warning.c_str());
    PlatformInit();
    PlatformInstallFaultHandler(OnFault, LogCrashed);
    PlatformNameGuestCode(GuestFunctionBefore<g_armFunctions>);

    const std::string file = settings.arguments.empty() ? Setting(config, "", "iso") : settings.arguments[0];
    if (file.empty())
    {
        Refuse("The game's file is missing: start it from Arkeyan Launcher, or give a decrypted .3ds, .cci, .cia or "
               ".cxi.");
        return 2;
    }
    static disc::CtrTitle title;
    std::vector<uint8_t> code;
    if (!title.Open(file.c_str(), error) || !title.Code(code, error))
    {
        Refuse("The game's file: " + error);
        return 1;
    }
    const disc::CtrTitle::Program& program = title.Info();
    if (program.text.address != g_armLayout.imageBase || program.text.size != g_armLayout.codeSize ||
        code.size() > g_armLayout.imageSize)
    {
        Refuse("This file is not the one the game was installed from (" + title.ProductCode() + ").");
        return 1;
    }
    fprintf(stderr, "[3ds] %s, title %016llX\n", title.ProductCode().c_str(),
        static_cast<unsigned long long>(title.ProgramId()));
    LogGameFile("", datadir::FromText(file));

    g_base = PlatformReserveMemory(AddressSpace);
    if (g_base == nullptr)
    {
        Refuse("Not enough memory for the game.");
        return 1;
    }
    // Decompressed, .code is the segments as they lie in memory; BSS after them is already zero.
    memcpy(g_base + g_armLayout.imageBase, code.data(), code.size());
    PlatformProtectNoAccess(g_base, 0x10000);
    g_armCodeBase = g_armLayout.codeBase;
    g_armCodeSize = g_armLayout.codeSize;
    g_table.assign(g_armCodeSize / 2, ArmBadCall);
    for (const ArmFuncMapping* f = g_armFunctions; f->host != nullptr; f++)
        g_table[((f->guest & ~1u) - g_armCodeBase) / 2] = f->host;
    g_armFuncTable = g_table.data();

    const std::filesystem::path saves = savebackup::Root(ARKEYAN_GAME_ID);
    static savebackup::SavesLock savesLock; // held to the end, as the Xbox host's (runtime/main.cpp)
    if (savebackup::GameRunning(saves) || !savesLock.Acquire(saves))
    {
        Refuse("The game is already running, or its saves are being restored.");
        return 1;
    }
    savebackup::SetGameRunning(true, saves);
    // Apart from the host's own files there, and each region's from the others'.
    char id[17];
    snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(title.ProgramId()));
    if (!g_host.save.Load(saves, saves / id))
    {
        savebackup::SetGameRunning(false, saves);
        Refuse(
            "The saved game could not be read. Another program may be using it: close it, then start the game again.");
        return 1;
    }

    texpack::ConfigureForGame(ARKEYAN_GAME_ID, settings.textureDump, settings.texturePacks, settings.hdTextures);
    if (!SDL_Init(SDL_INIT_AUDIO))
        fprintf(stderr, "[audio] %s\n", SDL_GetError());
    HostAudioInit(settings.speakers);
    gpu::g_settings = { .resolutionScale = settings.resolutionScale,
        .anisotropy = settings.anisotropy,
        .vsync = settings.vsync,
        .fpsLimit = 60,
        .backend = settings.gpuBackend };
    const windowsize::Size size = windowsize::Choose(settings.windowSize, settings.windowLast, {});
    SDL_Window* window = CreateDisplayWindow(ARKEYAN_WINDOW_TITLE, size.width, size.height, settings.fullscreen);
    if (!DisplayGpuReady())
    {
        nogpu::Report(ARKEYAN_WINDOW_TITLE, window);
        return 1;
    }

    const char* language = arkeyanenv::Get("ARKEYAN_LANGUAGE");
    g_host.language = ConsoleLanguage(language != nullptr ? language : Setting(config, "", "language"));
    g_host.title = &title;
    ctr::UseKernelRelease(program.kernelRelease);
    static ctr::Kernel kernel(g_base);
    static ctr::Services services(kernel, g_host);
    static ctr::PicaEngines engines(g_base);
    g_kernel = &kernel;
    g_host.gpu = &engines;
    kernel.makeService = [](const std::string& name) { return services.Get(name); };
    kernel.onExit = [](const std::string& why) { StopGame(3, why); };

    consoleinput::SetMenuHost({ .gameVersion = "3DS-" ARKEYAN_GAME_VERSION,
        .framesPresented = ctr::display::FramesSwapped,
        .setVolume = HostAudioSetVolume,
        .guestThreads = [] { return g_kernel->Threads(); },
        .textures = [] { return engines.renderer.Textures(); },
        .sceneWidth = 1200,
        .sceneHeight = 720 });
    consoleinput::Start(window, { .players = "the keyboard, the mouse and the first gamepad are the console's buttons",
                                    .createUsbPortal = CreateUsbPortal,
                                    .portal = [](PortalBackend* portal) { g_host.portal = portal; },
                                    .touch = ctr::display::Touch });
    const ctr::display::Options options = DisplayOptions(config, settings);
    ctr::display::Start(g_host, engines, window, options);
    PlatformStartThread(16u << 20, [] {
        gpu::framestats::RegisterThread(gpu::framestats::Thread::Game, PlatformThreadCpuClock());
        kernel.RunMain(ctr::CodeBase);
        StopGame(3, "the main thread returned");
    });

    const char* seconds = arkeyanenv::Get("ARKEYAN_3DS_SECONDS");
    const auto end = seconds != nullptr ? std::chrono::steady_clock::now() + std::chrono::seconds(atoi(seconds))
                                        : std::chrono::steady_clock::time_point::max();
    gpu::framestats::RegisterThread(gpu::framestats::Thread::Main, PlatformThreadCpuClock());
    bool close = false;
    while (g_exitCode < 0 && !close && std::chrono::steady_clock::now() < end)
    {
        ctr::display::WaitForInputs();
        close = PressFileQuit();
        for (SDL_Event event; SDL_PollEvent(&event);)
        {
            HostAudioCheckOutput(&event);
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                close = true;
            else
                consoleinput::OnEvent(event);
        }
        HostAudioCheckOutput(nullptr);
        consoleinput::Pump();
        ctr::display::UpdateInputs();
    }
    KeepView(options.screens.view);
    Quit(std::max(int(g_exitCode), 0), close && g_exitCode < 0);
}

GuestMemoryUse ReadGuestMemoryUse() { return { g_kernel->LinearUsed(), ctr::LinearSize }; }
// The screens' thread shows the last pictures itself while the host pauses the game (display.cpp).
void PresentPausedGameFrame() {}
