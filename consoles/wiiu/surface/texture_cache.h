#pragma once

// The guest's textures on the host: what a GX2Texture reads is found by its memory, uploaded when that memory changes,
// or is the render target drawn there. Every call is made under the GX2 commands' lock.
#include "gpu/gpu.h"
#include "wiiu/surface/formats.h"
#include "wiiu/surface/surface.h"
#include <cstdint>

namespace wiiu::surface
{
    // A GX2Texture, in host byte order.
    struct TextureView
    {
        Surface surface;
        uint32_t firstMip, numMips, firstSlice, numSlices, compMap;
    };
    TextureView ReadTexture(uint32_t guest);

    struct Binding
    {
        gpu::Texture* texture = nullptr; // nullptr: nothing to sample
        plume::RenderComponentMapping swizzle;
        bool target =
            false; // a render target's own texture (RegisterTarget, or a copy of one: gpu::Desc's width is scaled)
        bool depth = false;  // ... of depth: sample a copy of it
        bool srgbInShader = false;
        uint8_t packScale = 0,
                packLevels = 0; // a texture pack's image: d3d::PackLodRange's `scale` and levels, 0: none
    };
    // `view` must stay at its address with the same content: it is the key of the fast path.
    Binding Lookup(const TextureView& view);

    // The memory of this level and slice is what `target` holds from now on: call it whenever the target is bound to be
    // drawn (cheap when nothing changed), so that later writes by the CPU are told from the ones before.
    void RegisterTarget(const Surface& surface, uint32_t mip, uint32_t slice, gpu::Texture* target, bool depth);
    void UnregisterTarget(gpu::Texture* target); // before gpu::DestroyTexture
    bool TargetLives(const gpu::Texture* target); // whether some memory still is what it holds
    constexpr uint64_t UnusedFrames = 1800;       // after them, what nothing uses gives its video memory back
    gpu::Texture* TargetAt(uint32_t address);    // a level's and slice's own address; nullptr: guest memory holds it

    void Invalidate(uint32_t mode, uint32_t address, uint32_t size); // GX2Invalidate
    void FrameDone();                                                 // once a frame

    struct CopyRect
    {
        int32_t left, top, right, bottom;
    };
    // GX2CopySurface: on the GPU when the source is a render target, otherwise in guest memory.
    void CopySurface(const Surface& source, uint32_t sourceMip, uint32_t sourceSlice, const Surface& destination,
        uint32_t destinationMip, uint32_t destinationSlice);
    void CopySurfaceEx(const Surface& source, uint32_t sourceMip, uint32_t sourceSlice, const Surface& destination,
        uint32_t destinationMip, uint32_t destinationSlice, uint32_t count, const CopyRect* sourceRects,
        const int32_t (*destinationPoints)[2]);

    struct CacheStats
    {
        size_t textures, targets;
        uint64_t uploads, uploadedBytes; // since the start
    };
    CacheStats Stats();
}
