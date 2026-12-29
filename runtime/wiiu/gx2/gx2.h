#pragma once

// The GX2 host's side for the rest of the program: the GamePad's picture and the frame rate.
#include <cstddef>
#include <cstdint>

namespace gpu
{
    struct Texture;
}

namespace wiiu::gx2
{
    // What the game last copied to the GamePad's scan buffer; nullptr when it shows nothing there or draws none.
    gpu::Texture* DrcImage();

    // The game plays on the GamePad alone but leaves the television on, black: the window shows the GamePad's picture.
    // Any thread.
    void PlayOnGamePad(bool alone);

    // The frame rate the game is held to, instead of the swap interval it asks for: 0 keeps the game's. The vertical
    // blank it waits for then comes at a multiple of `fps`, 60 times a second at least. Any thread.
    void SetFrameRate(uint32_t fps);

    uint64_t FramesSwapped();
    size_t HostTextures(); // alive, the render targets included; any thread

    // The main thread, every pass of its loop: the window's size in pixels. `wide` ([video] aspect=auto): a window wider
    // than 16:9 is filled by the television's picture, which the game's camera and screens are then made for.
    void WindowSize(uint32_t width, uint32_t height, bool wide, uint64_t nowMs);
    // The aspect the television's picture is shown at: 16:9, or the window's when that is wider and followed. Any thread.
    float PictureAspect();

    // The game's own edge filter (FXAA), known by its pixel shader. Its steps are in the game's pixels: at a higher
    // resolution they become the host's, and [video] edge_smoothing raises its thresholds (gpu/edge_smoothing.h), or
    // shortens the steps of a filter that has none (FXAA 2). The places are float indices in the uniform registers.
    // Called before the game starts.
    struct EdgeFilter
    {
        uint64_t pixelShader = 0;
        uint32_t vertexTexel = 0; // the vertex shader's 1 / size, two floats
        uint32_t pixelSteps = 0, pixelStepCount = 8; // the pixel shader's steps
        uint32_t threshold = 0, minimum = 0; // the pixel shader's contrast threshold and minimum; 0: it has none
    };
    void SetEdgeFilter(const EdgeFilter& filter);
    // The edgesmoothing::Mode in force: the one chosen, or by the resolution scale and the level.
    uint32_t EdgeSmoothing();
}
