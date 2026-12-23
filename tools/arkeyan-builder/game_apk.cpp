#include "game_apk.h"

namespace arkeyan_builder
{
    std::string GameApkPackage(const std::string& id)
    {
        std::string package = "org.arkeyan.game.";
        for (char c : id)
            package += (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : '_';
        return package;
    }

    uint32_t GameApkVersionCode(std::time_t now)
    {
        const std::time_t start = 1735689600; // 2025-01-01 UTC
        return now <= start ? 1u : uint32_t((now - start) / 60);
    }

    apk::XmlElement GameApkManifest(const GameApk& game)
    {
        using A = apk::XmlAttribute;
        namespace attr = apk::attr;
        auto named = [](const char* element, const char* name) {
            return apk::XmlElement{ element, { A::String("name", attr::Name, name) }, {} };
        };
        const uint32_t fullscreen = 0x01030007; // @android:style/Theme.NoTitleBar.Fullscreen
        // layoutDirection|locale|orientation|uiMode|screenLayout|screenSize|smallestScreenSize|keyboard|
        // keyboardHidden|navigation: SDL handles them; the activity is not restarted.
        const uint32_t configChanges = 0x2ff4;

        apk::XmlElement start{ "activity",
            { A::String("name", attr::Name, "org.arkeyan.game.StartActivity"),
                A::Bool("exported", attr::Exported, true),
                A::Int("theme", attr::Theme, fullscreen, A::Type::Reference) },
            { apk::XmlElement{ "intent-filter", {},
                { named("action", "android.intent.action.MAIN"),
                    named("category", "android.intent.category.LAUNCHER") } } } };
        apk::XmlElement play{ "activity",
            { A::String("name", attr::Name, "org.arkeyan.game.GameActivity"),
                A::Bool("exported", attr::Exported, false), A::Int("launchMode", attr::LaunchMode, 3), // singleInstance
                A::Int("screenOrientation", attr::ScreenOrientation, 6), // sensorLandscape
                A::Int("configChanges", attr::ConfigChanges, configChanges, A::Type::Hex),
                A::Int("theme", attr::Theme, fullscreen, A::Type::Reference) },
            {} };
        // extractNativeLibs false: libgame.so is loaded from the APK in place (stored, page-aligned), not copied.
        apk::XmlElement application{ "application",
            { A::String("label", attr::Label, game.label), A::Bool("hasCode", attr::HasCode, true),
                A::Bool("extractNativeLibs", attr::ExtractNativeLibs, false), A::Bool("isGame", attr::IsGame, true),
                A::Int("appCategory", attr::AppCategory, 0), // game
                A::Bool("requestLegacyExternalStorage", attr::RequestLegacyExternalStorage, true) },
            { start, play } };
        if (!game.icon.empty())
            application.attributes.push_back(A::Int("icon", attr::Icon, apk::IconResource, A::Type::Reference));

        apk::XmlElement legacyStorage = named("uses-permission", "android.permission.WRITE_EXTERNAL_STORAGE");
        legacyStorage.attributes.push_back(A::Int("maxSdkVersion", attr::MaxSdkVersion, 29));
        apk::XmlElement vulkan = named("uses-feature", "android.hardware.vulkan.version");
        vulkan.attributes.push_back(A::Int("version", attr::Version, 0x401000, A::Type::Hex)); // Vulkan 1.1
        vulkan.attributes.push_back(A::Bool("required", attr::Required, true));
        apk::XmlElement touch = named("uses-feature", "android.hardware.touchscreen");
        touch.attributes.push_back(A::Bool("required", attr::Required, false));
        apk::XmlElement gamepad = named("uses-feature", "android.hardware.gamepad");
        gamepad.attributes.push_back(A::Bool("required", attr::Required, false));

        A package;
        package.android = false;
        package.name = "package";
        package.text = GameApkPackage(game.id);
        return apk::XmlElement{ "manifest",
            { package, A::Int("versionCode", attr::VersionCode, game.versionCode),
                A::String("versionName", attr::VersionName, game.versionName) },
            { apk::XmlElement{ "uses-sdk",
                  { A::Int("minSdkVersion", attr::MinSdkVersion, GameApkMinSdk),
                      A::Int("targetSdkVersion", attr::TargetSdkVersion, GameApkTargetSdk) },
                  {} },
                named("uses-permission", "android.permission.MANAGE_EXTERNAL_STORAGE"), legacyStorage,
                named(
                    "uses-permission", "android.permission.INTERNET"), // RecompLauncher's channel, on the device itself
                vulkan, touch, gamepad, application } };
    }

    void WriteGameApk(const GameApk& game, const std::filesystem::path& keyFile, const std::filesystem::path& out)
    {
        apk::SigningKey key = apk::LoadOrCreateKey(keyFile);
        // 16 KB: the page size of the newest arm64 devices, and a multiple of the 4 KB ones'.
        std::vector<apk::ZipEntry> entries = {
            { "AndroidManifest.xml", apk::BinaryXml(GameApkManifest(game)), {}, 4 },
            { "classes.dex", {}, game.classesDex, 4 },
            { "lib/arm64-v8a/libgame.so", {}, game.library, 16384 },
        };
        if (!game.icon.empty())
        {
            const char* png = "res/mipmap-xxxhdpi-v4/icon.png";
            entries.push_back({ "resources.arsc", apk::IconResourceTable(GameApkPackage(game.id), png), {}, 4 });
            entries.push_back({ png, {}, game.icon, 4 });
        }
        apk::WriteSignedApk(out, entries, key, GameApkMinSdk);
    }
}
