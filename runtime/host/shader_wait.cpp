#include "host/shader_wait.h"
#include "gpu/metal_shaders.h"
#include "host/display.h"
#include "host/glyph_draw.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace
{
    constexpr uint32_t Width = 1280, Height = 720;

    void AddText(std::vector<uint32_t>& picture, const std::string& text, float y, float height)
    {
        const std::vector<float> coverage =
            glyphs::draw::TextCoverage(Width, Height, text, Width / 2.0f, y, Width * 0.85f, height);
        for (size_t i = 0; i < picture.size() && i < coverage.size(); i++)
            if (coverage[i] > 0)
            {
                auto mix = [&](uint32_t shift) {
                    const float under = float(picture[i] >> shift & 0xFF);
                    return uint32_t(std::lround(under + (255 - under) * std::min(coverage[i], 1.0f))) << shift;
                };
                picture[i] = mix(0) | mix(8) | mix(16) | 0xFF000000u;
            }
    }

    std::vector<uint32_t> Picture(bool french, size_t percent)
    {
        std::vector<uint32_t> picture(size_t(Width) * Height, 0xFF2A1A12u); // dark blue, R in the low byte
        AddText(picture, french ? "Préparation des graphismes" : "Preparing the graphics", Height * 0.42f, 44);
        AddText(picture, std::to_string(percent) + (french ? " %" : "%"), Height * 0.53f, 44);
        AddText(picture,
            french ? "La première fois, et après une mise à jour de macOS" : "The first time, and after a macOS update",
            Height * 0.64f, 22);
        return picture;
    }
}

void shaderwait::Wait(bool french)
{
    // Ready shaders load in a fraction of a second: no message for that.
    const uint64_t show = SDL_GetTicks() + 700;
    size_t shown = SIZE_MAX;
    for (gpu::ShaderProgress progress; progress = gpu::ShadersReady(), !progress.Ready();)
    {
        SDL_PumpEvents();
        if (SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED))
            return;
        if (SDL_GetTicks() < show)
        {
            SDL_Delay(10);
            continue;
        }
        if (progress.done != shown)
        {
            shown = progress.done;
            glyphs::draw::LoadFont();
            SubmitDisplayFrame(Picture(french, progress.done * 100 / progress.total), Width, Height);
        }
        PresentDisplayFrame();
    }
}
