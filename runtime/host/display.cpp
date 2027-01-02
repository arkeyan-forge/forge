#include "host/display.h"
#include "host/video_driver.h"
#include "host/window_size.h"
#include "gpu/gpu.h"
#include "netplay/scheduler.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include "host/env.h"

namespace
{
    std::mutex g_mutex;
    std::vector<uint32_t> g_pixels;
    int g_width;
    int g_height;
    bool g_fresh;

    bool g_gpuReady;
    std::atomic<bool> g_gameRendering;
    gpu::Texture* g_texture;
    int g_textureWidth;
    int g_textureHeight;

    const char* VideoDriver()
    {
#if defined(PLUME_D3D12_COREWINDOW)
        return "CoreWindow";
#else
        const char* driver = SDL_GetCurrentVideoDriver();
        return driver != nullptr ? driver : "none";
#endif
    }

#if defined(__linux__) && !defined(__ANDROID__)
    // What a failed video start had to work with (issue #22: Steam's Game Mode): which display servers the game was given,
    // the drivers this SDL has, and whether Steam's own libraries come first. Names only, never a path.
    void LogLinuxVideoEnvironment()
    {
        auto set = [](const char* name) {
            const char* value = SDL_getenv(name);
            return value == nullptr ? "unset" : *value == 0 ? "empty" : "set";
        };
        std::string drivers;
        for (int i = 0; i < SDL_GetNumVideoDrivers(); i++)
            drivers += std::string(i ? " " : "") + SDL_GetVideoDriver(i);
        const char* libraryPath = SDL_getenv("LD_LIBRARY_PATH");
        const bool steamLibraries =
            libraryPath != nullptr && std::string_view(libraryPath).find("steam") != std::string_view::npos;
        fprintf(stderr,
            "[display] DISPLAY %s, WAYLAND_DISPLAY %s, XDG_RUNTIME_DIR %s; SDL drivers: %s; LD_LIBRARY_PATH %s%s\n",
            set("DISPLAY"), set("WAYLAND_DISPLAY"), set("XDG_RUNTIME_DIR"), drivers.c_str(), set("LD_LIBRARY_PATH"),
            steamLibraries ? " (Steam's libraries)" : "");
    }
#endif
}

static void WritePpm(const std::string& path, const std::vector<uint32_t>& rgba, int width, int height)
{
    if (FILE* file = fopen(path.c_str(), "wb"))
    {
        fprintf(file, "P6\n%d %d\n255\n", width, height);
        for (uint32_t pixel : rgba)
        {
            uint8_t rgb[3] = { uint8_t(pixel), uint8_t(pixel >> 8), uint8_t(pixel >> 16) };
            if (fwrite(rgb, 1, 3, file) != 3)
                break;
        }
        fclose(file);
    }
}

// ARKEYAN_SNAPSHOT=<prefix> saves every 100th frame as <prefix>_<n>.ppm (up to 20), to check output without a window.
static void Snapshot(const std::vector<uint32_t>& rgba, int width, int height)
{
    static const char* prefix = arkeyanenv::Get("ARKEYAN_SNAPSHOT");
    static int frame;
    if (prefix == nullptr)
        return;
    const int shown = frame++;
    if (shown % 100 != 0 || frame > 2000)
        return;
    WritePpm(std::string(prefix) + "_" + std::to_string(frame / 100) + ".ppm", rgba, width, height);
}

// ARKEYAN_GPU_SNAPSHOT=<prefix> saves every 300th presented image (ARKEYAN_GPU_SNAPSHOT_EVERY=<n>: every nth; starting at
// frame ARKEYAN_GPU_SNAPSHOT_FROM=<n>, default 0) for 36000 frames, read back from the GPU. Offscreen output only
// (SDL_VIDEO_DRIVER=offscreen), as swapchain images cannot be read.
// ARKEYAN_GPU_SNAPSHOT_SECONDS=<s>,<s>,... also saves the first image presented at or after each of these seconds since
// the start, as <prefix>_t<s>.ppm: the same moments at any frame rate (the game speed check, docs/engines/lux/frame_pacing.md).
void SnapshotPresentedFrame()
{
    static const char* prefix = arkeyanenv::Get("ARKEYAN_GPU_SNAPSHOT");
    static std::vector<double> seconds = [] {
        std::vector<double> list;
        if (const char* text = arkeyanenv::Get("ARKEYAN_GPU_SNAPSHOT_SECONDS"))
            for (const char* at = text; *at != '\0';)
            {
                char* end;
                double value = strtod(at, &end);
                if (end == at)
                    break;
                list.push_back(value);
                at = *end == ',' ? end + 1 : end;
            }
        return list;
    }();
    static const auto start = std::chrono::steady_clock::now();
    static size_t nextSecond = 0;
    if (prefix != nullptr && nextSecond < seconds.size() &&
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() >= seconds[nextSecond])
    {
        std::vector<uint32_t> rgba;
        uint32_t width, height;
        if (gpu::ReadbackOutput(rgba, width, height))
        {
            char name[32];
            snprintf(name, sizeof(name), "_t%g.ppm", seconds[nextSecond]);
            WritePpm(std::string(prefix) + name, rgba, int(width), int(height));
        }
        nextSecond++;
    }
    static const int every = std::max(arkeyanenv::Get("ARKEYAN_GPU_SNAPSHOT_EVERY") != nullptr
                                          ? atoi(arkeyanenv::Get("ARKEYAN_GPU_SNAPSHOT_EVERY"))
                                          : 300,
        1);
    static const int from = arkeyanenv::Get("ARKEYAN_GPU_SNAPSHOT_FROM") != nullptr
                                ? atoi(arkeyanenv::Get("ARKEYAN_GPU_SNAPSHOT_FROM"))
                                : 0;
    static int frame = -from;
    if (prefix == nullptr || frame < 0)
    {
        frame += frame < 0;
        return;
    }
    const int presented = frame++;
    if (presented % every != 0 || frame > 36000)
        return;
    std::vector<uint32_t> rgba;
    uint32_t width, height;
    if (gpu::ReadbackOutput(rgba, width, height))
        WritePpm(std::string(prefix) + "_" + std::to_string(frame / every) + ".ppm", rgba, int(width), int(height));
}

void SubmitDisplayFrame(std::vector<uint32_t> rgba, int width, int height)
{
    Snapshot(rgba, width, height);
    std::lock_guard lock(g_mutex);
    g_pixels = std::move(rgba);
    g_width = width;
    g_height = height;
    g_fresh = true;
}

SDL_Window* CreateDisplayWindow(const char* title, int width, int height, bool fullscreen)
{
#ifdef __ANDROID__ // a window there keeps the system bars over the game
    fullscreen = true;
#endif
    // ARKEYAN_WINDOW_SIZE=<width>x<height>: the window at that size (test runs on a display of another shape, e.g.
    // 2560x1080 offscreen), neither fitted to the display nor held to the minimum; the settings decide the normal size.
    bool testSize = false;
    if (const char* size = arkeyanenv::Get("ARKEYAN_WINDOW_SIZE"))
        if (int w = 0, h = 0; sscanf(size, "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
        {
            width = w;
            height = h;
            testSize = true;
        }
    SDL_WindowFlags flags =
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
    SDL_Window* window = nullptr;
#if defined(__linux__) && !defined(__ANDROID__) // Android: SDL's activity, no display server to choose
    constexpr bool linuxDesktop = true;
#else
    constexpr bool linuxDesktop = false;
#endif
    std::string requested;
#if !defined(PLUME_D3D12_COREWINDOW)
    if (const char* hint = SDL_GetHint(SDL_HINT_VIDEO_DRIVER))
        requested = hint;
#endif
    auto open = [&](const char* driver) {
#if !defined(PLUME_D3D12_COREWINDOW)
        if (driver != nullptr)
        {
            fprintf(stderr, "[display] retrying SDL video with %s\n", driver);
            // The built-in source picker may also have initialized video. Its windows are already destroyed.
            while (SDL_WasInit(SDL_INIT_VIDEO) != 0)
                SDL_QuitSubSystem(SDL_INIT_VIDEO);
            if (!SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, driver, SDL_HINT_OVERRIDE))
            {
                fprintf(stderr, "[display] cannot select SDL video driver %s: %s\n", driver, SDL_GetError());
                return false;
            }
        }
        SDL_ClearError();
        if (SDL_WasInit(SDL_INIT_VIDEO) == 0 && !SDL_InitSubSystem(SDL_INIT_VIDEO))
        {
            // The error first: asking SDL for its driver replaces it with "Video subsystem has not been initialized".
            const std::string error = SDL_GetError();
            fprintf(stderr, "[display] SDL video init failed (requested %s): %s\n",
                driver != nullptr ? driver : (requested.empty() ? "auto" : requested.c_str()), error.c_str());
#if defined(__linux__) && !defined(__ANDROID__)
            if (driver == nullptr)
                LogLinuxVideoEnvironment();
#endif
            return false;
        }
        fprintf(stderr, "[display] SDL video driver: %s (requested %s)\n", VideoDriver(),
            driver != nullptr ? driver : (requested.empty() ? "auto" : requested.c_str()));
        int count = 0;
        SDL_ClearError();
        SDL_DisplayID* displays = SDL_GetDisplays(&count);
        const std::string displayError = SDL_GetError();
        SDL_free(displays);
        fprintf(
            stderr, "[display] SDL displays: %d%s%s\n", count, displayError.empty() ? "" : ": ", displayError.c_str());
        if (!videodriver::Usable(linuxDesktop, requested, VideoDriver(), count))
        {
            fprintf(stderr, "[display] no usable native display with SDL video driver %s\n", VideoDriver());
            return false;
        }
#else
        (void)driver;
#endif
#if !defined(PLUME_D3D12_COREWINDOW)
        SDL_ClearError();
#endif
        if (!testSize)
        {
            // A size remembered on a bigger screen must not open past this one's edges.
            SDL_Rect usable{};
            const windowsize::Size fit = SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable)
                                             ? windowsize::Size{ usable.w, usable.h }
                                             : windowsize::Size{};
            const windowsize::Size size = windowsize::Choose({ width, height }, {}, fit);
            width = size.width;
            height = size.height;
        }
        window = SDL_CreateWindow(title, width, height, flags | gpu::WindowFlags());
        if (window != nullptr)
            return true;
        {
            const std::string error = SDL_GetError();
            fprintf(stderr, "[display] window creation failed (SDL video %s, flags 0x%llX): %s\n", VideoDriver(),
                static_cast<unsigned long long>(flags | gpu::WindowFlags()), error.c_str());
        }
        // A native Linux Vulkan window must keep SDL_WINDOW_VULKAN; removing it silently renders offscreen.
        if (linuxDesktop && !videodriver::Offscreen(VideoDriver()))
            return false;
        // SDL's offscreen driver has no Metal view: the GPU then renders to an offscreen target. Without a graphics
        // flag or this property, SDL would load OpenGL for the window, which that driver lacks on macOS.
        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
        SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, Sint64(flags));
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_EXTERNAL_GRAPHICS_CONTEXT_BOOLEAN, true);
        window = SDL_CreateWindowWithProperties(properties);
        if (window == nullptr)
        {
            const std::string error = SDL_GetError();
            fprintf(
                stderr, "[display] external graphics window failed (SDL video %s): %s\n", VideoDriver(), error.c_str());
        }
        SDL_DestroyProperties(properties);
        return window != nullptr;
    };
    videodriver::Start(linuxDesktop, requested, open);
    if (window != nullptr)
    {
        if (!testSize)
            SDL_SetWindowMinimumSize(window, windowsize::Minimum.width, windowsize::Minimum.height);
        fprintf(stderr, "[display] window %dx%d%s\n", width, height, fullscreen ? " (fullscreen)" : "");
    }
    g_gpuReady = window != nullptr && gpu::Init(window);
    if (!g_gpuReady)
        fprintf(stderr, "[gpu] not initialized: %s (SDL video driver %s); see startup errors above\n",
            window == nullptr ? "no display window" : "GPU initialization failed", VideoDriver());
    return window;
}

bool DisplayGpuReady() { return g_gpuReady; }

void SetGameRendering(bool active) { g_gameRendering = active; }

bool IsGameRendering() { return g_gameRendering; }

void PresentDisplayFrame()
{
    if (!g_gpuReady || g_gameRendering)
    {
        SDL_Delay(16);
        return;
    }

    std::vector<uint32_t> pixels;
    int width = 0, height = 0;
    {
        std::lock_guard lock(g_mutex);
        if (g_fresh)
        {
            pixels.swap(g_pixels);
            width = g_width;
            height = g_height;
            g_fresh = false;
        }
    }

    // Online, one guest thread runs at a time: a present holds the GPU's producer lock through its vsync wait, and a
    // guest thread that needs the lock meanwhile (a render thread clearing its targets before the game's first frame)
    // stalls every other guest thread. Present only a new image then, not the same one again every 16 ms.
    if (pixels.empty() && netplay::Cooperative())
    {
        SDL_Delay(16);
        return;
    }
    if (!pixels.empty())
    {
        if (g_texture == nullptr || g_textureWidth != width || g_textureHeight != height)
        {
            gpu::DestroyTexture(g_texture);
            g_texture = gpu::CreateTexture(
                { .width = uint32_t(width), .height = uint32_t(height), .format = gpu::Format::R8G8B8A8_UNORM });
            g_textureWidth = width;
            g_textureHeight = height;
        }
        gpu::UploadTexture(g_texture, pixels.data(), uint32_t(width) * 4);
    }
    gpu::Present(g_texture);
    SnapshotPresentedFrame();
}

void ServiceGamePresents(uint32_t timeoutMs)
{
    if (!g_gpuReady)
    {
        SDL_Delay(timeoutMs);
        return;
    }
    gpu::ServicePresents(timeoutMs);
}
