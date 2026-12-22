// The NDK's C functions: the log, the assets, the looper, the input queue, the window and the activity.
#include "ndk.h"
#include "files.h"
#include "guest_stdio.h"
#include "jni.h"
#include <deque>
#include <map>
#include <mutex>
#include <vector>

namespace fs = std::filesystem;
using namespace android;

namespace
{
    fs::path g_assets;
    std::atomic<bool> g_finished;

    // ---- The looper: one for the process, as only the game's main thread polls.
    struct Source
    {
        int32_t identifier;
        uint32_t callback, data;
    };
    std::mutex g_looperMutex;
    std::map<int32_t, Source> g_sources; // by pipe
    Source g_inputSource{};
    bool g_inputAttached;

    std::mutex g_inputMutex;
    std::deque<InputEvent> g_events; // waiting
    std::map<uint32_t, InputEvent> g_open; // given to the game, by the address of their AInputEvent

    constexpr int32_t PollTimeout = -3, PollCallback = -2;
    constexpr int32_t PollInput = 1; // ALOOPER_EVENT_INPUT

    int32_t Poll(int32_t timeout, int32_t* descriptor, int32_t* events, uint32_t* data)
    {
        using Clock = std::chrono::steady_clock;
        const auto end = Clock::now() + std::chrono::milliseconds(timeout);
        for (;;)
        {
            std::map<int32_t, Source> sources;
            Source input{};
            bool hasInput;
            {
                std::scoped_lock lock(g_looperMutex, g_inputMutex);
                sources = g_sources;
                input = g_inputSource;
                hasInput = g_inputAttached && !g_events.empty();
            }
            int32_t ready = -1;
            const Source* source = hasInput ? &input : nullptr;
            if (source == nullptr)
                for (const auto& [pipe, waiting] : sources)
                    if (PipeHasData(pipe))
                    {
                        ready = pipe;
                        source = &waiting;
                        break;
                    }
            if (source != nullptr)
            {
                if (source->callback != 0)
                {
                    Call(source->callback, { uint32_t(ready), uint32_t(PollInput), source->data });
                    return PollCallback;
                }
                if (descriptor != nullptr)
                    *descriptor = ready;
                if (events != nullptr)
                    *events = PollInput;
                if (data != nullptr)
                    *data = source->data;
                return source->identifier;
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now());
            if (timeout >= 0 && left.count() <= 0)
                return PollTimeout;
            // At most 10 ms, which also covers a write between the look above and the wait.
            WaitForPipes(timeout < 0 ? std::chrono::milliseconds(10) : std::min(left, std::chrono::milliseconds(10)));
        }
    }

    struct Asset
    {
        std::vector<uint8_t> bytes;
        uint32_t position = 0;
    };
    std::mutex g_assetMutex;
    std::map<uint32_t, Asset> g_openAssets;

    const InputEvent& EventOf(uint32_t event)
    {
        std::lock_guard lock(g_inputMutex);
        return g_open[event];
    }
}

namespace android
{
    void SetAssets(const fs::path& folder) { g_assets = folder; }
    namespace
    {
        std::string g_language = "en";
        int g_frameRate = 30;
    }
    void SetLanguage(const std::string& code) { g_language = code; }
    const std::string& Language() { return g_language; }
    void SetFrameRate(int rate) { g_frameRate = rate; }
    int FrameRate() { return g_frameRate; }
    bool Finished() { return g_finished; }
    void PushInput(const InputEvent& event)
    {
        {
            std::lock_guard lock(g_inputMutex);
            g_events.push_back(event);
        }
        WakePipes();
    }
    bool TakeInput(InputEvent& event)
    {
        std::lock_guard lock(g_inputMutex);
        if (g_events.empty())
            return false;
        event = g_events.front();
        g_events.pop_front();
        return true;
    }
}

ANDROID_IMPORT(__android_log_print, [](int, const char* tag, const char* format, VarArgs arguments) {
    Log("%s: %s", tag != nullptr ? tag : "", Format(format, arguments).c_str());
    return 1;
})
ANDROID_IMPORT(__android_log_vprint, [](int, const char* tag, const char* format, uint32_t list) {
    VarArgs arguments(Arguments(Current().ctx), list);
    Log("%s: %s", tag != nullptr ? tag : "", Format(format, arguments).c_str());
    return 1;
})
ANDROID_IMPORT(__android_log_write, [](int, const char* tag, const char* text) {
    Log("%s: %s", tag != nullptr ? tag : "", text);
    return 1;
})

// ---- Assets
ANDROID_IMPORT(AAssetManager_open, [](uint32_t, const char* name, int) -> uint32_t {
    const fs::path path = g_assets / InsidePath(name);
#ifdef _WIN32
    FILE* file = _wfopen(path.c_str(), L"rb");
#else
    FILE* file = fopen(path.c_str(), "rb");
#endif
    if (file == nullptr)
    {
        Log("no asset %s", name);
        return 0;
    }
    Asset asset;
    fseek(file, 0, SEEK_END);
    asset.bytes.resize(size_t(std::max(ftell(file), 0L)));
    fseek(file, 0, SEEK_SET);
    asset.bytes.resize(fread(asset.bytes.data(), 1, asset.bytes.size(), file));
    fclose(file);
    const uint32_t handle = Allocate(4);
    std::lock_guard lock(g_assetMutex);
    g_openAssets[handle] = std::move(asset);
    return handle;
})
ANDROID_IMPORT(AAsset_close, [](uint32_t handle) {
    std::lock_guard lock(g_assetMutex);
    if (g_openAssets.erase(handle) != 0)
        Free(handle);
})
ANDROID_IMPORT(AAsset_getLength, [](uint32_t handle) {
    std::lock_guard lock(g_assetMutex);
    return uint32_t(g_openAssets[handle].bytes.size());
})
ANDROID_IMPORT(AAsset_read, [](uint32_t handle, uint8_t* to, uint32_t size) {
    std::lock_guard lock(g_assetMutex);
    Asset& asset = g_openAssets[handle];
    const uint32_t count = std::min(size, uint32_t(asset.bytes.size()) - asset.position);
    memcpy(to, asset.bytes.data() + asset.position, count);
    asset.position += count;
    return count;
})
ANDROID_IMPORT(AAsset_seek, [](uint32_t handle, int32_t offset, int origin) {
    std::lock_guard lock(g_assetMutex);
    Asset& asset = g_openAssets[handle];
    const int64_t size = int64_t(asset.bytes.size());
    const int64_t to = offset + (origin == 1 ? int64_t(asset.position) : origin == 2 ? size : 0);
    if (to < 0 || to > size)
        return -1;
    asset.position = uint32_t(to);
    return int32_t(to);
})

// ---- The configuration
ANDROID_IMPORT(AConfiguration_new, []() { return AllocateZeroed(4); })
ANDROID_IMPORT(AConfiguration_delete, [](uint32_t configuration) { Free(configuration); })
ANDROID_IMPORT(AConfiguration_fromAssetManager, []() {})
ANDROID_IMPORT(AConfiguration_getLanguage, [](uint32_t, char* to) { memcpy(to, Language().data(), 2); })
ANDROID_IMPORT(AConfiguration_getCountry, [](uint32_t, char* to) { memcpy(to, "US", 2); })

// ---- Sensors: the computer has none.
ANDROID_IMPORT(ASensorManager_getInstance, []() {
    static const uint32_t manager = AllocateZeroed(16);
    return manager;
})
ANDROID_IMPORT(ASensorManager_getDefaultSensor, []() { return 0; })
ANDROID_IMPORT(ASensorManager_getSensorList, [](uint32_t, uint32_t* list) {
    if (list != nullptr)
        *list = 0;
    return 0;
})
ANDROID_IMPORT(ASensorManager_createEventQueue, []() {
    static const uint32_t queue = AllocateZeroed(16);
    return queue;
})
ANDROID_IMPORT(ASensorEventQueue_getEvents, []() { return 0; })

// ---- The looper and the input queue
namespace
{
    thread_local bool t_looper; // the thread prepared its looper; the game has one, 1
}
ANDROID_IMPORT(ALooper_prepare, []() {
    t_looper = true;
    return 1;
})
ANDROID_IMPORT(ALooper_forThread, []() { return t_looper ? 1 : 0; })
ANDROID_IMPORT(
    ALooper_addFd, [](uint32_t, int32_t descriptor, int32_t identifier, int32_t, uint32_t callback, uint32_t data) {
        std::lock_guard lock(g_looperMutex);
        g_sources[descriptor] = { identifier, callback, data };
        return 1;
    })
ANDROID_IMPORT(ALooper_pollAll, [](int32_t timeout, int32_t* descriptor, int32_t* events, uint32_t* data) {
    int32_t result;
    do
        result = Poll(timeout, descriptor, events, data);
    while (result == PollCallback);
    return result;
})
ANDROID_IMPORT(ALooper_pollOnce, [](int32_t timeout, int32_t* descriptor, int32_t* events, uint32_t* data) {
    return Poll(timeout, descriptor, events, data);
})
ANDROID_IMPORT(AInputQueue_attachLooper, [](uint32_t, uint32_t, int32_t identifier, uint32_t callback, uint32_t data) {
    std::lock_guard lock(g_looperMutex);
    g_inputSource = { identifier, callback, data };
    g_inputAttached = true;
})
ANDROID_IMPORT(AInputQueue_detachLooper, [](uint32_t) {
    std::lock_guard lock(g_looperMutex);
    g_inputAttached = false;
})
ANDROID_IMPORT(AInputQueue_getEvent, [](uint32_t, uint32_t* to) {
    std::lock_guard lock(g_inputMutex);
    if (g_events.empty())
        return -1;
    *to = Allocate(4);
    g_open[*to] = g_events.front();
    g_events.pop_front();
    return 0;
})
ANDROID_IMPORT(AInputQueue_preDispatchEvent, []() { return 0; })
ANDROID_IMPORT(AInputQueue_finishEvent, [](uint32_t, uint32_t event, int) {
    std::lock_guard lock(g_inputMutex);
    if (g_open.erase(event) != 0)
        Free(event);
})
ANDROID_IMPORT(AInputEvent_getType, [](uint32_t event) { return EventOf(event).isKey ? 1 : 2; })
ANDROID_IMPORT(AKeyEvent_getAction, [](uint32_t event) { return EventOf(event).action; })
ANDROID_IMPORT(AKeyEvent_getFlags, [](uint32_t) { return 0; })
ANDROID_IMPORT(AKeyEvent_getKeyCode, [](uint32_t event) { return EventOf(event).keyCode; })
ANDROID_IMPORT(AMotionEvent_getAction, [](uint32_t event) { return EventOf(event).action; })
ANDROID_IMPORT(AMotionEvent_getPointerCount, [](uint32_t event) { return EventOf(event).pointerCount; })
ANDROID_IMPORT(AMotionEvent_getPointerId,
    [](uint32_t event, uint32_t index) { return EventOf(event).pointers[index % MaxPointers].id; })
ANDROID_IMPORT(
    AMotionEvent_getX, [](uint32_t event, uint32_t index) { return EventOf(event).pointers[index % MaxPointers].x; })
ANDROID_IMPORT(
    AMotionEvent_getY, [](uint32_t event, uint32_t index) { return EventOf(event).pointers[index % MaxPointers].y; })

// ---- The window and the activity
ANDROID_IMPORT(ANativeWindow_setBuffersGeometry, []() { return 0; })
// There is one window: any non-null handle stands for it, as eglCreateWindowSurface takes any.
ANDROID_IMPORT(ANativeWindow_fromSurface, [](uint32_t, uint32_t) {
    static const uint32_t window = AllocateZeroed(4);
    return window;
})
ANDROID_IMPORT(ANativeActivity_finish, [](uint32_t) {
    Log("the game closes itself");
    g_finished = true;
})
