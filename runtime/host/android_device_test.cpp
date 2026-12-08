// ArkeyanAndroidDeviceTest: the game log's Android device lines and the choice of the data root's folder.
#include "host/android_device.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL %s\n", what);
            g_failures++;
        }
    }
}

int main()
{
    using androiddevice::Lines;
    androiddevice::Properties full{ .manufacturer = "Retroid",
        .model = "Retroid Pocket 6",
        .release = "13",
        .sdk = "33",
        .socManufacturer = "QTI",
        .socModel = "SM8550",
        .board = "kalama",
        .vulkan = "adreno",
        .ramMB = 7612 };
    std::vector<std::string> lines = Lines(full);
    Expect(lines.size() == 2, "two lines");
    Expect(lines[0] == "Retroid Pocket 6, Android 13 (API 33)", "the model already names its maker");
    Expect(lines[1] == "SoC QTI SM8550 (kalama), Vulkan driver adreno, 7612 MB RAM", "SoC, driver and memory");

    androiddevice::Properties older{ .manufacturer = "Google",
        .model = "sdk_gphone64_arm64",
        .release = "11",
        .sdk = "30",
        .socManufacturer = {},
        .socModel = {},
        .board = "goldfish_arm64",
        .vulkan = {},
        .ramMB = 2048 };
    lines = Lines(older);
    Expect(lines[0] == "Google sdk_gphone64_arm64, Android 11 (API 30)", "the maker before the model");
    Expect(lines[1] == "SoC goldfish_arm64, Vulkan driver unknown, 2048 MB RAM", "no ro.soc.*: the board");

    lines = Lines({});
    Expect(lines[0] == "unknown model, Android unknown", "nothing known");
    Expect(lines[1] == "SoC unknown, Vulkan driver unknown, 0 MB RAM", "nothing known: SoC");

    using androiddevice::DataHome;
    const char* shared = "/storage/emulated/0";
    const char* external = "/storage/emulated/0/Android/data/a/files";
    const char* internal = "/data/user/0/a/files";
    Expect(DataHome(shared, true, external, true, internal) == shared,
        "the shared storage's root when the app may write there (the launcher's and every game's Arkeyan folder)");
    Expect(DataHome(shared, false, external, true, internal) == external,
        "the app's own folder on the shared storage without all files access");
    Expect(DataHome(shared, false, external, false, internal) == internal,
        "the internal folder when the shared storage is read-only");
    Expect(DataHome(nullptr, true, nullptr, true, internal) == internal, "no shared storage");
    Expect(DataHome("", true, "", true, nullptr).empty(), "nothing");

    if (g_failures == 0)
        printf("ArkeyanAndroidDeviceTest: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
