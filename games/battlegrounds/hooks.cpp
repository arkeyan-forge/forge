// Skylanders Battlegrounds' own side of the Android host (runtime/android_guest/android_game.h).
#include "android_game.h"
#include "jni.h"
#include <string>

namespace android::game
{
    const char* const Package = "com.activision.skylanders.battlegrounds";
    const char* const ActivityClass = "com/vvisions/Ignition/IgnitionNativeActivity";

    void Prepare()
    {
        auto text = [](const char* value) {
            return [value](uint32_t, VarArgs&) -> uint64_t { return jni::NewString(value); };
        };
        auto number = [](uint64_t value) { return [value](uint32_t, VarArgs&) { return value; }; };
        const std::string activity = std::string(ActivityClass) + ".";
        jni::Answer(activity + "getIntent()Landroid/content/Intent;",
            [](uint32_t, VarArgs&) -> uint64_t { return jni::NewObject("android/content/Intent"); });
        jni::Answer(activity + "getExternalStorageDirectory()Ljava/lang/String;", text("/sdcard"));
        jni::Answer(activity + "getBundleId()Ljava/lang/String;", text(Package));
        jni::Answer(activity + "getBuiltObb()Z", number(1));
        jni::Answer(activity + "getVersion()I", number(29));
        jni::Answer(activity + "getScreenWidth()I", number(1280));
        jni::Answer(activity + "getScreenHeight()I", number(720));
        jni::Answer(activity + "getTotalMemory()J", number(2048ull << 20));
        jni::Answer(activity + "getDeviceDevice()Ljava/lang/String;", text("arkeyan"));
        jni::Answer(activity + "getLanguage()Ljava/lang/String;", text("en"));
    }
}
