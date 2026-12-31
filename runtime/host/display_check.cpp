// ArkeyanDisplayCheck [seconds]: the runtime's start without a game, to check a system's display path (on Android, the
// runtime-only build: docs/release/launcher/android.md). It writes the game log's first lines (with the [device] ones
// on Android), opens the game's window with the GPU's output in it, presents a moving test picture for `seconds`
// (default 5), and ends with "[check] PASS <n> frames presented" (exit code 0) or "[check] FAIL <why>" (1).
#include "gpu/gpu.h"
#include "host/display.h"
#include "host/log.h"
#include "host/settings.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <vector>
#ifdef __ANDROID__
#include "host/android_device.h"
#include <SDL3/SDL_main.h> // main becomes the SDL_main SDL's activity calls
#endif

namespace
{
    // Four colour bars sliding by `frame`: a frozen or black window shows at a glance.
    std::vector<uint32_t> Picture(int width, int height, uint64_t frame)
    {
        static const uint32_t colours[] = { 0xFF2020E0u, 0xFF20C020u, 0xFFE06020u, 0xFFF0F0F0u };
        std::vector<uint32_t> rgba(size_t(width) * size_t(height));
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++)
                rgba[size_t(y) * size_t(width) + size_t(x)] =
                    colours[((uint64_t(x) + frame * 4) / uint64_t(width / 4 + 1)) % std::size(colours)];
        return rgba;
    }

    int Fail(const char* why)
    {
        fprintf(stderr, "[check] FAIL %s\n", why);
        return 1;
    }
}

int main(int argc, char** argv)
{
#ifdef __ANDROID__
    androiddevice::UseAppStorage();
#endif
    const int seconds = argc > 1 ? std::max(1, atoi(argv[1])) : 5;
    LogInit();
    LogHeader(RuntimeSettings{});
    if (!SDL_Init(SDL_INIT_VIDEO))
        return Fail(SDL_GetError());
    SDL_Window* window = CreateDisplayWindow("Arkeyan display check", 1280, 720);
    if (window == nullptr)
        return Fail("no window");
    const uint64_t first = gpu::FramesPresented();
    constexpr int Width = 320, Height = 180;
    const uint64_t end = SDL_GetTicks() + uint64_t(seconds) * 1000;
    uint64_t frame = 0;
    while (SDL_GetTicks() < end)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT)
                return Fail("closed before the end");
        SubmitDisplayFrame(Picture(Width, Height, frame++), Width, Height);
        PresentDisplayFrame();
    }
    const uint64_t presented = gpu::FramesPresented() - first;
    if (presented == 0)
        return Fail("no frame presented");
    fprintf(
        stderr, "[check] PASS %llu frames presented in %d s\n", static_cast<unsigned long long>(presented), seconds);
    LogEnd(logtext::Reason::Game);
    return 0;
}
