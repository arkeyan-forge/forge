// Skylanders Lost Islands' own side of the Android host (runtime/android_guest/android_game.h).
#include "android_game.h"
#include "guest.h"
#include "input.h"
#include "jni.h"
#include "ndk.h"
#include "portal.h"
#include "window.h"
#include <bit>
#include <string>

namespace android::game
{
    const char* const Id = "lostislands";
    const char* const Title = "Skylanders Lost Islands";
    const char* const Package = "com.activision.skylanders.lostislands";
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
        jni::Answer(activity + "getVersion()I", number(2551671));
        jni::Answer(activity + "getScreenWidth()I", number(uint64_t(width)));
        jni::Answer(activity + "getScreenHeight()I", number(uint64_t(height)));
        jni::Answer(activity + "getTotalMemory()J", number(2048ull << 20));
        jni::Answer(activity + "getDeviceDevice()Ljava/lang/String;", text("arkeyan"));
        jni::Answer(activity + "usingGooglePlayStore()Z", number(0));
        jni::Answer(activity + "googlePlayIsAvailable(Z)Z", number(0));
        jni::Answer(activity + "getPublicKey()Ljava/lang/String;", text(""));
        jni::Answer(activity + "getVersionString()Ljava/lang/String;", text("2.0.2"));
        jni::Answer(activity + "getOsVersion()Ljava/lang/String;", text("4.4.2"));
        jni::Answer(activity + "getVolume()F", number(std::bit_cast<uint32_t>(1.0f)));
        jni::Answer(activity + "cancelAllNotifications(II)V", number(0));
        jni::Answer(activity + "scheduleLocalNotification(IIIIIIILjava/lang/String;Ljava/lang/String;)V", number(0));
        jni::Answer("android/content/Intent.getStringExtra(Ljava/lang/String;)Ljava/lang/String;", number(0));
        jni::Answer(activity + "showReportBox(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)I", number(0));
        // The start waits for it, and sends it to the publisher's library: the same for everyone, no real address.
        jni::Answer(activity + "getFakeMAC()Ljava/lang/String;", text("02:00:00:00:00:00"));
        const std::string input = "com/vvisions/Ignition/AndroidKeyboardInterface.";
        jni::Answer(input + "openKeyboard(I)V", [](uint32_t, VarArgs&) -> uint64_t {
            keyboard::Open();
            return 0;
        });
        jni::Answer(input + "closeKeyboard()V", [](uint32_t, VarArgs&) -> uint64_t {
            keyboard::Close();
            return 0;
        });
        jni::Answer(input + "clearKeyboardText()V", [](uint32_t, VarArgs&) -> uint64_t {
            keyboard::Clear();
            return 0;
        });
        jni::Answer(
            input + "isKeyboardOpen()Z", [](uint32_t, VarArgs&) -> uint64_t { return keyboard::IsOpen() ? 1 : 0; });
        jni::Answer(input + "getKeyboardText()Ljava/lang/String;",
            [](uint32_t, VarArgs&) -> uint64_t { return jni::NewString(keyboard::Text()); });
        jni::Answer(input + "setKeyboardTraits(I)V", number(0)); // which keys a phone shows
        jni::Answer(activity + "getLanguage()Ljava/lang/String;", text(Language().c_str()));
    }
}

// BedrockInterface::getUserConnectionStatus(), as the game's scripts ask it: the shop opens its gem packs only to a
// player signed in with the servers in reach. The library itself still knows there are none.
ARM_FUNC(__imp__sub_106DA4AC);
ARM_FUNC(sub_106DA4AC)
{
    constexpr uint32_t LoggedInAnonymously = 3, LoggedInAnonymouslyOffline = 5;
    __imp__sub_106DA4AC(ctx, base);
    if (ctx.r[0] == LoggedInAnonymouslyOffline)
        ctx.r[0] = LoggedInAnonymously;
}

// The portal: the library's own functions are empty on a phone (docs/runtime/android_guest/portal.md).
ARM_FUNC(sub_106B8148) // portalInitialize()
{
    android::portal::Initialize({ .driverConstructor = 0x106A8874,
        .driverSetMemory = 0x106A6268,
        .driverConnected = 0x106A6584,
        .driverUpdate = 0x106A8520,
        .driverReportOut = 0x106A79A4,
        .driverReportIn = 0x106A6648,
        .driverGetTag = 0x106A61FC,
        .tagConstructor = 0x106AE3A8,
        .tagActivate = 0x106B79B8,
        .tagUpdate = 0x106B7B7C });
}
ARM_FUNC(sub_106B814C) { android::portal::Update(std::bit_cast<float>(ctx.r[0])); } // portalUpdate(float)
ARM_FUNC(sub_106B8154) { ctx.r[0] = android::portal::Driver(); } // portalGetDriver()
ARM_FUNC(sub_106B815C) { ctx.r[0] = android::portal::TagUpdater(ctx.r[0]); } // portalGetTagUpdater(int)
ARM_FUNC(sub_106B8168) { ctx.r[0] = android::portal::IsConnected(); } // portalIsConnected()
ARM_FUNC(sub_107FF3C8) { ctx.r[0] = 1; } // PortalController::get_SupportedByDevice()

// PortalTag::get_SubType(): the game knows Dark Spyro and the four Legendary toys of Spyro's Adventure by variant 0 only,
// and refuses the 0x0402 and 0x0403 they carry. None of its other Skylanders has these two.
ARM_FUNC(__imp__sub_107FF8B8);
ARM_FUNC(sub_107FF8B8)
{
    __imp__sub_107FF8B8(ctx, base);
    if (ctx.r[0] == 0x0402 || ctx.r[0] == 0x0403)
        ctx.r[0] = 0;
}
