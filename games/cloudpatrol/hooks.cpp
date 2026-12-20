// Skylanders Cloud Patrol's own side of the Android host (runtime/android_guest/android_game.h): a Unity 4 game.
#include "android_game.h"
#include "guest.h"
#include "jni.h"

namespace android::game
{
    const char* const Id = "cloudpatrol";
    const char* const Title = "Skylanders Cloud Patrol";
    const char* const Package = "com.activision.skylanders.cloudpatrol";
    const char* const ActivityClass = "com/vvisions/bedrock/BedrockUnityPlayerActivity";
    const char* const GameLanguages[] = { "en" };
    const std::span<const char* const> Languages = GameLanguages;

    void Prepare() {}

    // What Unity's Java player does once its activity is up.
    void Started()
    {
        const uint32_t loader = jni::Class("com/unity3d/player/NativeLoader");
        const uint32_t load = jni::Native("com/unity3d/player/NativeLoader.load(Ljava/lang/String;)Z");
        const std::string libraries = std::string("/data/app-lib/") + Package + "-1";
        Log("NativeLoader.load: %u", Call(load, { jni::Environment(), loader, jni::NewString(libraries) }));
    }
}
