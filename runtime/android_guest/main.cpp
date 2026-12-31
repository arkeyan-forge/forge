// Starts an Android game's native activity as the system does (android.app.NativeActivity):
//   <program> [<image.bin> <OBB file> <assets folder> <data folder> [seconds]]
// Without arguments, the installed game (launch.h). With `seconds`, stops after that time.
#include "arm_context.h"
#include <mutex>
#include <set>
#include "files.h"
#include "android_game.h"
#include "guest.h"
#include "mono_aot.h"
#include "guest_stdio.h"
#include "jni.h"
#include "launch.h"
#include "ndk.h"
#include "opensl.h"
#include "portal.h"
#include "platform/platform.h"
#include "host/collection/datadir.h"
#include "host/env.h"
#include "host/launcher.h"
#include "host/log.h"
#include "host/collection/catalogue.h"
#include "host/local_portal.h"
#include "host/portal_backend.h"
#include "host/settings.h"
#include "host/toybox.h"
#include "portal_controller.h"
#include "host/collection/progress.h"
#include "host/collection/save_backup.h"
#include "window.h"
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#ifdef __ANDROID__
#include "host/android_device.h"
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_main.h> // main becomes the SDL_main the game's activity calls
#endif

namespace fs = std::filesystem;
using namespace android;

namespace
{
    // ANativeActivity and ANativeActivityCallbacks (android/native_activity.h), in 32-bit words.
    enum ActivityField
    {
        Callbacks,
        Machine,
        Environment,
        Object,
        InternalPath,
        ExternalPath,
        SdkVersion,
        Instance,
        AssetManager,
        ObbPath,
        ActivityFields,
    };
    enum Callback
    {
        OnStart,
        OnResume,
        OnSaveInstanceState,
        OnPause,
        OnStop,
        OnDestroy,
        OnWindowFocusChanged,
        OnNativeWindowCreated,
        OnNativeWindowResized,
        OnNativeWindowRedrawNeeded,
        OnNativeWindowDestroyed,
        OnInputQueueCreated,
        OnInputQueueDestroyed,
        OnContentRectChanged,
        OnConfigurationChanged,
        OnLowMemory,
        CallbackCount,
    };

    uint32_t Exported(std::string_view name)
    {
        for (const ArmExport* e = g_armExports; e->name != nullptr; e++)
            if (name == e->name)
                return e->guest;
        return 0;
    }

    std::atomic<bool> g_closing; // the player closed the window

    void OnFault(const char* description, const void* address)
    {
        const ArmContext& ctx = Current().ctx;
        const uint64_t guest = uint64_t(static_cast<const uint8_t*>(address) - g_base);
        fprintf(stderr,
            "[android] Fault (%s) at %s%llX, thread %u (%s); last call from before %08X, r0 %08X r1 %08X sp %08X\n",
            description, guest < 0x100000000ull ? "guest " : "",
            static_cast<unsigned long long>(guest < 0x100000000ull ? guest : uint64_t(address)), Current().id,
            Current().name.c_str(), ctx.r[14], ctx.r[0], ctx.r[1], ctx.r[13]);
        LogThreads(); // where each thread was: the log of a crash shows the calls that led there
    }

    fs::path g_saves; // LaunchPaths::saves

    [[noreturn]] void Stop(int code)
    {
        PortalShutdown();
        if (!g_saves.empty())
            savebackup::SetGameRunning(false, g_saves);
        progress::EndSession();
        LogEnd(code != 0 ? logtext::Reason::Error : g_closing ? logtext::Reason::Player : logtext::Reason::Game, code);
        PlatformExitProcess(code);
    }

    void RunActivity()
    {
        Current().name = "java";
        for (const ArmImport* import = g_armImports; import->name != nullptr; import++)
            if (import->data)
                FillLibraryData(import->name, import->guest);
        Log("initializers");
        RunInitializers();

        const std::string storage = std::string("/data/data/") + game::Package;
        const std::string shared = "/sdcard/Android";
        std::error_code error;
        for (const std::string& folder :
            { storage + "/files", shared + "/data/" + game::Package + "/files", shared + "/obb/" + game::Package })
            fs::create_directories(HostPath(folder.c_str()), error);

        const uint32_t activityObject = jni::NewObject(game::ActivityClass);
        // Java's System.loadLibrary starts a library once: its JNI_OnLoad gets the virtual machine.
        jni::Answer("java/lang/System.loadLibrary(Ljava/lang/String;)V", [](uint32_t, VarArgs& arguments) -> uint64_t {
            static std::mutex mutex;
            static std::set<std::string> loaded;
            const std::string file = "lib" + jni::StringOf(arguments.Word()) + ".so";
            if (std::lock_guard lock(mutex); !loaded.insert(file).second)
                return 0;
            if (const uint32_t onLoad = Export(file.c_str(), "JNI_OnLoad"); onLoad != 0)
                Call(onLoad, { jni::VirtualMachine(), 0 });
            else
                Log("System.loadLibrary(%s): no such library", file.c_str());
            return 0;
        });
        game::Prepare();
        if (const uint32_t onLoad = Exported("JNI_OnLoad"); onLoad != 0)
            Call(onLoad, { jni::VirtualMachine(), 0 });

        const uint32_t activity = AllocateZeroed(ActivityFields * 4);
        uint32_t* fields = Host<uint32_t>(activity);
        fields[Callbacks] = AllocateZeroed(CallbackCount * 4);
        fields[Machine] = jni::VirtualMachine();
        fields[Environment] = jni::Environment();
        fields[Object] = activityObject;
        fields[InternalPath] = CopyString(storage + "/files");
        fields[ExternalPath] = CopyString(shared + "/data/" + game::Package + "/files");
        fields[SdkVersion] = 19;
        fields[AssetManager] = AllocateZeroed(4);
        fields[ObbPath] = CopyString(shared + "/obb/" + game::Package);
        Log("ANativeActivity_onCreate");
        Call(Exported("ANativeActivity_onCreate"), { activity, 0, 0 });

        const uint32_t* callbacks = Host<uint32_t>(fields[Callbacks]);
        auto notify = [&](Callback callback, uint32_t argument = 0) {
            if (callbacks[callback] != 0)
                Call(callbacks[callback], { activity, argument });
        };
        notify(OnStart);
        notify(OnResume);
        notify(OnInputQueueCreated, AllocateZeroed(4));
        notify(OnNativeWindowCreated, AllocateZeroed(4));
        notify(OnWindowFocusChanged, 1);
        Log("the activity is started");
        game::Started();
        {
            Blocking blocking;
            while (!Finished() && !g_closing)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!Finished())
        {
            // What a phone sends when the player leaves; the game saves then. Each waits for the game's main thread, and
            // OnSaveInstanceState until it is done with the pause.
            Log("stopped after %llu frames", static_cast<unsigned long long>(FrameCount()));
            notify(OnPause);
            notify(OnSaveInstanceState, AllocateZeroed(4));
            notify(OnStop);
            Log("the activity is stopped");
        }
        Stop(0);
    }

    // Where the launcher installed the game: beside the program on a computer; on Android the APK's library folder holds
    // only the program, and the launcher's games folder holds the rest.
    fs::path GameFolder()
    {
#ifdef __ANDROID__
        return datadir::GameFiles(game::Id);
#else
        return datadir::ProgramFolder();
#endif
    }
}

// The Toy Box's texts are the game's language.
static std::string g_textLanguage;
std::string_view TextLanguage() { return g_textLanguage; }

// The Toy Box's keys and pad shortcuts every game shares ([input]), as the Wii host reads them.
static const RuntimeSettings& ToyboxSettings(const LauncherConfig& config, char* program)
{
    static RuntimeSettings settings;
    std::vector<std::string> warnings;
    std::string error;
    char* arguments[] = { program, nullptr };
    if (!ParseSettings(
            config, game::Id, [](const char* name) { return arkeyanenv::Get(name); }, 1, arguments, settings, warnings,
            error))
        warnings.push_back(error);
    for (const std::string& warning : warnings)
        Log("settings: %s", warning.c_str());
    settings.padMap = {};
    return settings;
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--prepare-shaders") // these games' own are in the program, compiled
        return 0;
#ifdef __ANDROID__
    androiddevice::UseAppStorage();
    // The phone games are played sideways, whichever way the device is turned.
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    const LauncherConfig config = LoadLauncherConfig(LauncherConfigPath());
    if (!monoaot::Asked()) // the kit, which reads what the program prints
    {
        LogInit();
        LogHeader(ToyboxSettings(config, argv[0]), { game::Title, ARKEYAN_GAME_VERSION, "Android" });
    }
    LaunchPaths paths;
    std::string error;
    if (const int code = ResolveLaunchPaths(argc, argv, game::Id, GameFolder(), paths, error); code != 0)
    {
        LogError("android", "%s", error.c_str());
        return code;
    }
    // One copy of the game at a time, its marker taken at once: two copies would write the same saves, and the launcher
    // refuses to restore or delete the saves while it is held.
    static savebackup::SavesLock savesLock; // held to the end
    if (!paths.saves.empty())
    {
        if (savebackup::GameRunning(paths.saves) || !savesLock.Acquire(paths.saves))
        {
            fprintf(stderr, "%s is already running. Close it before starting it again.\n", game::Title);
            return 1;
        }
        savebackup::SetGameRunning(true, paths.saves);
        g_saves = paths.saves;
    }
    PlatformInit();
    SetAssets(paths.assets);
    SetRoot(paths.storage);
    MapFile(std::string("/sdcard/Android/obb/") + game::Package + "/" + paths.obb.filename().string(), paths.obb);
    // A Unity game reads its data in the package itself, kept beside the assets.
    MapFile(std::string("/data/app/") + game::Package + "-1.apk", paths.assets.parent_path() / "game.apk");
    // The processor the game's libraries ask about. Without NEON, FMOD's stereo mixer skips nearly every sample.
    fs::create_directories(HostPath("/proc"));
    std::ofstream(HostPath("/proc/cpuinfo"), std::ios::binary)
        << "Processor\t: ARMv7 Processor rev 0 (v7l)\nFeatures\t: swp half thumb fastmult vfp edsp neon vfpv3\n"
           "CPU implementer\t: 0x41\nCPU architecture: 7\nCPU variant\t: 0x1\nCPU part\t: 0xc08\nCPU revision\t: 0\n";
    // The processors' times, which a garbage collector reads to count them.
    std::ofstream(HostPath("/proc/stat"), std::ios::binary)
        << "cpu  0 0 0 0 0 0 0 0 0 0\ncpu0 0 0 0 0 0 0 0 0 0 0\ncpu1 0 0 0 0 0 0 0 0 0 0\n"
           "cpu2 0 0 0 0 0 0 0 0 0 0\ncpu3 0 0 0 0 0 0 0 0 0 0\n";
    // The process's maps, for a garbage collector: the image's data is where its roots are (code included, which it
    // scans for nothing). Its own heap it takes with mmap.
    fs::create_directories(HostPath("/proc/self"));
    char map[160];
    snprintf(map, sizeof(map), "%08x-%08x rw-p 00000000 00:00 0 /data/app-lib/%s-1/game.so\n", g_armLayout.imageBase,
        (g_armLayout.imageEnd + 0xFFF) & ~0xFFFu, game::Package);
    std::ofstream(HostPath("/proc/self/maps"), std::ios::binary) << map;
    StartProcess(paths.image);
    PlatformInstallFaultHandler(OnFault, LogCrashed);
    PlatformNameGuestCode(GuestFunctionBefore<g_armFunctions>);
    const char* language = arkeyanenv::Get("ARKEYAN_LANGUAGE");
    LogGameFile("", paths.obb);
    const Settings settings = ReadSettings(config, game::Id, language != nullptr ? language : "", game::Languages);
    SetLanguage(settings.language);
    g_textLanguage = settings.language;
    SetFrameRate(settings.frameRate);
    opensl::SetVolume(float(settings.volume) / 100);
    Log("language %s, volume %d, %d FPS", settings.language.c_str(), settings.volume, settings.frameRate);
    if (monoaot::Asked())
    {
        // The kit compiling the C#, with no window, portal or sound: the game's code ends the process.
        PlatformStartThread(64 << 20, RunActivity);
        for (;;)
            std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    // A game the catalogue does not list reads no figures.
    const bool figures = collection::Catalogue::Get().FindGame(game::Id) != nullptr;
    if (figures)
    {
        PortalSetKeepRealCopies(settings.keepRealCopies);
        PortalBackend* const backend = localportal::Start(CreateUsbPortal);
        portal::Attach(backend);
        portalcontroller::Attach(backend); // the library a Unity game imports, offered to any that asks
    }
    const std::string title = std::string(game::Title) + " Android-" ARKEYAN_GAME_VERSION;
#ifdef __ANDROID__
    OpenWindow(title.c_str(), 1280, 720, true); // a phone's game has the whole screen, without the system's bars
#else
    OpenWindow(title.c_str(), 1280, 720, settings.fullscreen);
#endif
    if (figures)
    {
        const RuntimeSettings& toybox = ToyboxSettings(config, argv[0]);
        ToyboxSetKeys(toybox.toyboxKeys, toybox.toyboxTab);
        StartToybox(toybox);
    }
    progress::BeginSession(game::Id); // the launcher's Home offers the game played last (collection/progress.h)
    // Never returns: the process ends with the activity.
    PlatformStartThread(64 << 20, RunActivity);
    const uint64_t seconds = argc > 5 ? strtoull(argv[5], nullptr, 10) : 0;
    const auto start = std::chrono::steady_clock::now();
    while (PumpWindow())
    {
        progress::TickSession();
        if (seconds != 0 && std::chrono::steady_clock::now() - start >= std::chrono::seconds(seconds))
        {
            LogThreads();
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (FrameCount() != 0)
    {
        g_closing = true; // RunActivity ends the process
        for (const auto closing = std::chrono::steady_clock::now();
            std::chrono::steady_clock::now() - closing < std::chrono::seconds(5);)
        {
            PumpWindow();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    Log("the game did not stop by itself");
    Stop(1);
}
