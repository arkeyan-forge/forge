#pragma once

// Android: the device lines of the game log and the folder the data root goes in. The formatting is plain code, tested
// on every system (android_device_test.cpp); the values come from the system's properties (host/log.cpp) and SDL's
// activity (main.cpp).
#include <string>
#include <vector>
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include <cerrno>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace androiddevice
{
    // The system properties the log reports, as read (empty when the system does not set one).
    struct Properties
    {
        std::string manufacturer; // ro.product.manufacturer
        std::string model;        // ro.product.model
        std::string release;      // ro.build.version.release
        std::string sdk;          // ro.build.version.sdk
        std::string socManufacturer; // ro.soc.manufacturer (Android 12 and later)
        std::string socModel;        // ro.soc.model
        std::string board;           // ro.board.platform, the SoC's code name on older systems
        std::string vulkan;          // ro.hardware.vulkan, the Vulkan driver's name (adreno, mali, ...)
        int ramMB = 0;
    };

    inline std::string OrUnknown(const std::string& value) { return value.empty() ? "unknown" : value; }

    // "[device] " lines without the tag: the model and the system, then the SoC, the Vulkan driver and the memory.
    inline std::vector<std::string> Lines(const Properties& p)
    {
        std::string model = p.model.empty() ? "unknown model" : p.model;
        if (!p.manufacturer.empty() && model.compare(0, p.manufacturer.size(), p.manufacturer) != 0)
            model = p.manufacturer + " " + model;
        std::string system = "Android " + OrUnknown(p.release);
        if (!p.sdk.empty())
            system += " (API " + p.sdk + ")";
        std::string soc = p.socModel.empty() ? OrUnknown(p.board)
                                             : (p.socManufacturer.empty() ? "" : p.socManufacturer + " ") + p.socModel;
        if (!p.socModel.empty() && !p.board.empty())
            soc += " (" + p.board + ")";
        return { model + ", " + system,
            "SoC " + soc + ", Vulkan driver " + OrUnknown(p.vulkan) + ", " + std::to_string(p.ramMB) + " MB RAM" };
    }

    // The folder "Arkeyan" (the data root: settings, saves, the copied game data, the log) goes in: the shared
    // storage's root when the app may write there (the launcher and each game's APK then share one Arkeyan folder, which
    // a player also reaches over USB); else the app's own folder on the shared storage; else its internal one. Empty
    // when none is known.
    inline std::string DataHome(
        const char* shared, bool sharedWritable, const char* external, bool externalWritable, const char* internal)
    {
        if (shared != nullptr && *shared != '\0' && sharedWritable)
            return shared;
        if (external != nullptr && *external != '\0' && externalWritable)
            return external;
        return internal != nullptr ? internal : "";
    }

#ifdef __ANDROID__
    // The shared storage's root (EXTERNAL_STORAGE, set for every app process) when its Arkeyan folder can be made and
    // written: the app has "All files access" (Android 11 and later) or the storage permission (before).
    inline const char* SharedStorage(bool& writable)
    {
        const char* root = getenv("EXTERNAL_STORAGE");
        if (root == nullptr || *root == '\0')
            root = "/storage/emulated/0";
        const std::string folder = std::string(root) + "/Arkeyan";
        writable = (mkdir(folder.c_str(), 0775) == 0 || errno == EEXIST) && access(folder.c_str(), W_OK) == 0;
        return root;
    }

    // Before any path is used (SDL's activity started): the data root (collection/datadir.h), since an app process has
    // no HOME. Through XDG_DATA_HOME, as on Linux, so the programs the game starts find the same folder; a value
    // already given (a test run's) is kept.
    inline void UseAppStorage()
    {
        if (const char* given = getenv("XDG_DATA_HOME"); given != nullptr && *given != '\0')
            return;
        bool sharedWritable = false;
        const char* shared = SharedStorage(sharedWritable);
        const std::string home = DataHome(shared, sharedWritable, SDL_GetAndroidExternalStoragePath(),
            (SDL_GetAndroidExternalStorageState() & SDL_ANDROID_EXTERNAL_STORAGE_WRITE) != 0,
            SDL_GetAndroidInternalStoragePath());
        if (!home.empty())
            setenv("XDG_DATA_HOME", home.c_str(), 1);
    }
#endif
}
