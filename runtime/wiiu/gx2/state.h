#pragma once

// What the GX2 calls interned and set, as the draws read it.
#include "gpu/draw.h"
#include "wiiu/gx2/commands.h"
#include "wiiu/gx2/vertex_format.h"
#include "wiiu/surface/texture_cache.h"
#include <cstdint>
#include <vector>

namespace wiiu::gx2
{
    // A colour or depth buffer: GX2ColorBuffer's and GX2DepthBuffer's common head.
    struct TargetView
    {
        surface::Surface surface;
        uint32_t mip, firstSlice, sliceCount;
        uint32_t depth; // 1: a depth buffer
    };

    struct ShaderInfo
    {
        uint32_t hashLow, hashHigh; // XXH3-64 of the program, gpu::FindXenosShader's
        uint32_t address, bytes;
        uint32_t attributes; // vertex: the locations it reads
        uint32_t outputs;    // pixel: CB_SHADER_MASK, four bits a colour output
        uint32_t control;    // pixel: DB_SHADER_CONTROL (bit 0 writes depth, bit 6 discards)
        uint32_t linkedLow, linkedHigh; // latte::LinkedHash
        uint64_t Hash() const { return uint64_t(hashHigh) << 32 | hashLow; }
        uint64_t Linked() const { return uint64_t(linkedHigh) << 32 | linkedLow; }
    };

    constexpr uint32_t MaxAttributes = 32;
    // A shader input's location is below: host inputs start at 10 (draw.cpp) and DrawDesc has a bit for each of 32.
    constexpr uint32_t MaxLocations = 22;
    struct FetchInfo
    {
        uint32_t count;
        Attribute attributes[MaxAttributes];
    };

    struct Tables
    {
        Interner<surface::TextureView> textures;
        Interner<TargetView> targets;
        Interner<ShaderInfo> shaders;
        Interner<FetchInfo> fetchShaders;
    };
    Tables& TheTables();

    // The three words of a GX2Sampler, in a packing of our own (only the GX2InitSampler calls write them).
    struct SamplerWords
    {
        uint32_t words[3];
        bool operator==(const SamplerWords&) const = default;
    };
    namespace samplerbits
    {
        // word 0: clamp x, y, z (3 bits each from bit 0), mag 9, min 11 (2 bits), depth filter 13, mip filter 15 (2 bits),
        // log2 of the anisotropy 17 (3 bits), border colour 20 (2 bits: GX2SamplerBorderType). word 1: the least and greatest LOD in 1/64. word 2: the bias, a float.
        constexpr uint32_t Clamp = 0, Mag = 9, Min = 11, Z = 13, Mip = 15, Aniso = 17, Border = 20;
        constexpr uint32_t Set(uint32_t word, uint32_t at, uint32_t bits, uint32_t value)
        {
            const uint32_t mask = ((1u << bits) - 1) << at;
            return (word & ~mask) | ((value << at) & mask);
        }
        constexpr uint32_t Get(uint32_t word, uint32_t at, uint32_t bits) { return (word >> at) & ((1u << bits) - 1); }
    }
    gpu::SamplerState HostSampler(const SamplerWords& sampler, bool mipmapped);

    struct AttribBuffer
    {
        uint32_t size, stride, address;
    };

    constexpr uint32_t TextureUnits = 16, ColorSlots = 8;

    // Every register a context state shadows.
    struct State
    {
        // The uniform registers, vertex bank then pixel bank, as the guest wrote them (big-endian), and a number per
        // group of 16 that changes with its content (gpu::DrawDesc::guestConstantGroups).
        alignas(16) uint32_t uniforms[2][1024];
        uint32_t uniformGroups[128];

        AttribBuffer attribBuffers[16];
        uint32_t vertexShader, pixelShader, fetchShader; // numbers, 0: none
        uint32_t vertexTextures[TextureUnits], pixelTextures[TextureUnits];
        SamplerWords vertexSamplers[TextureUnits], pixelSamplers[TextureUnits];
        uint32_t colorBuffers[ColorSlots], depthBuffer;

        float viewport[6]; // x, y, width, height, near, far
        uint32_t scissor[4]; // x, y, width, height
        uint32_t clipControl;
        uint32_t alphaTest;
        float alphaReference;
        uint32_t blend[ColorSlots];
        uint32_t colorControl, channelMasks;
        uint32_t depthStencil, stencilMasks[2];
        uint32_t polygon;
        float polygonOffset[5];

        void SetDefaults(); // GX2SetDefaultState
    };

    // Runs commands (one thread at a time: the caller holds Lock()).
    std::unique_lock<std::recursive_mutex> Lock();
    inline uint32_t g_frameDraws = 0; // since the last swap, under Lock()
    void Execute(uint32_t header, const uint32_t* words);
    void ExecuteList(uint32_t address, uint32_t bytes);

    // --- draw.cpp ---
    void Draw(const State& state, uint32_t primitive, uint32_t count, uint32_t first, uint32_t instances);
    void DrawIndexed(const State& state, uint32_t primitive, uint32_t count, uint32_t type, uint32_t address,
        uint32_t first, uint32_t instances);

    // --- targets.cpp ---
    struct HostTarget
    {
        gpu::Texture* texture = nullptr;
        uint32_t width = 0, height = 0; // guest pixels
        float scale = 1.0f;             // host pixels per guest pixel
        bool depth = false;
        uint32_t image = 0;
        uint64_t used = 0;       // the frame that last asked for it
        uint64_t written = 0;    // the draws and clears so far that wrote it
        gpu::Texture* sample = nullptr; // depth: its R32_FLOAT copy; colour: the copy a draw that writes it reads
        uint64_t sampled = 0;    // `written` when the copy was made
    };
    // The host texture behind an interned target, made on first use; nullptr when it has none.
    HostTarget* TargetAtRest(uint32_t number);
    // The same for a command that writes it: its memory holds the target from now on, for the texture cache.
    HostTarget* TargetFor(uint32_t number);
    HostTarget* FindTarget(const gpu::Texture* texture);
    // What a shader reads of the target: a copy for a depth target, or for a colour target the same draw writes.
    gpu::Texture* SampledCopy(HostTarget& target);
    void ClearColor(uint32_t number, const float rgba[4]);
    void ClearDepth(uint32_t number, uint32_t flags, float depth, uint32_t stencil);
    void DepthToTexture(uint32_t depthBuffer, uint32_t destination);
    void TargetsFrameDone(); // once a frame: frees the targets of memory the game reused

    // --- display.cpp ---
    void ScanOut(uint32_t number, uint32_t target); // GX2CopyColorBufferToScanBuffer

    // --- capture.cpp: ARKEYAN_WIIU_CAPTURE=<folder> ---
    bool CaptureActive();
    void CaptureCommand(uint32_t header, const uint32_t* words);
    // The target the last command drew in or cleared.
    void CaptureTarget(HostTarget* target, bool draw);
    void CaptureText(const char* format, ...) __attribute__((format(printf, 1, 2)));
    void CaptureFrameDone(uint64_t frame);
}
