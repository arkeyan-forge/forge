#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace android
{
    // The folder of the APK's assets.
    void SetAssets(const std::filesystem::path& folder);

    constexpr uint32_t MaxPointers = 10;
    struct InputEvent
    {
        bool isKey = false;
        int32_t action = 0; // AMOTION_EVENT_ACTION_* or AKEY_EVENT_ACTION_*
        int32_t keyCode = 0;
        uint32_t pointerCount = 0;
        struct Pointer
        {
            int32_t id;
            float x, y;
        };
        std::array<Pointer, MaxPointers> pointers{};
    };
    void PushInput(const InputEvent& event);
    // The next event, for a game that reads none through the NDK's queue (a Unity one): false when there is none.
    bool TakeInput(InputEvent& event);

    // The device's language, two letters ("en" at first).
    void SetLanguage(const std::string& code);
    const std::string& Language();

    // The frames a second the player chose, 30 or 60, for a game whose own code can change its pace.
    void SetFrameRate(int rate);
    int FrameRate();

    // ANativeActivity_finish was called.
    bool Finished();
}
