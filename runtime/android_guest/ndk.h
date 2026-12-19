#pragma once

#include <array>
#include <cstdint>
#include <filesystem>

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

    // ANativeActivity_finish was called.
    bool Finished();
}
