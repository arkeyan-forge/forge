// Skylanders Battlegrounds' own side of the Android host (runtime/android_guest/android_game.h).
#include "android_game.h"
#include "guest.h"
#include "jni.h"
#include "ndk.h"
#include "window.h"
#include <bit>
#include <cstring>
#include <string>

namespace android::game
{
    const char* const Id = "battlegrounds";
    const char* const Title = "Skylanders Battlegrounds";
    const char* const Package = "com.activision.skylanders.battlegrounds";
    const char* const ActivityClass = "com/vvisions/Ignition/IgnitionNativeActivity";
    const char* const GameLanguages[] = { "en", "fr", "de", "es", "it" };
    const std::span<const char* const> Languages = GameLanguages;

    void Prepare()
    {
        auto text = [](const char* value) {
            return [value](uint32_t, VarArgs&) -> uint64_t { return jni::NewString(value); };
        };
        auto number = [](uint64_t value) { return [value](uint32_t, VarArgs&) { return value; }; };
        int width = 0, height = 0;
        WindowSize(width, height);
        const std::string activity = std::string(ActivityClass) + ".";
        jni::Answer(activity + "getIntent()Landroid/content/Intent;",
            [](uint32_t, VarArgs&) -> uint64_t { return jni::NewObject("android/content/Intent"); });
        jni::Answer(activity + "getExternalStorageDirectory()Ljava/lang/String;", text("/sdcard"));
        jni::Answer(activity + "getBundleId()Ljava/lang/String;", text(Package));
        jni::Answer(activity + "getBuiltObb()Z", number(1));
        jni::Answer(activity + "getVersion()I", number(29));
        jni::Answer(activity + "getScreenWidth()I", number(uint64_t(width)));
        jni::Answer(activity + "getScreenHeight()I", number(uint64_t(height)));
        jni::Answer(activity + "getTotalMemory()J", number(2048ull << 20));
        jni::Answer(activity + "getDeviceDevice()Ljava/lang/String;", text("arkeyan"));
        jni::Answer(activity + "getLanguage()Ljava/lang/String;", text(Language().c_str()));
        jni::Answer(activity + "getVolume()F", number(std::bit_cast<uint32_t>(1.0f))); // the device's: all of it
    }
}

// Core::igMetaObject::setMetaFunctions(functions, names): the list the scripts' calls index. The scripts of 1.3.3 were
// built without this debug function, which the library of 1.3.3 has: the seven after it, BedrockInterface.get_Instance
// among them, each ran the one before, and the game stayed at "Connecting...". Taken out, the numbers agree.
ARM_FUNC(__imp__sub_10939A90);
ARM_FUNC(sub_10939A90)
{
    constexpr uint32_t FunctionSize = 16; // Core::igMetaFunctionDelegateType
    const uint32_t functions = ctx.r[1], names = ctx.r[2];
    uint32_t count = 0, extra = UINT32_MAX;
    for (; const uint32_t name = arm::Load<uint32_t>(base, names + count * 4); count++)
        if (strcmp(reinterpret_cast<const char*>(base + name), "debugWebsiteSetSubDir_Internal") == 0)
            extra = count;
    if (extra != UINT32_MAX) // both lists are copies on the caller's stack
    {
        const uint32_t after = count - extra - 1;
        memmove(base + names + extra * 4, base + names + (extra + 1) * 4, (after + 1) * 4); // with the final 0
        memmove(base + functions + extra * FunctionSize, base + functions + (extra + 1) * FunctionSize,
            after * FunctionSize);
    }
    __imp__sub_10939A90(ctx, base);
}
