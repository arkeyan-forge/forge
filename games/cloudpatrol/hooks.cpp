// Skylanders Cloud Patrol's own side of the Android host (runtime/android_guest/android_game.h): a Unity 4 game.
#include "android_game.h"
#include "guest.h"
#include "jni.h"
#include "platform/platform.h"
#include "window.h"
#include <string>
#include <vector>

ARM_FUNC(imp_sigaction);
namespace android::game
{
    const char* const Id = "cloudpatrol";
    const char* const Title = "Skylanders Cloud Patrol";
    const char* const Package = "com.activision.skylanders.cloudpatrol";
    const char* const ActivityClass = "com/vvisions/bedrock/BedrockUnityPlayerActivity";
    const char* const GameLanguages[] = { "en" };
    const std::span<const char* const> Languages = GameLanguages;

    uint32_t g_activity; // the Java activity, which Unity also takes for its context

    // The Java answers Unity's engine asks for while it starts.
    void Prepare()
    {
        auto text = [](std::string value) {
            return [value](uint32_t, VarArgs&) -> uint64_t { return jni::NewString(value); };
        };
        auto number = [](uint64_t value) { return [value](uint32_t, VarArgs&) { return value; }; };
        auto object = [](std::string type) {
            return [type](uint32_t, VarArgs&) -> uint64_t { return jni::NewObject(type); };
        };
        g_activity = jni::NewObject(ActivityClass);
        jni::Answer("com/unity3d/player/UnityPlayer.currentActivity", number(g_activity));
        jni::Answer("*.getPackageName()Ljava/lang/String;", text(Package));
        jni::Answer("android/content/Context.POWER_SERVICE", text("power"));
        jni::Answer("android/content/Context.WINDOW_SERVICE", text("window"));
        jni::Answer("android/os/PowerManager.FULL_WAKE_LOCK", number(26));
        jni::Answer("android/content/Context.getSystemService(Ljava/lang/String;)Ljava/lang/Object;",
            [](uint32_t, VarArgs& arguments) -> uint64_t {
                const std::string service = jni::StringOf(arguments.Word());
                return jni::NewObject(service == "window" ? "android/view/WindowManager" : "android/os/PowerManager");
            });
        jni::Answer(
            "android/view/WindowManager.getDefaultDisplay()Landroid/view/Display;", object("android/view/Display"));
        // A phone of the game's time, Android 4.4.
        jni::Answer("android/os/Build.MANUFACTURER", text("unknown"));
        jni::Answer("android/os/Build.MODEL", text("unknown"));
        jni::Answer("android/os/Build.DEVICE", text("unknown"));
        jni::Answer("android/os/Build$VERSION.SDK_INT", number(19));
        jni::Answer("android/os/Build$VERSION.RELEASE", text("4.4.4"));
        // The screen's orientations; the game asks for landscape either way.
        const std::pair<const char*, uint64_t> orientations[] = { { "LANDSCAPE", 0 }, { "PORTRAIT", 1 },
            { "SENSOR", 4 }, { "SENSOR_LANDSCAPE", 6 }, { "SENSOR_PORTRAIT", 7 }, { "REVERSE_LANDSCAPE", 8 },
            { "REVERSE_PORTRAIT", 9 }, { "FULL_SENSOR", 10 } };
        for (const auto& [name, value] : orientations)
            jni::Answer(std::string("android/content/pm/ActivityInfo.SCREEN_ORIENTATION_") + name, number(value));
        jni::Answer("android/app/Activity.getRequestedOrientation()I", number(6));
        jni::Answer("android/content/pm/PackageManager.PERMISSION_GRANTED", number(0));
        jni::Answer("android/content/Context.checkCallingOrSelfPermission(Ljava/lang/String;)I", number(0));
        jni::Answer("android/content/Context.MODE_PRIVATE", number(0));
        jni::Answer(
            "android/content/Context.getSharedPreferences(Ljava/lang/String;I)Landroid/content/SharedPreferences;",
            object("android/content/SharedPreferences"));
    }

    // What Unity's Java player does once its activity is up (com/unity3d/player/UnityPlayer): the engine's files, then
    // its thread, which draws each frame until the engine says to stop.
    void Started()
    {
        // Mono's relay of signal handlers is Thumb code, which is not translated. No signal reaches the game: the
        // host's sigaction stands for it.
        if (const uint32_t blocking = Export("libmono.so", "GC_end_blocking"); blocking != 0)
            ReplaceFunction(blocking + 0x1A4D, imp_sigaction);
        // The C# is compiled ahead of time and translated with the libraries: Mono must not make machine code itself.
        if (const uint32_t aotOnly = Export("libmono.so", "mono_jit_set_aot_only"); aotOnly != 0)
            Call(aotOnly, { 1 });
        else
            Log("Mono cannot be kept to code compiled ahead of time");
        const uint32_t environment = jni::Environment();
        auto call = [environment](const char* method, std::initializer_list<uint32_t> arguments, uint32_t object) {
            std::vector<uint32_t> words{ environment, object };
            words.insert(words.end(), arguments.begin(), arguments.end());
            const uint32_t function = jni::Native(std::string("com/unity3d/player/") + method);
            if (function == 0)
                Log("Unity has no %s", method);
            return function != 0 ? Call(function, std::span<const uint32_t>(words)) : 0;
        };
        const std::string package = Package;
        call("NativeLoader.load(Ljava/lang/String;)Z", { jni::NewString("/data/app-lib/" + package + "-1") },
            jni::Class("com/unity3d/player/NativeLoader"));
        const uint32_t player = jni::NewObject("com/unity3d/player/UnityPlayer");
        call("UnityPlayer.nativeFile(Ljava/lang/String;)V", { jni::NewString("/data/app/" + package + "-1.apk") },
            player);
        call("UnityPlayer.nativeFile(Ljava/lang/String;)V",
            { jni::NewString("/sdcard/Android/obb/" + package + "/main.39758." + package + ".obb") }, player);
        call("UnityPlayer.initJni(Landroid/content/Context;)V", { g_activity }, player);
        call("UnityPlayer.nativeInitWWW(Ljava/lang/Class;)V", { jni::Class("com/unity3d/player/WWW") }, player);
        call("UnityPlayer.nativeSetDefaultDisplay(I)V", { 0 }, player);
        call("UnityPlayer.nativeResume()V", {}, player);
        call("UnityPlayer.nativeFocusChanged(Z)V", { 1 }, player);
        PlatformStartThread(16 << 20, [call, player] {
            Current().name = "UnityMain";
            int width = 0, height = 0;
            WindowSize(width, height);
            call("UnityPlayer.nativeRecreateGfxState(Landroid/view/Surface;)V",
                { jni::NewObject("android/view/Surface") }, player);
            const uint32_t w = uint32_t(width), h = uint32_t(height);
            call("UnityPlayer.nativeResize(IIII)V", { w, h, w, h }, player);
            while (call("UnityPlayer.nativeRender()Z", {}, player) != 0)
            {}
            Log("Unity stopped drawing");
        });
    }
}
