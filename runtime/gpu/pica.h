#pragma once

// Draws of the 3DS's GPU (PICA200): vertices already through the game's vertex program, one pixel shader that reads the
// console's combiners, lights and fog (shaders/pica_fragment.h), and the copies between the pictures it makes.
#include "gpu/gpu.h"
#include <cstdint>
#include <span>

namespace gpu
{
    struct PicaVertex
    {
        float position[4]; // clip space, y up, the depth from -w to 0
        float colour[4];
        float quaternion[4]; // the lights' frame
        float view[3];       // from the vertex to the eye
        float uv0[3];        // the third divides the others when the texture is projected
        float uv12[4];       // texture units 1 and 2
    };

    enum PicaMode : uint32_t // with the number of stages in the low 4 bits
    {
        PicaFog = 1u << 4,
        PicaFogFlip = 1u << 5,
        PicaLit = 1u << 6,
        PicaProject = 1u << 7,
        PicaUnit2Shares = 1u << 8, // texture unit 2 reads unit 1's coordinates
        PicaTextures = 1u << 16,     // texture unit 0 is bound; the next two bits are the others
    };

    // As shaders/pica_state.h lays it out; the registers' own encodings.
    struct PicaLight
    {
        float position[4];
        float spot[4];
        float attenuation[4];
        uint32_t colours[4];
        uint32_t config[4];
    };
    struct PicaConstants
    {
        float position[4] = { 1, 0, 1, 0 };
        uint32_t mode[4]{};
        uint32_t constants[8]{};
        uint32_t stages[6][4]{};
        uint32_t fog[4]{};
        uint32_t lighting[4]{};
        uint32_t lutInput[4]{};
        float textureScale[3][4]{};
        uint32_t textures[4]{}; // the units' slots in the renderer's heaps, texture | sampler << 16: filled by it
        PicaLight lights[8]{};
    };
    static_assert(sizeof(PicaConstants) == 912);

    // The lights' 24 tables of 256 entries, then the fog's 128.
    struct PicaTables
    {
        static constexpr uint32_t Fog = 24 * 256;
        uint32_t entries[24 * 256 + 128]{};
    };

    struct PicaDrawDesc
    {
        Texture* colour = nullptr; // R8G8B8A8_UNORM
        Texture* depth = nullptr;  // D32_FLOAT_S8_UINT
        Texture* textures[3]{};    // nullptr: transparent black
        SamplerState samplers[3];
        PicaConstants constants;
        const PicaTables* tables = nullptr; // copied when tablesVersion is not the last draw's
        uint64_t tablesVersion = 0;
        BlendState blend{};
        float blendFactor[4]{};
        DepthStencilState depthStencil{};
        plume::RenderCullMode cull = plume::RenderCullMode::NONE;
        bool wBuffer = false; // the depth is linear with the distance
        bool plain = false;   // one simple stage, which constants.stages[5] describes (PicaPlainPS)
        plume::RenderViewport viewport;
        plume::RenderRect scissor;
        std::span<const PicaVertex> vertices;
        std::span<const uint16_t> indices; // triangles
    };
    void PicaDraw(const PicaDrawDesc& draw);

    struct PicaCopyDesc
    {
        Texture* source = nullptr;
        Texture* target = nullptr; // R8G8B8A8_UNORM
        plume::RenderRect area;    // of the target
        // The source's coordinates (0 to 1) at the area's top left corner, and what they gain along its width and its
        // height: a quarter turn or a flip is a choice of these.
        float corner[2] = { 0, 0 }, across[2] = { 1, 0 }, down[2] = { 0, 1 };
        bool opaque = false; // alpha 1 whatever the source's
        bool nearest = false;
        bool blend = false; // over what the target holds, by the source's alpha
    };
    void PicaCopy(const PicaCopyDesc& copy);
}

namespace gpu::detail
{
    void PicaFrameDone();
    void PicaShutdown();
    void PicaForgetTexture(Texture* texture);
}
