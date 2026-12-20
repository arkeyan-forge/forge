// Skylanders Battlegrounds' own side of the Android host (runtime/android_guest/android_game.h).
#include "android_game.h"
#include "guest.h"
#include "jni.h"
#include "ndk.h"
#include "portal.h"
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

    void Started() {}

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

// Core::igThread::sleep(seconds): the main loop (igMain) ends a frame shorter than 1/30 s with it. The loop gives the
// game the time that really went by, so it runs at the same speed at 60 FPS.
ARM_FUNC(__imp__sub_1099F7B8);
ARM_FUNC(sub_1099F7B8)
{
    constexpr uint32_t MainLoop = 0x106B2414;
    if (ctx.r[14] == MainLoop)
        android::PaceFrame(60);
    else
        __imp__sub_1099F7B8(ctx, base);
}

// ScriptFlow.YieldFrames(count): a script's wait, counted in frames of 1/30 s. "The next frame" (1) stays the next one.
ARM_FUNC(__imp__sub_106FDF3C);
ARM_FUNC(sub_106FDF3C)
{
    constexpr uint32_t Wait = 8, FramesLeft = 0x14; // DotNetThread's YieldObject, and its count
    const uint32_t thread = ctx.r[1];
    const bool starts = arm::Load<uint32_t>(base, thread + Wait) == 0;
    __imp__sub_106FDF3C(ctx, base);
    if (const uint32_t wait = arm::Load<uint32_t>(base, thread + Wait); starts && wait != 0)
        if (const uint32_t left = arm::Load<uint32_t>(base, wait + FramesLeft); left != 0) // one of them just went by
            arm::Store<uint32_t>(base, wait + FramesLeft, left * 2 + 1);
}

// The portal: the library's own functions are empty on a phone.
ARM_FUNC(sub_106C2B38) // portalInitialize()
{
    android::portal::Initialize({ .driverConstructor = 0x106B4130,
        .driverSetMemory = 0x106B283C,
        .driverConnected = 0x106B2A3C,
        .driverUpdate = 0x106B3E6C,
        .driverReportOut = 0x106B34F8,
        .driverReportIn = 0x106B2B00,
        .driverGetTag = 0x106B27D8,
        .tagConstructor = 0x106B9588,
        .tagActivate = 0x106C23BC,
        .tagUpdate = 0x106C257C });
}
ARM_FUNC(sub_106C2B3C) { android::portal::Update(std::bit_cast<float>(ctx.r[0])); } // portalUpdate(float)
ARM_FUNC(sub_106C2B44) { ctx.r[0] = android::portal::Driver(); } // portalGetDriver()
ARM_FUNC(sub_106C2B4C) { ctx.r[0] = android::portal::TagUpdater(ctx.r[0]); } // portalGetTagUpdater(int)
ARM_FUNC(sub_106C2B58) { ctx.r[0] = android::portal::IsConnected(); } // portalIsConnected()
ARM_FUNC(sub_1081C320) { ctx.r[0] = 1; } // PortalController::get_SupportedByDevice()
