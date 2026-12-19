// Starts an Android game's native activity as the system does (android.app.NativeActivity):
//   <program> <image.bin> <OBB file> <assets folder> <data folder> [seconds]
// The data folder stands for the device's storage. With `seconds`, stops after that time.
#include "arm_recomp_shared.h"
#include "files.h"
#include "android_game.h"
#include "guest.h"
#include "guest_stdio.h"
#include "jni.h"
#include "ndk.h"
#include "platform/platform.h"
#include "window.h"
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string_view>
#include <thread>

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
        fprintf(stderr, "[android] %s at %s%llX, thread %u (%s); last call from before %08X, r0 %08X r1 %08X sp %08X\n",
            description, guest < 0x100000000ull ? "guest " : "",
            static_cast<unsigned long long>(guest < 0x100000000ull ? guest : uint64_t(address)), Current().id,
            Current().name.c_str(), ctx.r[14], ctx.r[0], ctx.r[1], ctx.r[13]);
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
        while (!Finished() && !g_closing)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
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
        fflush(nullptr);
        std::_Exit(0);
    }
}

int main(int argc, char** argv)
{
    if (argc < 5)
    {
        fprintf(stderr, "usage: %s <image.bin> <OBB file> <assets folder> <data folder> [seconds]\n", argv[0]);
        return 2;
    }
    const fs::path obb = argv[2];
    PlatformInit();
    SetAssets(argv[3]);
    SetRoot(argv[4]);
    MapFile(std::string("/sdcard/Android/obb/") + game::Package + "/" + obb.filename().string(), obb);
    // The processor the game's libraries ask about: no NEON, so that they keep to the plain floating-point code.
    fs::create_directories(HostPath("/proc"));
    std::ofstream(HostPath("/proc/cpuinfo"), std::ios::binary)
        << "Processor\t: ARMv7 Processor rev 0 (v7l)\nFeatures\t: swp half thumb fastmult vfp edsp vfpv3 vfpv3d16\n"
           "CPU implementer\t: 0x41\nCPU architecture: 7\nCPU variant\t: 0x1\nCPU part\t: 0xc08\nCPU revision\t: 0\n";
    StartProcess(argv[1]);
    PlatformInstallFaultHandler(OnFault);
    OpenWindow(game::Title, 1280, 720);
    // Never returns: the process ends with the activity.
    PlatformStartThread(64 << 20, RunActivity);
    const uint64_t seconds = argc > 5 ? strtoull(argv[5], nullptr, 10) : 0;
    const auto start = std::chrono::steady_clock::now();
    while (PumpWindow())
    {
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
    fflush(nullptr);
    std::_Exit(1);
}
