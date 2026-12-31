#include "gpu/draw.h"
#include "gpu/gx.h"
#include "gpu/pica.h"
#include "gpu/frame_stats.h"
#include "gpu/fsr/fsr.h"
#include "gpu/heap_view.h"
#include "gpu/constant_offsets.h"
#include "gpu/pipeline_wait.h"
#include "../platform/platform.h"
#include "gpu/buffer_cache.h"
#include "gpu/context.h"
#include "host/collection/datadir.h"
#include "platform/clock.h"
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <bit>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include "../host/env.h"

#define XXH_INLINE_ALL
#include <xxhash.h>

#if defined(ARKEYAN_SHADER_CACHE)
#include "gpu/metal_shaders.h"
#include "gpu/shader_cache.h"
#include <zstd.h>
#if !defined(ARKEYAN_METAL)
#include <smolv.h>
#endif
#endif
#if defined(_WIN32)
#include "shaders/point_sprite_PointSpriteGS_dxil.h"
#endif
#include "gpu/game_inputs.h"

using namespace plume;
using namespace gpu::detail;

struct gpu::XenosShader
{
    // One shader; on D3D12, which has no specialization constants, one per combination of the bits of
    // specConstantsMask, in increasing order (VariantOf).
    std::vector<std::unique_ptr<RenderShader>> variants;
    uint32_t specConstantsMask;
    uint64_t hash; // of the guest shader container
    bool pointSize; // D3D12: a vertex shader that outputs a point size (points are drawn through PointSpriteGS)
};

namespace
{
    // Bindless heaps, laid out as XenosRecomp's shaders expect: descriptor set 0-2 = 2D, 3D and cube textures, set 3 =
    // samplers ([[buffer(0..3)]] on Metal, register spaces 0-3 on D3D12); push constants = three device addresses
    // ([[buffer(8)]]); on Vulkan three offsets into the upload buffer, set 4 (gpu/constant_offsets.h). D3D12 has no
    // device addresses: the constants are root CBVs b0-b2 in space 4 and the pulled vertices a root SRV t0 in space 5
    // (RootDescriptor), as XenosRecomp's HLSL declares them.
    constexpr uint32_t Texture2DHeap = 0;
    constexpr uint32_t Texture3DHeap = 1;
    constexpr uint32_t TextureCubeHeap = 2;
    constexpr uint32_t SamplerHeap = 3;
    constexpr uint32_t TextureHeapSize = 16384;
    constexpr uint32_t SamplerHeapSize = 1024;
    constexpr uint64_t ConstantAlignment = 256;
    // Draws recorded before the frame so far is sent to the GPU (gpu::Draw).
    constexpr uint32_t FlushDraws = 128;
    constexpr uint32_t MaxFlushDraws = 1024;

    namespace RootDescriptor
    {
        enum : uint32_t
        {
            VertexConstants,
            PixelConstants,
            SharedConstants,
            PulledVertices
        };
    }

    struct PushConstants
    {
        uint64_t vertexShaderConstants;
        uint64_t pixelShaderConstants;
        uint64_t sharedConstants;
    };

    // XenosRecomp's per-draw shared constants (shader_common.h).
    struct SharedConstants
    {
        uint32_t texture2D[gpu::MaxSamplers];
        uint32_t texture3D[gpu::MaxSamplers];
        uint32_t textureCube[gpu::MaxSamplers];
        uint32_t sampler[gpu::MaxSamplers];
        uint32_t booleans;
        uint32_t swappedTexcoords;
        float halfPixelOffset[2];
        float alphaThreshold;
        uint32_t paramGen;
        float positionScale[2];
        uint64_t pulledVertices; // address of the float4s (Vulkan: their offset in the upload buffer)
        uint32_t pulledCount;
        float resolutionScale;   // point sizes and pixel positions (vPos) are in guest pixels: scaled by it
        float pointScale[2];     // D3D12 point sprites (shaders/point_sprite.hlsl): 1 / the viewport's size
        uint32_t
            scaledTextures; // DrawDesc::scaledTextures: unnormalized fetches of these registers scale by resolutionScale
        float mipBias; // an upscaled scene's texture LOD bias, applied by the translated pixel shaders (0 otherwise)
        uint32_t vertexTexture2D
            [gpu::MaxVertexSamplers]; // a vertex shader's descriptor indices (XenosRecomp VERTEX_*_OFFSET)
        uint32_t vertexSampler[gpu::MaxVertexSamplers];
        uint32_t targetClamps; // DrawDesc::targetClamps, read by the translated pixel shaders' exportClamp
        alignas(8) float edgeSnap[2]; // DrawDesc::edgeSnap, read by the translated vertex shaders' snapToEdge
    };
    static_assert(offsetof(SharedConstants, booleans) == 256 && offsetof(SharedConstants, alphaThreshold) == 272 &&
                  offsetof(SharedConstants, positionScale) == 280 && offsetof(SharedConstants, pulledVertices) == 288 &&
                  offsetof(SharedConstants, pulledCount) == 296 && offsetof(SharedConstants, resolutionScale) == 300 &&
                  offsetof(SharedConstants, pointScale) == 304 && offsetof(SharedConstants, scaledTextures) == 312 &&
                  offsetof(SharedConstants, mipBias) == 316 && offsetof(SharedConstants, vertexTexture2D) == 320 &&
                  offsetof(SharedConstants, vertexSampler) == 336 && offsetof(SharedConstants, targetClamps) == 352 &&
                  offsetof(SharedConstants, edgeSnap) == 360);

    struct HeapSlots
    {
        uint32_t next = 1; // slot 0 holds a placeholder
        std::vector<uint32_t> free;

        // 0 when the heap is full: the texture samples the black placeholder (logged once) rather than a slot past
        // the heap's end.
        uint32_t Allocate()
        {
            if (!free.empty())
            {
                uint32_t slot = free.back();
                free.pop_back();
                return slot;
            }
            if (next < TextureHeapSize)
                return next++;
            static bool logged = false;
            if (!std::exchange(logged, true))
                fprintf(stderr, "[gpu] a texture heap is full (%u textures): the next ones sample black\n",
                    TextureHeapSize);
            return 0;
        }
    };

    // A pipeline is listed before it is built, so that a draw needing one a precompile thread is building waits for it.
    struct PipelineEntry
    {
        std::unique_ptr<RenderPipeline> pipeline; // nullptr if it could not be built
        bool ready = false;
        bool background = false; // unlisted, built by BuildInBackground: draws wait for it within the frame's budget
    };

    struct DrawContext
    {
        std::unique_ptr<RenderDescriptorSet> heaps[4];
        HeapSlots textureSlots[3];
        std::unique_ptr<RenderPipelineLayout> layout;
        bool dxil = false; // D3D12: root descriptors instead of push constants, shader variants, point sprites
        bool spirv = false; // Vulkan
        bool constantOffsets =
            false; // Vulkan: constants at offsets into the upload buffer's set (gpu/constant_offsets.h)
        std::unique_ptr<RenderShader> pointSpriteGS;
        gpu::Texture* placeholders[3] = {}; // 1x1 black 2D, 3D and cube textures for unused slots
        std::unique_ptr<RenderTextureView> placeholderCubeView; // the cube one as a cube (gpu/heap_view.h)

        std::vector<std::unique_ptr<RenderSampler>> samplers;
        std::vector<gpu::SamplerState> samplerStates; // by slot
        std::unordered_map<uint64_t, uint32_t> samplerSlots; // by hash of the SamplerState bytes
        // The slot each sampler register of the last draw used (pixel, then vertex): most draws keep their samplers,
        // and comparing the state costs less than hashing it.
        uint32_t lastSamplerSlots[gpu::MaxSamplers + gpu::MaxVertexSamplers] = {};

        std::vector<uint8_t> shaderCode; // decompressed shader cache of the running backend
        // Shaders and pipelines are also built by the precompile threads (PrecompilePipelines), which never take g_mutex.
        std::mutex shaderMutex;
        std::unordered_map<uint64_t, std::unique_ptr<gpu::XenosShader>> shaders;
        std::mutex pipelineMutex;
        std::condition_variable pipelineReady;
        std::unordered_map<uint64_t, PipelineEntry> pipelines; // by XXH3 of the PipelineKey
        std::unordered_map<uint64_t, std::unique_ptr<RenderFramebuffer>> framebuffers;
        // Depth resolves: one descriptor set per source depth target (the GPU reads them when the frame runs).
        std::unordered_map<const gpu::Texture*, std::unique_ptr<RenderDescriptorSet>> depthSets;
        // The object mask's pixel shader (ReplayObjects), made on first use.
        std::mutex objectMaskMutex;
        std::unique_ptr<RenderShader> objectMaskShader;
    };

    std::unique_ptr<DrawContext> g_draw;

    uint64_t HashBytes(const void* data, size_t size, uint64_t hash = 0xCBF29CE484222325ull)
    {
        auto bytes = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; i++)
            hash = (hash ^ bytes[i]) * 0x100000001B3ull;
        return hash;
    }

    template <typename T>
    uint64_t HashValue(const T& value, uint64_t hash)
    {
        if constexpr (std::is_pointer_v<T>)
            return HashValue(reinterpret_cast<uintptr_t>(value), hash);
        else
            return HashBytes(static_cast<const void*>(&value), sizeof(T), hash);
    }

    // Bit for bit, as memcmp compares: a NaN equals itself, -0 differs from +0.
    bool SameBits(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }

    bool SameSampler(const gpu::SamplerState& a, const gpu::SamplerState& b)
    {
        return a.minFilter == b.minFilter && a.magFilter == b.magFilter && a.mipFilter == b.mipFilter &&
               a.addressU == b.addressU && a.addressV == b.addressV && a.addressW == b.addressW &&
               a.borderColor == b.borderColor && a.maxAnisotropy == b.maxAnisotropy &&
               SameBits(a.mipLodBias, b.mipLodBias) && SameBits(a.minLod, b.minLod) && SameBits(a.maxLod, b.maxLod);
    }

    uint32_t HeapOf(const gpu::Texture& texture)
    {
        if (texture.desc.cube)
            return TextureCubeHeap;
        return texture.desc.depth > 1 ? Texture3DHeap : Texture2DHeap;
    }

    uint32_t TextureSlot(gpu::Texture* texture, const RenderComponentMapping& swizzle)
    {
        if (!Made(texture))
            return 0; // the placeholder's
        uint32_t heap = HeapOf(*texture);
        uint32_t mapping =
            uint32_t(swizzle.r) | uint32_t(swizzle.g) << 8 | uint32_t(swizzle.b) << 16 | uint32_t(swizzle.a) << 24;
        if (!gpu::NeedsOwnView(texture->desc.cube, texture->desc.arraySize, mapping))
        {
            if (texture->heapIndex == 0)
            {
                texture->heapIndex = g_draw->textureSlots[heap].Allocate();
                if (texture->heapIndex != 0)
                    g_draw->heaps[heap]->setTexture(
                        texture->heapIndex, texture->texture.get(), RenderTextureLayout::SHADER_READ);
            }
            return texture->heapIndex;
        }

        for (const gpu::Texture::SwizzledView& view : texture->swizzledViews)
            if (view.mapping == mapping)
                return view.heapIndex;

        const uint32_t slot = g_draw->textureSlots[heap].Allocate();
        if (slot == 0)
            return 0;
        RenderTextureViewDesc desc;
        desc.format = texture->held;
        desc.dimension = heap == TextureCubeHeap ? RenderTextureViewDimension::TEXTURE_CUBE
                         : heap == Texture3DHeap ? RenderTextureViewDimension::TEXTURE_3D
                                                 : RenderTextureViewDimension::TEXTURE_2D;
        if (heap == Texture2DHeap)
            desc.arraySize = 1; // a stacked array: its first slice, as the shaders' Texture2D reads it
        desc.componentMapping = swizzle;
        gpu::Texture::SwizzledView view{ mapping, texture->texture->createTextureView(desc), slot };
        g_draw->heaps[heap]->setTexture(
            view.heapIndex, texture->texture.get(), RenderTextureLayout::SHADER_READ, view.view.get());
        texture->swizzledViews.push_back(std::move(view));
        return texture->swizzledViews.back().heapIndex;
    }

    uint32_t SamplerSlot(const gpu::SamplerState& state)
    {
        uint64_t key = XXH3_64bits(&state, sizeof(state));
        auto it = g_draw->samplerSlots.find(key);
        if (it != g_draw->samplerSlots.end() && SameSampler(g_draw->samplerStates[it->second], state))
            return it->second;

        RenderSamplerDesc desc;
        desc.minFilter = state.minFilter;
        desc.magFilter = state.magFilter;
        desc.mipmapMode = state.mipFilter;
        desc.addressU = state.addressU;
        desc.addressV = state.addressV;
        desc.addressW = state.addressW;
        desc.borderColor = state.borderColor;
        desc.anisotropyEnabled = state.maxAnisotropy > 1;
        desc.maxAnisotropy = std::max(state.maxAnisotropy, 1u);
        desc.mipLODBias = state.mipLodBias;
        desc.minLOD = state.minLod;
        desc.maxLOD = state.maxLod;

        uint32_t slot = uint32_t(g_draw->samplers.size());
        if (slot >= SamplerHeapSize)
            return 0;
        // Once per run (samplers are cached): proves the anisotropy setting reaches the samplers.
        static bool anisotropyLogged = false;
        if (desc.anisotropyEnabled && !anisotropyLogged)
        {
            anisotropyLogged = true;
            fprintf(stderr, "[gpu] sampler %u: anisotropy %u (the first anisotropic one)\n", slot, desc.maxAnisotropy);
        }
        g_draw->samplers.push_back(g_context->device->createSampler(desc));
        g_draw->samplerStates.push_back(state);
        g_draw->heaps[SamplerHeap]->setSampler(slot, g_draw->samplers.back().get());
        g_draw->samplerSlots[key] = slot;
        return slot;
    }

    // SamplerSlot for sampler register `index`, through the slot it had at the last draw.
    uint32_t SamplerSlotOf(uint32_t index, const gpu::SamplerState& state)
    {
        uint32_t& last = g_draw->lastSamplerSlots[index];
        if (last < g_draw->samplerStates.size() && SameSampler(g_draw->samplerStates[last], state))
            return last;
        return last = SamplerSlot(state);
    }

#if defined(ARKEYAN_SHADER_CACHE) // the pipeline list and its precompiling start from the shader cache
    void LoadPipelineList();
    void StartPrecompiling();
    std::filesystem::path PipelineListPath();
#endif

    RenderDescriptorSetBuilder HeapBuilder(uint32_t heap)
    {
        const uint32_t size = heap == SamplerHeap ? SamplerHeapSize : TextureHeapSize;
        RenderDescriptorSetBuilder builder;
        builder.begin();
        if (heap == SamplerHeap)
            builder.addSampler(0, size);
        else
            builder.addTexture(0, size);
        builder.end(true, size);
        return builder;
    }

    void CreateDrawContext()
    {
        g_draw = std::make_unique<DrawContext>();
        RenderDevice& device = *g_context->device;
        g_draw->dxil = g_context->renderInterface->getCapabilities().shaderFormat == RenderShaderFormat::DXIL;
        g_draw->spirv = g_context->renderInterface->getCapabilities().shaderFormat == RenderShaderFormat::SPIRV;
        vulkansupport::Device support;
        const bool vulkan = !g_draw->dxil && VulkanDeviceSupport(support);
        g_draw->constantOffsets = g_draw->spirv && !(vulkan && support.shaderInt64 && support.bufferDeviceAddress);
        if (vulkan)
            fprintf(stderr, "[gpu] Vulkan shaders read their constants %s\n",
                g_draw->constantOffsets ? "at offsets (no shaderInt64 or device addresses)"
                                        : "through device addresses");

        RenderPipelineLayoutBuilder layoutBuilder;
        layoutBuilder.begin(false, true);
        for (uint32_t heap = 0; heap < 4; heap++)
        {
            const RenderDescriptorSetBuilder setBuilder = HeapBuilder(heap);
            g_draw->heaps[heap] = setBuilder.create(&device);
            layoutBuilder.addDescriptorSet(setBuilder);
        }
        if (g_draw->dxil)
        {
            // In RootDescriptor order.
            layoutBuilder.addRootDescriptor(0, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
            layoutBuilder.addRootDescriptor(1, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
            layoutBuilder.addRootDescriptor(2, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
            layoutBuilder.addRootDescriptor(0, 5, RenderRootDescriptorType::SHADER_RESOURCE);
        }
        else
        {
            if (g_draw->spirv)
            {
                RenderDescriptorSetBuilder constantsBuilder; // as gpu.cpp's NewStaging makes each upload buffer's set
                constantsBuilder.begin();
                constantsBuilder.addByteAddressBuffer(0);
                constantsBuilder.end();
                layoutBuilder.addDescriptorSet(constantsBuilder);
            }
            layoutBuilder.addPushConstant(
                0, 4, sizeof(PushConstants), RenderShaderStageFlag::VERTEX | RenderShaderStageFlag::PIXEL);
        }
        layoutBuilder.end();
        g_draw->layout = layoutBuilder.create(&device);
        if (vulkan)
        {
            const vulkansupport::Needs needs{ .textureSets = 3,
                .texturesPerSet = TextureHeapSize,
                .samplers = SamplerHeapSize,
                .sets = 5, // and the upload buffer's
                .pushConstants = sizeof(PushConstants) };
            fprintf(stderr, "[gpu] %s\n", vulkansupport::Line(support, needs).c_str());
            std::string missing;
            for (const std::string& what : vulkansupport::Missing(support, needs))
                missing += (missing.empty() ? "" : ", ") + what;
            if (!missing.empty())
                fprintf(stderr, "[gpu] warning: the game's shaders need what this GPU lacks: %s\n", missing.c_str());
        }
#if defined(_WIN32)
        if (g_draw->dxil)
            g_draw->pointSpriteGS = device.createShader(g_pointSpritePointSpriteGSDxil,
                sizeof(g_pointSpritePointSpriteGSDxil), "PointSpriteGS", RenderShaderFormat::DXIL);
#endif

        // Placeholders for slots no texture is bound to, and the default sampler at sampler slot 0.
        gpu::TextureDesc desc{ .width = 1, .height = 1, .format = gpu::Format::R8G8B8A8_UNORM };
        g_draw->placeholders[Texture2DHeap] = gpu::CreateTexture(desc);
        g_draw->placeholders[TextureCubeHeap] =
            gpu::CreateTexture({ .width = 1, .height = 1, .arraySize = 6, .format = desc.format, .cube = true });
        g_draw->placeholders[Texture3DHeap] =
            gpu::CreateTexture({ .width = 1, .height = 1, .depth = 2, .format = desc.format });
        const uint32_t black = 0;
        gpu::UploadTexture(g_draw->placeholders[Texture2DHeap], &black, 4);
        for (uint32_t face = 0; face < 6; face++)
            gpu::UploadTexture(g_draw->placeholders[TextureCubeHeap], &black, 4, 0, face);
        g_draw->placeholderCubeView = g_draw->placeholders[TextureCubeHeap]->texture->createTextureView(
            RenderTextureViewDesc::TextureCube(desc.format));
        for (uint32_t heap = 0; heap < 3; heap++)
            g_draw->heaps[heap]->setTexture(0, g_draw->placeholders[heap]->texture.get(),
                RenderTextureLayout::SHADER_READ,
                heap == TextureCubeHeap ? g_draw->placeholderCubeView.get() : nullptr);
        SamplerSlot(gpu::SamplerState{});

#if defined(ARKEYAN_SHADER_CACHE)
#if defined(ARKEYAN_METAL)
        constexpr bool loaded = true; // gpu/metal_shaders.h
#else
        const uint8_t* compressed = g_compressedSpirvCache;
        size_t compressedSize = g_spirvCacheCompressedSize, size = g_spirvCacheDecompressedSize;
#if defined(_WIN32)
        if (g_draw->dxil)
        {
            compressed = g_compressedDxilCache;
            compressedSize = g_dxilCacheCompressedSize;
            size = g_dxilCacheDecompressedSize;
        }
#endif
        g_draw->shaderCode.resize(size);
        if (ZSTD_isError(ZSTD_decompress(g_draw->shaderCode.data(), size, compressed, compressedSize)))
        {
            fprintf(stderr, "[gpu] the shader cache does not decompress\n");
            g_draw->shaderCode.clear();
        }
        const bool loaded = !g_draw->shaderCode.empty();
#endif
        fprintf(stderr, "[gpu] shader cache: %zu shaders\n", size_t(g_shaderCacheEntryCount));
        if (loaded)
        {
#if defined(_WIN32)
            // D3D12: pipelines built by an earlier run, for this shader cache (pipelines.d3d12 next to pipelines.bin).
            std::filesystem::path list = PipelineListPath();
            Step("shader cache loaded");
            if (g_draw->dxil && !list.empty())
                D3D12OpenPipelineLibrary(*g_context->device, list.parent_path() / "pipelines.d3d12",
                    XXH3_64bits(g_draw->shaderCode.data(), g_draw->shaderCode.size()));
            Step("pipeline library opened");
#endif
            LoadPipelineList();
            StartPrecompiling();
            Step("pipeline precompiling started");
        }
#else
        fprintf(stderr,
            "[gpu] built without a shader cache (tools/shaders/build_cache.sh): the game's draws are skipped\n");
#endif
    }

    // Created once, by whichever thread comes first (a producer looking up shaders, or the GPU thread).
    std::atomic<bool> g_drawCreated;
    std::mutex g_drawCreateMutex;

    DrawContext& Draws()
    {
        if (!g_drawCreated.load(std::memory_order_acquire))
        {
            std::lock_guard lock(g_drawCreateMutex);
            if (g_draw == nullptr)
                CreateDrawContext();
            g_drawCreated.store(true, std::memory_order_release);
        }
        return *g_draw;
    }

    RenderFramebuffer* Framebuffer(gpu::Texture* const* colors, uint32_t colorCount, gpu::Texture* depth)
    {
        // Keyed by the storage, not the gpu::Texture: a deferred resolve copy can move storage between textures.
        const RenderTexture* attachments[gpu::MaxRenderTargets];
        uintptr_t addresses[gpu::MaxRenderTargets];
        for (uint32_t i = 0; i < colorCount; i++)
        {
            attachments[i] = colors[i]->texture.get();
            addresses[i] = reinterpret_cast<uintptr_t>(attachments[i]);
        }
        uint64_t key = HashBytes(addresses, sizeof(uintptr_t) * colorCount,
            HashValue(depth != nullptr ? depth->texture.get() : nullptr, colorCount));
        auto& framebuffer = g_draw->framebuffers[key];
        if (framebuffer == nullptr)
        {
            RenderFramebufferDesc desc(attachments, colorCount, depth != nullptr ? depth->texture.get() : nullptr);
            framebuffer = g_context->device->createFramebuffer(desc);
        }
        return framebuffer.get();
    }

    RenderInputSlot InputSlot(const gpu::DrawDesc& draw, uint32_t stream)
    {
        return RenderInputSlot(stream, draw.streams[stream].stride,
            draw.streams[stream].perInstance ? RenderInputSlotClassification::PER_INSTANCE_DATA
                                             : RenderInputSlotClassification::PER_VERTEX_DATA);
    }

    // The translated shader for a guest shader container hash, built on first use.
    const gpu::XenosShader* Shader(uint64_t hash)
    {
        std::lock_guard lock(g_draw->shaderMutex);
        auto [it, inserted] = g_draw->shaders.try_emplace(hash);
        std::unique_ptr<gpu::XenosShader>& shader = it->second;
        if (!inserted)
            return shader.get();
#if defined(ARKEYAN_SHADER_CACHE)
        auto end = g_shaderCacheEntries + g_shaderCacheEntryCount;
        auto entry = std::lower_bound(
            g_shaderCacheEntries, end, hash, [](const ShaderCacheEntry& e, uint64_t h) { return e.hash < h; });
        if (entry != end && entry->hash == hash)
        {
            auto created =
                std::make_unique<gpu::XenosShader>(gpu::XenosShader{ {}, entry->specConstantsMask, hash, false });
#if defined(ARKEYAN_METAL)
            created->variants.push_back(
                gpu::metalshaders::Create(*g_context->device, size_t(entry - g_shaderCacheEntries)));
#else
            if (g_draw->shaderCode.empty())
                return nullptr;
            RenderShaderFormat format = g_context->renderInterface->getCapabilities().shaderFormat;
            if (g_draw->dxil)
            {
                // Flags, variant count, the variants' sizes, the variants (shader_cache.h).
                const uint8_t* data = g_draw->shaderCode.data() + entry->dxilOffset;
                uint32_t flags = 0, count = 0;
                if (entry->dxilSize >= 8)
                {
                    memcpy(&flags, data, 4);
                    memcpy(&count, data + 4, 4);
                }
                created->pointSize = flags & 1;
                size_t offset = 8 + size_t(count) * 4;
                for (uint32_t i = 0; i < count && offset <= entry->dxilSize; i++)
                {
                    uint32_t size;
                    memcpy(&size, data + 8 + i * 4, 4);
                    if (offset + size > entry->dxilSize)
                        break;
                    created->variants.push_back(
                        g_context->device->createShader(data + offset, size, "shaderMain", format));
                    offset += size;
                }
                if (created->variants.size() != count || count == 0)
                {
                    fprintf(
                        stderr, "[gpu] shader %016llX: no DXIL in the shader cache entry\n", (unsigned long long)hash);
                    return nullptr;
                }
            }
            else
            {
                // XenosRecomp stores SPIR-V as smol-v, both forms (gpu/constant_offsets.h).
                const std::span<const uint8_t> smolv = constantoffsets::SpirvForm(
                    std::span(g_draw->shaderCode).subspan(entry->spirvOffset, entry->spirvSize),
                    !g_draw->constantOffsets);
                std::vector<uint8_t> spirv(smolv.empty() ? 0 : smolv::GetDecodedBufferSize(smolv.data(), smolv.size()));
                if (spirv.empty() || !smolv::Decode(smolv.data(), smolv.size(), spirv.data(), spirv.size()))
                {
                    fprintf(stderr, "[gpu] shader %016llX: the shader cache entry does not decode\n",
                        (unsigned long long)hash);
                    return nullptr;
                }
                created->variants.push_back(
                    g_context->device->createShader(spirv.data(), spirv.size(), "shaderMain", format));
            }
#endif
            if (std::all_of(created->variants.begin(), created->variants.end(),
                    [](const auto& variant) { return variant != nullptr; }))
                shader = std::move(created);
        }
#endif
        return shader.get();
    }

    // The shader for these specialization constants: on D3D12, the variant compiled for the bits of the mask they set.
    RenderShader* VariantOf(const gpu::XenosShader& shader, uint32_t specConstants)
    {
        uint32_t value = specConstants & shader.specConstantsMask;
        size_t index = 0;
        if (shader.variants.size() > 1)
            for (uint32_t lower = 0; lower < value; lower++)
                index += (lower & ~shader.specConstantsMask) == 0;
        return index < shader.variants.size() ? shader.variants[index].get() : nullptr;
    }

    // Everything a graphics pipeline is built from, with the shaders by hash: the key of the pipeline map and a record
    // of the pipeline list. KeyOf zero-fills it and copies field by field, so padding never reaches the hash.
    struct PipelineKey
    {
        uint64_t vertexShader;
        uint64_t pixelShader; // 0: depth only
        uint32_t specConstants;
        RenderPrimitiveTopology topology;
        gpu::RasterState raster;
        uint32_t colorTargetCount;
        gpu::Format colorFormats[gpu::MaxRenderTargets];
        gpu::BlendState blend[gpu::MaxRenderTargets];
        gpu::Format depthFormat; // UNKNOWN: no depth target
        gpu::DepthStencilState depthStencil;
        uint32_t inputCount;
        gpu::VertexInput inputs[gpu::MaxVertexElements];
        uint32_t streamCount;
        uint32_t strides[gpu::MaxVertexStreams];
        uint32_t perInstance; // bit per stream
    };
    static_assert(std::is_trivially_copyable_v<PipelineKey>);

    PipelineKey KeyOf(const gpu::DrawDesc& draw)
    {
        PipelineKey key;
        memset(&key, 0, sizeof(key));
        key.vertexShader = draw.vertexShader->hash;
        key.pixelShader = draw.pixelShader != nullptr ? draw.pixelShader->hash : 0;
        key.specConstants = draw.specConstants;
        key.topology = draw.topology;
        key.raster.cullMode = draw.raster.cullMode;
        key.raster.frontFace = draw.raster.frontFace;
        key.raster.depthBias = draw.raster.depthBias;
        key.raster.slopeScaledDepthBias = draw.raster.slopeScaledDepthBias;
        key.colorTargetCount = draw.colorTargetCount;
        for (uint32_t i = 0; i < draw.colorTargetCount; i++)
        {
            const gpu::BlendState& from = draw.blend[i];
            gpu::BlendState& to = key.blend[i];
            key.colorFormats[i] = draw.colorTargets[i]->desc.format;
            to.enabled = from.enabled;
            to.srcColor = from.srcColor;
            to.dstColor = from.dstColor;
            to.colorOp = from.colorOp;
            to.srcAlpha = from.srcAlpha;
            to.dstAlpha = from.dstAlpha;
            to.alphaOp = from.alphaOp;
            to.writeMask = from.writeMask;
        }
        key.depthFormat = draw.depthTarget != nullptr ? draw.depthTarget->desc.format : gpu::Format::UNKNOWN;
        if (draw.depthTarget != nullptr)
        {
            const gpu::DepthStencilState& from = draw.depthStencil;
            gpu::DepthStencilState& to = key.depthStencil;
            to.depthEnabled = from.depthEnabled;
            to.depthWrite = from.depthWrite;
            to.depthFunction = from.depthFunction;
            to.stencilEnabled = from.stencilEnabled;
            to.stencilReadMask = from.stencilReadMask;
            to.stencilWriteMask = from.stencilWriteMask;
            to.stencilReference = from.stencilReference;
            to.front = from.front;
            to.back = from.back;
        }
        key.inputCount = draw.inputCount;
        for (uint32_t i = 0; i < draw.inputCount; i++)
            key.inputs[i] = draw.inputs[i];
        key.streamCount = draw.streamCount;
        for (uint32_t i = 0; i < draw.streamCount; i++)
        {
            key.strides[i] = draw.streams[i].stride;
            key.perInstance |= uint32_t(draw.streams[i].perInstance) << i;
        }
        return key;
    }

    // The object mask's replays (ReplayObjects): the pipeline key's pixel shader is ours, gpu/fsr's ObjectMaskPS.
    constexpr uint64_t ObjectMaskShader = 0x4F626A6563744D6Bull;

    RenderShader* ObjectMaskPixelShader()
    {
        std::lock_guard lock(g_draw->objectMaskMutex);
        if (g_draw->objectMaskShader == nullptr)
            g_draw->objectMaskShader = gpu::fsr::CreateObjectMaskShader();
        return g_draw->objectMaskShader.get();
    }

    // Called by the render thread and the precompile threads: takes no g_mutex.
    // An alpha blend factor D3D12 accepts, for the same result: D3D12 rejects the whole pipeline (E_INVALIDARG, and the
    // draw then runs with the previous pipeline's state: issue #75's noise on an AMD card) when an alpha factor is a
    // colour one or a destination is SRC_ALPHA_SAT, which the guest, Metal and Vulkan allow. The alpha part of a colour
    // factor is the alpha factor; SRC_ALPHA_SAT's alpha part is 1.
    RenderBlend AlphaFactor(RenderBlend factor)
    {
        switch (factor)
        {
        case RenderBlend::SRC_COLOR: return RenderBlend::SRC_ALPHA;
        case RenderBlend::INV_SRC_COLOR: return RenderBlend::INV_SRC_ALPHA;
        case RenderBlend::DEST_COLOR: return RenderBlend::DEST_ALPHA;
        case RenderBlend::INV_DEST_COLOR: return RenderBlend::INV_DEST_ALPHA;
        case RenderBlend::SRC1_COLOR: return RenderBlend::SRC1_ALPHA;
        case RenderBlend::INV_SRC1_COLOR: return RenderBlend::INV_SRC1_ALPHA;
        case RenderBlend::SRC_ALPHA_SAT: return RenderBlend::ONE;
        default: return factor;
        }
    }

    std::atomic<uint32_t> g_pipelineFailures{ 0 };

    // The first pipelines the driver refuses, in full: their shaders and, on Android, the driver's reason for the first
    // one from logcat (it writes none to the game log). Later ones are only counted (the pipeline list's end line).
    void LogPipelineFailure(const PipelineKey& key)
    {
        const uint32_t before = g_pipelineFailures.fetch_add(1);
        if (before >= 32)
            return;
        fprintf(stderr,
            "[gpu] pipeline failed: vertex shader %016llX, pixel shader %016llX, spec constants %08X, %u color "
            "targets, "
            "%u inputs\n",
            static_cast<unsigned long long>(key.vertexShader), static_cast<unsigned long long>(key.pixelShader),
            key.specConstants, key.colorTargetCount, key.inputCount);
#ifdef __ANDROID__
        if (before != 0)
            return;
        const std::vector<std::string> lines = vulkansupport::DriverMessages(40);
        fprintf(stderr, "[gpu] logcat, this process's warnings and errors: %s\n", lines.empty() ? "none" : "");
        for (const std::string& line : lines)
            fprintf(stderr, "[gpu]   %s\n", line.c_str());
#endif
    }

    std::unique_ptr<RenderPipeline> CreatePipeline(const PipelineKey& key)
    {
        const bool objectMask = key.pixelShader == ObjectMaskShader;
        const gpu::XenosShader* vertexShader = Shader(key.vertexShader);
        const gpu::XenosShader* pixelShader = key.pixelShader != 0 && !objectMask ? Shader(key.pixelShader) : nullptr;
        if (vertexShader == nullptr || (key.pixelShader != 0 && !objectMask && pixelShader == nullptr))
            return nullptr;

        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = g_draw->layout.get();
        desc.vertexShader = VariantOf(*vertexShader, key.specConstants);
        desc.pixelShader = objectMask               ? ObjectMaskPixelShader()
                           : pixelShader != nullptr ? VariantOf(*pixelShader, key.specConstants)
                                                    : nullptr; // none: depth only
        if (objectMask && desc.pixelShader == nullptr)
            return nullptr;
        desc.primitiveTopology = key.topology;
        desc.cullMode = key.raster.cullMode;
        desc.frontFace = key.raster.frontFace;
        if (g_draw->dxil && key.topology == RenderPrimitiveTopology::POINT_LIST && vertexShader->pointSize)
        {
            // Point sprites: squares the size the vertex shader gives, never culled, front facing (as points are).
            desc.geometryShader = g_draw->pointSpriteGS.get();
            desc.cullMode = RenderCullMode::NONE;
            desc.frontFace = RenderFrontFace::CLOCKWISE;
        }
        desc.depthBias = key.raster.depthBias;
        desc.slopeScaledDepthBias = key.raster.slopeScaledDepthBias;
        desc.depthClipEnabled = true;

        desc.renderTargetCount = key.colorTargetCount;
        for (uint32_t i = 0; i < key.colorTargetCount; i++)
        {
            const gpu::BlendState& blend = key.blend[i];
            desc.renderTargetFormat[i] = key.colorFormats[i];
            desc.renderTargetBlend[i].blendEnabled = blend.enabled;
            desc.renderTargetBlend[i].srcBlend = blend.srcColor;
            desc.renderTargetBlend[i].dstBlend = blend.dstColor;
            desc.renderTargetBlend[i].blendOp = blend.colorOp;
            desc.renderTargetBlend[i].srcBlendAlpha = AlphaFactor(blend.srcAlpha);
            desc.renderTargetBlend[i].dstBlendAlpha = AlphaFactor(blend.dstAlpha);
            desc.renderTargetBlend[i].blendOpAlpha = blend.alphaOp;
            desc.renderTargetBlend[i].renderTargetWriteMask = blend.writeMask;
        }

        if (key.depthFormat != gpu::Format::UNKNOWN)
        {
            const gpu::DepthStencilState& depth = key.depthStencil;
            desc.depthTargetFormat = key.depthFormat;
            desc.depthEnabled = depth.depthEnabled;
            desc.depthWriteEnabled = depth.depthWrite;
            desc.depthFunction = depth.depthEnabled ? depth.depthFunction : RenderComparisonFunction::ALWAYS;
            desc.stencilEnabled = depth.stencilEnabled;
            desc.stencilReadMask = depth.stencilReadMask;
            desc.stencilWriteMask = depth.stencilWriteMask;
            desc.stencilReference = depth.stencilReference;
            desc.stencilFrontFace = depth.front;
            desc.stencilBackFace = depth.back;
        }

        RenderInputSlot slots[gpu::MaxVertexStreams];
        for (uint32_t i = 0; i < key.streamCount; i++)
            slots[i] = RenderInputSlot(i, key.strides[i],
                (key.perInstance >> i) & 1 ? RenderInputSlotClassification::PER_INSTANCE_DATA
                                           : RenderInputSlotClassification::PER_VERTEX_DATA);
        RenderInputElement elements[gpu::MaxVertexElements];
        for (uint32_t i = 0; i < key.inputCount; i++)
        {
            const gpu::VertexInput& input = key.inputs[i];
            // The translated shaders read locations 1-3 (normal, tangent, binormal) and 9 (blend indices) as uint4 and
            // every other input as float4. An integer format on a float input (the game's UBYTE4 PSIZE, location 16) is
            // converted by value by D3D12 and Metal; Vulkan needs the scaled format (the validation layer rejects the
            // pairing and MoltenVK fails the pipeline). The key keeps the guest's format: pipelines.bin and the baseline
            // were written with it.
            const bool uintInput = (input.location >= 1 && input.location <= 3) || input.location == 9;
            const RenderFormat format = !uintInput && input.format == RenderFormat::R8G8B8A8_UINT
                                            ? RenderFormat::R8G8B8A8_USCALED
                                            : input.format;
            elements[i] =
                RenderInputElement("ATTRIBUTE", input.location, input.location, format, input.stream, input.offset);
        }
        desc.inputSlots = slots;
        desc.inputSlotsCount = key.streamCount;
        desc.inputElements = elements;
        desc.inputElementsCount = key.inputCount;

        RenderSpecConstant specConstant(0, key.specConstants);
        desc.specConstants = &specConstant;
        desc.specConstantsCount = 1;

        desc.cacheKey = XXH3_64bits(&key, sizeof(key)); // D3D12's pipeline library (d3d12_pipeline_cache.cpp)
        std::unique_ptr<RenderPipeline> pipeline = g_context->device->createGraphicsPipeline(desc);
        if (pipeline == nullptr)
        {
            CheckDeviceLost();
            LogPipelineFailure(key);
        }
        return pipeline;
    }

    // --- Pipeline list --------------------------------------------------------------------------------------------------
    // A pipeline the system's shader cache does not have takes ~20 ms to build on Metal (first run, a changed shader
    // cache, an app bundle with its own cache), more from DXIL on D3D12, and the game asks for ~120 at once when a level
    // starts. The list is the built-in baseline (games/<game>/pipelines, made by touring the game:
    // docs/runtime/gpu/pipeline_cache.md),
    // merged with pipelines.bin, in ARKEYAN_SAVE_DIR or the app's data folder, where every pipeline the game uses that the
    // list lacks is appended. At startup, threads build the listed ones while the intro movies play; every loading screen
    // waits until they are all built (WaitForPipelineList), so only unlisted pipelines are built at draw time.

#if defined(ARKEYAN_SHADER_CACHE) // read and written by LoadPipelineList
    constexpr uint32_t PipelineListMagic = 0x50415353; // "SSAP"
    constexpr uint32_t PipelineListVersion = 1; // change with PipelineKey or CreatePipeline
#endif

    struct PipelineListHeader
    {
        uint32_t magic, version, recordSize;
    };

    struct PipelineRecord
    {
        PipelineKey key;
        uint64_t check; // XXH3 of the key: a torn or foreign record is skipped
    };
    // The baseline is made on a Mac and read by every platform: the layout must not depend on the compiler or the backend.
    static_assert(
        sizeof(PipelineRecord) == 832, "PipelineKey changed: bump PipelineListVersion, regenerate the baseline");

    struct PipelineList
    {
        std::ofstream file; // open for appending
        std::unordered_set<uint64_t>
            listed; // key hashes in the baseline or the file (under pipelineMutex after loading)
        std::vector<PipelineKey>
            keys; // to precompile: pipelines.bin's in the order the game first used them, then the baseline's
        std::atomic<size_t> next = 0; // next key a precompile thread takes
        std::atomic<size_t> built = 0; // keys done (built, failed, or taken by a draw)
        std::atomic<bool> stop = false;
        std::vector<std::thread> threads;
        std::atomic<uint32_t> running = 0;
        uint64_t start = 0;
        std::mutex waitMutex; // one loading wait at a time
        // Draw-time costs: pipelines built at draw time (not listed), and draws that waited for a listed one.
        std::atomic<uint32_t> drawBuilds = 0;
        uint32_t drawWaits = 0, drawSkips = 0;
        double drawBuildMs = 0, drawWaitMs = 0;
        std::atomic<bool> unsavedBuilds = false; // D3D12: pipelines built at draw time, not in pipelines.d3d12 yet
    } g_pipelineList;

#if defined(ARKEYAN_SHADER_CACHE)
    std::filesystem::path PipelineListPath()
    {
        std::string directory;
        if (const char* saves = arkeyanenv::Get("ARKEYAN_SAVE_DIR"))
        {
            directory = std::string(saves) + "/";
        }
        else if (std::filesystem::path game = datadir::Game(GameId()); !game.empty())
            directory = datadir::Text(game) + "/";
        if (directory.empty())
            return {};
        std::u8string path(directory.begin(), directory.end());
        return std::filesystem::path(path) / "pipelines.bin";
    }

    // Adds the valid records of a list in pipelines.bin's format; false if the header is not this version's.
    bool AddListedKeys(const uint8_t* data, size_t size)
    {
        PipelineListHeader header{};
        if (size >= sizeof(header))
            memcpy(&header, data, sizeof(header));
        if (header.magic != PipelineListMagic || header.version != PipelineListVersion ||
            header.recordSize != sizeof(PipelineRecord))
            return false;
        for (size_t offset = sizeof(header); offset + sizeof(PipelineRecord) <= size; offset += sizeof(PipelineRecord))
        {
            PipelineRecord record;
            memcpy(&record, data + offset, sizeof(record));
            uint64_t hash = XXH3_64bits(&record.key, sizeof(record.key));
            if (record.check == hash && g_pipelineList.listed.insert(hash).second)
                g_pipelineList.keys.push_back(record.key);
        }
        return true;
    }

    void LoadPipelineList()
    {
        std::filesystem::path path = PipelineListPath();
        if (!path.empty())
        {
            std::ifstream in(path, std::ios::binary);
            std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            if (AddListedKeys(data.data(), data.size()))
            {
                g_pipelineList.file.open(path, std::ios::binary | std::ios::app);
            }
            else
            {
                // Missing, or written by another version: start a new list.
                g_pipelineList.file.open(path, std::ios::binary | std::ios::trunc);
                PipelineListHeader header = { PipelineListMagic, PipelineListVersion,
                    uint32_t(sizeof(PipelineRecord)) };
                g_pipelineList.file.write(reinterpret_cast<const char*>(&header), sizeof(header));
                g_pipelineList.file.flush();
            }
        }
        size_t own = g_pipelineList.keys.size();

        // The baseline's keys pipelines.bin lacks; they are not written to it.
        size_t baseline = 0;
#if defined(ARKEYAN_SHADER_CACHE)
        if (const PipelineBaselineData compressed = PipelineBaseline(); compressed.size != 0)
        {
            unsigned long long size = ZSTD_getFrameContentSize(compressed.data, compressed.size);
            std::vector<uint8_t> data(
                size != ZSTD_CONTENTSIZE_ERROR && size != ZSTD_CONTENTSIZE_UNKNOWN ? size_t(size) : 0);
            if (data.empty() ||
                ZSTD_isError(ZSTD_decompress(data.data(), data.size(), compressed.data, compressed.size)) ||
                !AddListedKeys(data.data(), data.size()))
                fprintf(stderr,
                    "[gpu] pipeline list: the built-in baseline is not this version's (PipelineListVersion %u)\n",
                    PipelineListVersion);
            else
                baseline = (data.size() - sizeof(PipelineListHeader)) / sizeof(PipelineRecord);
        }
#endif
        fprintf(stderr, "[gpu] pipeline list: %zu pipelines (%zu from pipelines.bin, %zu more of the baseline's %zu)\n",
            g_pipelineList.keys.size(), own, g_pipelineList.keys.size() - own, baseline);
    }
#endif

    void AddToPipelineList(const PipelineKey& key, uint64_t hash)
    {
        if (!g_pipelineList.file.is_open() || !g_pipelineList.listed.insert(hash).second)
            return;
        PipelineRecord record{ key, hash };
        g_pipelineList.file.write(reinterpret_cast<const char*>(&record), sizeof(record));
        g_pipelineList.file.flush();
    }

    // Pipelines no list holds (the game's new render states, the object mask's) are built on threads of their own: a
    // draw whose pipeline is not built yet is skipped (or, for the mask, left out of it) rather than held up.
    struct BackgroundBuilds
    {
        struct Build
        {
            PipelineKey key;
            bool drawn; // a draw's, added to pipelines.bin
        };
        std::mutex mutex;
        std::condition_variable wake;
        std::vector<Build> queue;
        std::vector<std::thread> threads;
        bool stop = false;
    } g_backgroundBuilds;
    constexpr size_t BackgroundBuildThreads = 2;

    // The draws of a frame wait at most this long in all (a 30 FPS frame has room for it), then skip.
    gpu::PipelineWaitBudget g_pipelineWait(8'000'000);

    void BuildPipelinesInBackground()
    {
        for (;;)
        {
            BackgroundBuilds::Build build;
            {
                std::unique_lock lock(g_backgroundBuilds.mutex);
                g_backgroundBuilds.wake.wait(
                    lock, [] { return g_backgroundBuilds.stop || !g_backgroundBuilds.queue.empty(); });
                if (g_backgroundBuilds.stop)
                    return;
                build = g_backgroundBuilds.queue.back();
                g_backgroundBuilds.queue.pop_back();
            }
            uint64_t start = SDL_GetTicksNS();
            std::unique_ptr<RenderPipeline> pipeline = CreatePipeline(build.key);
            const uint64_t hash = XXH3_64bits(&build.key, sizeof(build.key));
            std::lock_guard lock(g_draw->pipelineMutex);
            if (build.drawn)
            {
                double ms = (SDL_GetTicksNS() - start) / 1e6;
                g_pipelineList.drawBuildMs += ms;
                fprintf(stderr,
                    "[gpu] pipeline built at draw time: %.1f ms (%u built at draw time, %.0f ms in all, %u draws "
                    "skipped while building)\n",
                    ms, ++g_pipelineList.drawBuilds, g_pipelineList.drawBuildMs, g_pipelineList.drawSkips);
                if (pipeline != nullptr)
                {
                    AddToPipelineList(build.key, hash);
                    g_pipelineList.unsavedBuilds = true;
                }
            }
            PipelineEntry& entry = g_draw->pipelines[hash];
            entry.pipeline = std::move(pipeline);
            entry.ready = true;
            g_draw->pipelineReady.notify_all();
        }
    }

    void BuildInBackground(const PipelineKey& key, bool drawn)
    {
        std::lock_guard lock(g_backgroundBuilds.mutex);
        g_backgroundBuilds.queue.push_back({ key, drawn });
        if (g_backgroundBuilds.threads.size() < BackgroundBuildThreads)
            g_backgroundBuilds.threads.emplace_back(BuildPipelinesInBackground);
        g_backgroundBuilds.wake.notify_one();
    }

    void StopBackgroundBuilds()
    {
        {
            std::lock_guard lock(g_backgroundBuilds.mutex);
            g_backgroundBuilds.stop = true;
            g_backgroundBuilds.queue.clear();
        }
        g_backgroundBuilds.wake.notify_all();
        for (std::thread& thread : g_backgroundBuilds.threads)
            thread.join();
        g_backgroundBuilds.threads.clear();
        g_backgroundBuilds.stop = false;
    }

    void StopPrecompiling()
    {
        StopBackgroundBuilds();
        g_pipelineList.stop = true;
        for (std::thread& thread : g_pipelineList.threads)
            thread.join();
        g_pipelineList.threads.clear();
    }

    // Builds listed keys until none is left; run by the precompile threads and by loading waits.
    void BuildListedPipelines()
    {
        for (;;)
        {
            size_t index = g_pipelineList.next++;
            if (g_pipelineList.stop || index >= g_pipelineList.keys.size())
                break;
            const PipelineKey& key = g_pipelineList.keys[index];
            std::unique_lock lock(g_draw->pipelineMutex);
            auto [it, inserted] = g_draw->pipelines.try_emplace(XXH3_64bits(&key, sizeof(key)));
            if (inserted)
            {
                PipelineEntry& entry = it->second; // references survive rehashing
                lock.unlock();
                std::unique_ptr<RenderPipeline> pipeline = CreatePipeline(key);
                lock.lock();
                entry.pipeline = std::move(pipeline);
                entry.ready = true;
            }
            // else: the game asked for it first and is building it.
            g_pipelineList.built++;
            g_draw->pipelineReady.notify_all();
        }
    }

#if defined(ARKEYAN_SHADER_CACHE)
    void PrecompilePipelines()
    {
        gpu::framestats::RegisterThread(gpu::framestats::Thread::Shaders, PlatformThreadCpuClock());
        BuildListedPipelines();
        if (--g_pipelineList.running == 0)
        {
            fprintf(stderr, "[gpu] pipeline list: %zu pipelines ready after %.0f ms%s\n", g_pipelineList.keys.size(),
                (SDL_GetTicksNS() - g_pipelineList.start) / 1e6,
                g_pipelineFailures != 0
                    ? (", " + std::to_string(g_pipelineFailures.load()) + " failed since the start").c_str()
                    : "");
#if defined(_WIN32)
            if (g_draw->dxil && !g_pipelineList.stop)
                D3D12SavePipelineLibrary(*g_context->device, "after the pipeline list");
#endif
        }
    }

    void StartPrecompiling()
    {
        if (g_pipelineList.keys.empty())
            return;
        uint32_t count = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u);
        g_pipelineList.start = SDL_GetTicksNS();
        g_pipelineList.running = count;
        for (uint32_t i = 0; i < count; i++)
            g_pipelineList.threads.emplace_back(PrecompilePipelines);
        // Before the device goes away at exit (the game never calls gpu::Shutdown).
        std::atexit(StopPrecompiling);
    }
#endif

    RenderPipeline* Pipeline(const gpu::DrawDesc& draw)
    {
        PipelineKey key = KeyOf(draw);
        uint64_t hash = XXH3_64bits(&key, sizeof(key));
        std::unique_lock lock(g_draw->pipelineMutex);
        auto [it, inserted] = g_draw->pipelines.try_emplace(hash);
        PipelineEntry& entry = it->second; // references survive rehashing
        if (inserted)
        {
            entry.background = true;
            BuildInBackground(key, true);
        }
        if (entry.ready)
            return entry.pipeline.get();
        uint64_t start = SDL_GetTicksNS();
        if (entry.background)
        {
            g_draw->pipelineReady.wait_for(
                lock, std::chrono::nanoseconds(g_pipelineWait.Left()), [&] { return entry.ready; });
            g_pipelineWait.Spend(SDL_GetTicksNS() - start);
            if (!entry.ready)
            {
                g_pipelineList.drawSkips++;
                return nullptr;
            }
            return entry.pipeline.get();
        }
        // Listed: being built by a precompile thread.
        g_draw->pipelineReady.wait(lock, [&] { return entry.ready; });
        double ms = (SDL_GetTicksNS() - start) / 1e6;
        g_pipelineList.drawWaits++;
        g_pipelineList.drawWaitMs += ms;
        fprintf(stderr, "[gpu] draw waited %.1f ms for a listed pipeline (%u waits, %.0f ms in all)\n", ms,
            g_pipelineList.drawWaits, g_pipelineList.drawWaitMs);
        return entry.pipeline.get();
    }

    // The replay of a draw into the object mask (DrawDesc::object): the draw's own vertex shader, vertices and
    // constants, our pixel shader writing the blend factor (the object's number / 255) into the R8 mask, the depth
    // tested ("or equal": the same depth passes) and not written, no stencil.
    PipelineKey ObjectKeyOf(const gpu::DrawDesc& draw)
    {
        PipelineKey key = KeyOf(draw);
        key.pixelShader = ObjectMaskShader;
        key.colorTargetCount = 1;
        memset(key.colorFormats, 0, sizeof(key.colorFormats));
        memset(key.blend, 0, sizeof(key.blend));
        key.colorFormats[0] = RenderFormat::R8_UNORM;
        key.blend[0].enabled = true;
        key.blend[0].srcColor = key.blend[0].srcAlpha = RenderBlend::BLEND_FACTOR;
        key.blend[0].dstColor = key.blend[0].dstAlpha = RenderBlend::ZERO;
        key.blend[0].colorOp = key.blend[0].alphaOp = RenderBlendOperation::ADD;
        key.blend[0].writeMask = uint8_t(RenderColorWriteEnable::RED);
        const RenderComparisonFunction test = key.depthStencil.depthFunction;
        memset(&key.depthStencil, 0, sizeof(key.depthStencil));
        key.depthStencil.depthEnabled = true;
        key.depthStencil.depthFunction = test == RenderComparisonFunction::LESS ? RenderComparisonFunction::LESS_EQUAL
                                         : test == RenderComparisonFunction::GREATER
                                             ? RenderComparisonFunction::GREATER_EQUAL
                                             : test;
        return key;
    }

    // The replay pipeline when it is built; else asks for it (BuildInBackground) and returns nullptr.
    RenderPipeline* ObjectPipeline(const gpu::DrawDesc& draw)
    {
        const PipelineKey key = ObjectKeyOf(draw);
        const uint64_t hash = XXH3_64bits(&key, sizeof(key));
        {
            std::lock_guard lock(g_draw->pipelineMutex);
            auto [it, inserted] = g_draw->pipelines.try_emplace(hash);
            if (!inserted)
                return it->second.ready ? it->second.pipeline.get() : nullptr;
        }
        BuildInBackground(key, false);
        return nullptr;
    }

    struct ObjectReplay
    {
        gpu::Texture* depth;
        uint32_t object;
        RenderPipeline* pipeline;
        PushConstants push;
        RenderDescriptorSet* constantsSet; // Vulkan
        RenderBufferReference roots[4];
        RenderVertexBufferView views[gpu::MaxVertexStreams];
        RenderInputSlot slots[gpu::MaxVertexStreams];
        uint32_t streamCount;
        bool indexed;
        RenderIndexBufferView index;
        uint32_t count, first;
        int32_t baseVertex;
        RenderViewport viewport;
        RenderRect scissor;
    };
    // This frame's (GPU thread); ReplayObjects draws and clears them, DrawFrameDone clears what is left.
    std::vector<ObjectReplay> g_objectReplays;
    constexpr size_t MaxObjectReplays = 256;

    // What the shaders are given to find an upload: its offset on Vulkan (gpu/constant_offsets.h), its address on Metal.
    uint64_t AddressOf(const RenderBuffer* buffer, uint64_t offset)
    {
        return g_draw->constantOffsets ? offset : buffer->getDeviceAddress() + offset;
    }

    // Copies `size` bytes into this frame's upload memory and returns where they went (no buffer: the driver refused it,
    // the draw is left out).
    RenderBufferReference Upload(const void* data, uint64_t size, uint64_t alignment, uint64_t* address = nullptr)
    {
        RenderBuffer* buffer;
        uint64_t offset = AllocateStaging(std::max<uint64_t>(size, 4), buffer, alignment);
        uint8_t* mapped = StagingMemory();
        if (mapped == nullptr)
        {
            CheckDeviceLost();
            return {};
        }
        memcpy(mapped + offset, data, size);
        if (address != nullptr)
            *address = AddressOf(buffer, offset);
        return buffer->at(offset);
    }

    // A group's hash as it enters gpu::Draw's mirror hash: its index mixed in, so equal groups at two places do not
    // cancel each other.
    uint64_t MixGroupHash(uint64_t hash, uint32_t group)
    {
        uint64_t value = (hash + group * 0x9E3779B97F4A7C15ull) * 0xC2B2AE3D27D4EB4Full;
        return value ^ (value >> 29);
    }

    uint32_t SwapConstant(uint32_t value)
    {
#if defined(_MSC_VER) && !defined(__clang__)
        return _byteswap_ulong(value);
#else
        return __builtin_bswap32(value);
#endif
    }

    // Both 4 KB float constant banks, byte-swapped, deduplicated within the frame: most draws of a pass share them.
    std::unordered_map<uint64_t, RenderBufferReference> g_frameConstants;
    // The last upload and its id (DrawDesc::guestConstantsId): consecutive draws with the same id skip the hash.
    uint64_t g_lastConstantsId;
    RenderBufferReference g_lastConstants;

    RenderBufferReference UploadConstants(const void* guest, uint64_t id, uint64_t given, uint64_t* address)
    {
        constexpr uint64_t Size = 2 * gpu::FloatConstantCount * 16;
        if (id != 0 && id == g_lastConstantsId)
        {
            *address = AddressOf(g_lastConstants.ref, g_lastConstants.offset);
            return g_lastConstants;
        }
        g_lastConstantsId = id;
        uint64_t hash = given != 0 ? given : XXH3_64bits(guest, Size);
        auto it = g_frameConstants.find(hash);
        if (it != g_frameConstants.end())
        {
            *address = AddressOf(it->second.ref, it->second.offset);
            g_lastConstants = it->second;
            return it->second;
        }

        RenderBuffer* buffer;
        uint64_t offset = AllocateStaging(Size, buffer, ConstantAlignment);
        uint8_t* mapped = StagingMemory();
        if (mapped == nullptr)
        {
            CheckDeviceLost();
            g_lastConstantsId = 0;
            return {};
        }
        auto* destination = reinterpret_cast<uint32_t*>(mapped + offset);
        auto* source = static_cast<const uint32_t*>(guest);
        for (uint32_t i = 0; i < 2 * gpu::FloatConstantCount * 4; i++)
            destination[i] = SwapConstant(source[i]);

        RenderBufferReference reference = buffer->at(offset);
        *address = AddressOf(buffer, offset);
        g_frameConstants.emplace(hash, reference);
        g_lastConstants = reference;
        return reference;
    }

    // Removes cached objects that refer to a texture about to be destroyed.
    void ForgetTexture(gpu::Texture* texture)
    {
        // Framebuffers are keyed by texture pointers: drop them all rather than risk a stale one for a reused address.
        g_draw->framebuffers.clear();
        g_draw->depthSets.erase(texture);
        uint32_t heap = HeapOf(*texture);
        auto release = [&](uint32_t slot) {
            g_draw->heaps[heap]->setTexture(slot, g_draw->placeholders[heap]->texture.get(),
                RenderTextureLayout::SHADER_READ,
                heap == TextureCubeHeap ? g_draw->placeholderCubeView.get() : nullptr);
            g_draw->textureSlots[heap].free.push_back(slot);
        };
        if (texture->heapIndex != 0)
            release(texture->heapIndex);
        for (const gpu::Texture::SwizzledView& view : texture->swizzledViews)
            release(view.heapIndex);
    }

    std::vector<gpu::Texture*> g_pendingDestroy;
}

namespace
{
    void RecordCopy(gpu::Texture* destination, uint32_t x, uint32_t y, gpu::Texture* source,
        const plume::RenderRect& region, uint32_t slice)
    {
        RenderCommandList& list = Record();
        Transition(list, *source, RenderTextureLayout::COPY_SOURCE, RenderBarrierStage::COPY);
        // A second copy into an image already in COPY_DEST (the game resolves several times into one texture) is a
        // write-after-write hazard Vulkan wants a barrier for; the layout is unchanged, so Transition adds none.
        if (destination->layout == RenderTextureLayout::COPY_DEST &&
            g_context->renderInterface->getCapabilities().shaderFormat == RenderShaderFormat::SPIRV)
            list.barriers(RenderBarrierStage::COPY,
                RenderTextureBarrier(destination->texture.get(), RenderTextureLayout::COPY_DEST));
        Transition(list, *destination, RenderTextureLayout::COPY_DEST, RenderBarrierStage::COPY);
        RenderBox box(region.left, region.top, region.right, region.bottom);
        list.copyTextureRegion(RenderTextureCopyLocation::Subresource(destination->texture.get(), 0, slice),
            RenderTextureCopyLocation::Subresource(source->texture.get(), 0, 0), x, y, 0, &box);
    }

    // Resolves of a whole target into the corner of a texture wait until something reads the texture or writes the
    // target (docs/runtime/gpu/renderer_threads.md, "The deferred resolve copy"): a whole clear of the target then
    // gives the texture the target's storage instead of a copy, and a second resolve into the texture drops the first.
    // ARKEYAN_RESOLVE_DEFER=0: every copy at once.
    struct PendingCopy
    {
        gpu::Texture* destination;
        gpu::Texture* source;
    };
    std::vector<PendingCopy> g_pendingCopies;
    const bool g_deferCopies = [] {
        const char* value = arkeyanenv::Get("ARKEYAN_RESOLVE_DEFER");
        return value == nullptr || value[0] != '0';
    }();
    struct CopyStats
    {
        uint64_t deferred, recorded, swapped, dropped;
    } g_copyStats;

    void RecordPending(size_t index)
    {
        const PendingCopy copy = g_pendingCopies[index];
        g_pendingCopies.erase(g_pendingCopies.begin() + std::ptrdiff_t(index));
        RecordCopy(copy.destination, 0, 0, copy.source,
            plume::RenderRect(0, 0, int32_t(copy.source->desc.width), int32_t(copy.source->desc.height)), 0);
        g_copyStats.recorded++;
    }

    bool SameStorageShape(const gpu::TextureDesc& a, const gpu::TextureDesc& b)
    {
        return a.width == b.width && a.height == b.height && a.depth == b.depth && a.mipLevels == b.mipLevels &&
               a.arraySize == b.arraySize && a.format == b.format && a.usage == b.usage && a.cube == b.cube;
    }

    // The heap slots and views follow their storage, so draws already recorded keep reading what they bound.
    void SwapStorage(gpu::Texture* a, gpu::Texture* b)
    {
        std::swap(a->texture, b->texture);
        std::swap(a->layout, b->layout);
        std::swap(a->heapIndex, b->heapIndex);
        std::swap(a->swizzledViews, b->swizzledViews);
    }

    // Before a draw: the copies whose texture it reads or whose target it writes.
    void SettleForDraw(const gpu::DrawDesc& draw)
    {
        auto uses = [&](const gpu::Texture* texture, bool asSource) {
            for (uint32_t i = 0; i < draw.colorTargetCount; i++)
                if (draw.colorTargets[i] == texture)
                    return true;
            if (draw.depthTarget == texture)
                return true;
            if (asSource)
                return false;
            for (const gpu::Texture* bound : draw.textures)
                if (bound == texture)
                    return true;
            for (const gpu::Texture* bound : draw.vertexTextures)
                if (bound == texture)
                    return true;
            return false;
        };
        for (size_t i = 0; i < g_pendingCopies.size();)
            if (uses(g_pendingCopies[i].source, true) || uses(g_pendingCopies[i].destination, false))
                RecordPending(i);
            else
                i++;
    }
}

void gpu::detail::AddDescriptorHeaps(RenderPipelineLayoutBuilder& layout)
{
    layout.addDescriptorSet(HeapBuilder(Texture2DHeap));
    layout.addDescriptorSet(HeapBuilder(SamplerHeap));
}

void gpu::detail::BindDescriptorHeaps(RenderCommandList& list)
{
    list.setGraphicsDescriptorSet(Draws().heaps[Texture2DHeap].get(), 0);
    list.setGraphicsDescriptorSet(Draws().heaps[SamplerHeap].get(), 1);
}

uint32_t gpu::detail::HeapSlot(gpu::Texture* texture)
{
    Draws();
    return TextureSlot(texture, {});
}

uint32_t gpu::detail::HeapSlot(const gpu::SamplerState& sampler)
{
    Draws();
    return SamplerSlot(sampler);
}

void gpu::detail::SettleCopies(const gpu::Texture* texture)
{
    for (size_t i = 0; i < g_pendingCopies.size();)
        if (texture == nullptr || g_pendingCopies[i].destination == texture || g_pendingCopies[i].source == texture)
            RecordPending(i);
        else
            i++;
}

void gpu::detail::DrawInit() { Draws(); }

void gpu::detail::DrawShutdown()
{
    StopPrecompiling();
    // Textures destroyed since the last frame are still queued: free them while the device exists. Left queued, the
    // next Init's first frame deleted them against a destroyed device (a texture destructor locks the device's mutex:
    // std::terminate, about 1 test run in 6).
    g_pendingCopies.clear(); // their textures go with the device
    for (Texture* texture : g_pendingDestroy)
    {
        if (g_draw != nullptr)
            ForgetTexture(texture);
        GxForgetTexture(texture);
        PicaForgetTexture(texture);
        delete texture;
    }
    g_pendingDestroy.clear();
}

bool gpu::detail::DrawHasPendingDestroys() { return !g_pendingDestroy.empty(); }

void gpu::detail::DrawFrameDone()
{
    g_objectReplays.clear();
    g_frameConstants.clear();
    g_lastConstantsId = 0;
    g_pipelineWait.NewFrame();
    // ARKEYAN_RENDER_STATS=1: the deferred resolve copies, every 600 frames.
    static const bool statsOn = arkeyanenv::Get("ARKEYAN_RENDER_STATS") != nullptr;
    static uint32_t frames;
    if (statsOn && ++frames % 600 == 0)
    {
        fprintf(stderr,
            "[gpu] resolve copies, per frame over 600: %.1f deferred, %.1f copied, %.1f by a storage swap, %.1f "
            "dropped (replaced unread)\n",
            g_copyStats.deferred / 600.0, g_copyStats.recorded / 600.0, g_copyStats.swapped / 600.0,
            g_copyStats.dropped / 600.0);
        g_copyStats = {};
    }
#if defined(_WIN32)
    // D3D12: keep pipelines built at draw time for the next run, at most every 30 s, off the render thread.
    static uint64_t lastSave = 0;
    uint64_t now = SDL_GetTicksNS();
    if (g_draw != nullptr && g_draw->dxil && g_pipelineList.unsavedBuilds && g_pipelineList.running == 0 &&
        now - lastSave > 30'000'000'000ull)
    {
        g_pipelineList.unsavedBuilds = false;
        lastSave = now;
        std::thread([] { D3D12SavePipelineLibrary(*g_context->device, "after draw-time builds"); }).detach();
    }
#endif
    for (Texture* texture : g_pendingDestroy)
    {
        if (g_draw != nullptr)
            ForgetTexture(texture);
        GxForgetTexture(texture);
        PicaForgetTexture(texture);
        delete texture;
    }
    g_pendingDestroy.clear();
}

namespace gpu::detail
{
    // DestroyTexture defers here: the frame being recorded may still use the texture.
    void DeferDestroy(gpu::Texture* texture)
    {
        SettleCopies(texture);
        g_pendingDestroy.push_back(texture);
    }
}

const gpu::XenosShader* gpu::FindXenosShader(uint64_t hash)
{
    // Not under g_mutex: producers call it for every draw while the GPU thread records (Shader has its own lock).
    if (g_context == nullptr)
        return nullptr;
    Draws();
    return Shader(hash);
}

void gpu::WaitForPipelineList(const char* reason)
{
    {
        std::lock_guard lock(g_mutex);
        if (g_context == nullptr)
            return;
        Draws(); // loads the list and starts the precompile threads
    }
    std::lock_guard wait(g_pipelineList.waitMutex);
    size_t count = g_pipelineList.keys.size();
    if (g_pipelineList.built == count)
    {
        // One line per level load: the draw-time builds so far, so a tour counts them per level.
        fprintf(stderr, "[gpu] loading (%s): the %zu listed pipelines are built; %u built at draw time so far\n",
            reason, count, g_pipelineList.drawBuilds.load());
        return;
    }

    // Build on this thread too and, while loading, on more threads than in the background.
    uint64_t start = SDL_GetTicksNS();
    size_t before = g_pipelineList.built;
    uint32_t helpers = std::clamp(std::thread::hardware_concurrency(), 2u, 16u) - 1;
    helpers -= std::min(helpers, g_pipelineList.running.load());
    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < helpers; i++)
        threads.emplace_back(BuildListedPipelines);
    BuildListedPipelines();
    for (std::thread& thread : threads)
        thread.join();
    // The last ones may still be on the background threads.
    std::unique_lock lock(g_draw->pipelineMutex);
    g_draw->pipelineReady.wait(lock, [&] { return g_pipelineList.built == count || g_pipelineList.stop; });
    fprintf(stderr, "[gpu] loading (%s) waited %.0f ms for %zu of the %zu listed pipelines (%u extra threads)\n",
        reason, (SDL_GetTicksNS() - start) / 1e6, count - before, count, helpers);
}

namespace
{
    // What a draw uses of its description (gpu::DrawDesc, "kept last").
    void CopyUsed(gpu::DrawDesc& to, const gpu::DrawDesc& from)
    {
        memcpy(&to, &from, offsetof(gpu::DrawDesc, inputs));
        std::copy_n(from.inputs, from.inputCount, to.inputs);
        std::copy_n(from.streams, from.streamCount, to.streams);
        for (uint32_t i = 0; i < gpu::MaxSamplers; i++)
            if (from.textures[i] != nullptr)
                to.samplers[i] = from.samplers[i];
        for (uint32_t i = 0; i < gpu::MaxVertexSamplers; i++)
            if (from.vertexTextures[i] != nullptr)
                to.vertexSamplers[i] = from.vertexSamplers[i];
    }
}

void gpu::Draw(const DrawDesc& draw)
{
    ProducerLock producer;
    if (!WorkerRunning())
    {
        DrawNow(draw);
        return;
    }
    // A copy for the GPU thread, with the data the draw points at (valid only until the caller's next draw). Guest
    // constants go to the GPU thread's own copy, as the groups of 16 registers that changed since the last draw.
    static std::array<uint32_t, 2 * FloatConstantCount * 4> mirror; // the GPU thread's copy
    // The GPU thread's hash of `mirror`: the XOR of each group's hash mixed with its index, updated as groups change.
    static std::array<uint64_t, 2 * FloatConstantCount / 4> groupHashes;
    static uint64_t mirrorHash = [] {
        uint64_t hash = 0;
        for (uint32_t group = 0; group < 2 * FloatConstantCount / 4; group++)
            hash ^= MixGroupHash(0, group);
        return hash;
    }();
    static std::array<uint32_t, 2 * FloatConstantCount / 4> sentVersions;
    static bool versionsSent;
    static uint64_t constantsId;
    auto copy = static_cast<DrawDesc*>(FrameAllocate(sizeof(DrawDesc), alignof(DrawDesc)));
    CopyUsed(*copy, draw);
    for (uint32_t i = 0; i < draw.streamCount; i++)
        if (draw.streams[i].converted.buffer == nullptr)
            copy->streams[i].data = FrameCopy(draw.streams[i].data, draw.streams[i].size);
    if (draw.indicesConverted.buffer == nullptr)
        copy->indices = FrameCopy(draw.indices, draw.indexBytes);
    copy->vertexConstants = static_cast<const float*>(FrameCopy(draw.vertexConstants, FloatConstantCount * 16));
    copy->pixelConstants = static_cast<const float*>(FrameCopy(draw.pixelConstants, FloatConstantCount * 16));
    copy->pulledVertices = static_cast<const float*>(FrameCopy(draw.pulledVertices, uint64_t(draw.pulledCount) * 16));
    copy->guestConstantGroups = nullptr;
    if (draw.guestConstants != nullptr)
    {
        constexpr uint32_t Groups = 2 * FloatConstantCount / 4, GroupWords = 16;
        uint8_t changed[Groups];
        uint32_t count = 0;
        const bool all = draw.guestConstantGroups == nullptr || !versionsSent;
        // A few groups change a draw: blocks of 4 versions compared at once skip the rest.
        for (uint32_t block = 0; block < Groups; block += 4)
            if (all || memcmp(&sentVersions[block], &draw.guestConstantGroups[block], 16) != 0)
                for (uint32_t group = block; group < block + 4; group++)
                    if (all || sentVersions[group] != draw.guestConstantGroups[group])
                        changed[count++] = uint8_t(group);
        if (count != 0)
        {
            auto source = static_cast<const uint32_t*>(draw.guestConstants);
            auto words = static_cast<uint32_t*>(FrameAllocate(count * GroupWords * 4, 16));
            for (uint32_t i = 0; i < count; i++)
                memcpy(words + i * GroupWords, source + changed[i] * GroupWords, GroupWords * 4);
            auto groups = static_cast<uint8_t*>(FrameAllocate(count, 1));
            memcpy(groups, changed, count);
            Enqueue([words, groups, count] {
                for (uint32_t i = 0; i < count; i++)
                {
                    const uint32_t group = groups[i];
                    memcpy(mirror.data() + group * GroupWords, words + i * GroupWords, GroupWords * 4);
                    const uint64_t hash = XXH3_64bits(words + i * GroupWords, GroupWords * 4);
                    mirrorHash ^= MixGroupHash(groupHashes[group], group) ^ MixGroupHash(hash, group);
                    groupHashes[group] = hash;
                }
            });
            versionsSent = draw.guestConstantGroups != nullptr;
            if (versionsSent)
                memcpy(sentVersions.data(), draw.guestConstantGroups, sizeof(sentVersions));
            constantsId++;
        }
        copy->guestConstants = mirror.data();
        copy->guestConstantsId = constantsId;
        Enqueue([copy] {
            copy->guestConstantsHash = mirrorHash | 1; // 0 means "not given"
            DrawNow(*copy);
        });
        return;
    }
    Enqueue([copy] { DrawNow(*copy); });
}

void gpu::detail::DrawNow(const DrawDesc& draw)
{
    std::lock_guard lock(g_mutex);
    if (DeviceLost())
        return;
    // The perf log's draw time (gpu.cpp LogPerf).
    struct Timer
    {
        const uint32_t weight = gpu::DrawTimeWeight(ConsumerFrame());
        const uint64_t start = weight != 0 ? PlatformNowNs() : 0;
        ~Timer()
        {
            if (weight != 0)
                g_context->perf.drawNs += (PlatformNowNs() - start) * weight;
            g_context->perf.draws++;
        }
    } timer;
    DrawContext& d = Draws();
    if (draw.vertexShader == nullptr || draw.colorTargetCount + (draw.depthTarget != nullptr) == 0)
        return;
    if (!std::all_of(draw.colorTargets, draw.colorTargets + draw.colorTargetCount, Made) ||
        (draw.depthTarget != nullptr && !Made(draw.depthTarget)))
        return;

    RenderPipeline* pipeline = Pipeline(draw);
    if (pipeline == nullptr)
        return;
    if (!g_pendingCopies.empty())
        SettleForDraw(draw);

    // Send the frame so far to the GPU where a render pass ends anyway (or, in a long pass, every MaxFlushDraws
    // draws), so the GPU works while the rest of the frame is recorded.
    RenderFramebuffer* framebuffer = Framebuffer(draw.colorTargets, draw.colorTargetCount, draw.depthTarget);
    if (g_context->recording &&
        ((framebuffer != g_context->boundFramebuffer && g_context->drawsSinceFlush >= FlushDraws) ||
            g_context->drawsSinceFlush >= MaxFlushDraws))
        Flush();
    RenderCommandList& list = Record();
    g_context->drawsSinceFlush++;

    SharedConstants shared{};
    for (uint32_t i = 0; i < MaxSamplers; i++)
    {
        // Slots without a texture sample the black placeholder, whatever the sampler: they keep sampler 0.
        Texture* texture = draw.textures[i];
        if (texture == nullptr)
            continue;
        shared.sampler[i] = SamplerSlotOf(i, draw.samplers[i]);
        Transition(list, *texture, RenderTextureLayout::SHADER_READ, RenderBarrierStage::GRAPHICS);
        uint32_t slot = TextureSlot(texture, draw.swizzles[i]);
        switch (HeapOf(*texture))
        {
        case Texture2DHeap: shared.texture2D[i] = slot; break;
        case Texture3DHeap: shared.texture3D[i] = slot; break;
        default: shared.textureCube[i] = slot; break;
        }
    }
    for (uint32_t i = 0; i < MaxVertexSamplers; i++)
    {
        Texture* texture = draw.vertexTextures[i];
        if (texture == nullptr)
            continue;
        shared.vertexSampler[i] = SamplerSlotOf(MaxSamplers + i, draw.vertexSamplers[i]);
        Transition(list, *texture, RenderTextureLayout::SHADER_READ, RenderBarrierStage::GRAPHICS);
        shared.vertexTexture2D[i] = TextureSlot(texture, draw.vertexSwizzles[i]);
    }
    shared.booleans = draw.booleans;
    shared.swappedTexcoords = draw.swappedTexcoords;
    shared.halfPixelOffset[0] = draw.halfPixelOffset[0];
    shared.halfPixelOffset[1] = draw.halfPixelOffset[1];
    shared.alphaThreshold = draw.alphaThreshold;
    shared.paramGen = draw.paramGen;
    shared.positionScale[0] = draw.positionScale[0];
    shared.positionScale[1] = draw.positionScale[1];
    shared.resolutionScale = draw.resolutionScale;
    shared.scaledTextures = draw.scaledTextures;
    shared.mipBias = draw.mipBias;
    shared.targetClamps = draw.targetClamps;
    shared.edgeSnap[0] = draw.edgeSnap[0];
    shared.edgeSnap[1] = draw.edgeSnap[1];
    shared.pointScale[0] = draw.viewport.width != 0.0f ? 1.0f / std::fabs(draw.viewport.width) : 0.0f;
    shared.pointScale[1] = draw.viewport.height != 0.0f ? 1.0f / std::fabs(draw.viewport.height) : 0.0f;

    for (uint32_t i = 0; i < draw.colorTargetCount; i++)
        Transition(list, *draw.colorTargets[i], RenderTextureLayout::COLOR_WRITE, RenderBarrierStage::GRAPHICS);
    if (draw.depthTarget != nullptr)
        Transition(list, *draw.depthTarget, RenderTextureLayout::DEPTH_WRITE, RenderBarrierStage::GRAPHICS);

    PushConstants push;
    RenderBufferReference vertexConstants, pixelConstants, pulledVertices, sharedConstants;
    RenderDescriptorSet* constantsSet = nullptr;
    for (uint32_t attempt = 0;; attempt++)
    {
        if (draw.guestConstants != nullptr)
        {
            vertexConstants = pixelConstants = UploadConstants(
                draw.guestConstants, draw.guestConstantsId, draw.guestConstantsHash, &push.vertexShaderConstants);
            pixelConstants.offset += FloatConstantCount * 16;
            push.pixelShaderConstants = push.vertexShaderConstants + FloatConstantCount * 16;
        }
        else
        {
            vertexConstants =
                Upload(draw.vertexConstants, FloatConstantCount * 16, ConstantAlignment, &push.vertexShaderConstants);
            pixelConstants =
                Upload(draw.pixelConstants, FloatConstantCount * 16, ConstantAlignment, &push.pixelShaderConstants);
        }
        if (draw.pulledCount != 0)
        {
            pulledVertices = Upload(draw.pulledVertices, uint64_t(draw.pulledCount) * 16, 16, &shared.pulledVertices);
            shared.pulledCount = draw.pulledCount;
        }
        sharedConstants = Upload(&shared, sizeof(shared), ConstantAlignment, &push.sharedConstants);
        if (!d.constantOffsets)
            break;
        constantsSet = StagingSet();
        const constantoffsets::Block blocks[] = { { vertexConstants.ref, vertexConstants.offset,
                                                      FloatConstantCount * 16 },
            { pixelConstants.ref, pixelConstants.offset, FloatConstantCount * 16 },
            { draw.pulledCount != 0 ? pulledVertices.ref : nullptr, pulledVertices.offset,
                uint64_t(draw.pulledCount) * 16 },
            { sharedConstants.ref, sharedConstants.offset, sizeof(shared) } };
        // The upload buffer grew between two of these uploads (or a cached bank is in an older one), or they lie past
        // its descriptor's range: once more, all in a new buffer. A third try never comes unless one draw outgrows it.
        if (constantoffsets::Together(blocks, constantoffsets::Range) || attempt == 2)
            break;
        g_frameConstants.clear();
        g_lastConstantsId = 0;
        RenewStaging();
    }

    if (vertexConstants.ref == nullptr || pixelConstants.ref == nullptr || sharedConstants.ref == nullptr ||
        (draw.pulledCount != 0 && pulledVertices.ref == nullptr))
        return;
    const bool indexed = draw.indices != nullptr || draw.indicesConverted.buffer != nullptr;
    if (!indexed && draw.indexBytes != 0)
        return; // no memory for them (gpu::CacheIndices)

    RenderVertexBufferView views[MaxVertexStreams];
    RenderInputSlot slots[MaxVertexStreams];
    for (uint32_t i = 0; i < draw.streamCount; i++)
    {
        const VertexStream& stream = draw.streams[i];
        // No data either: the vertex cache (gpu::CacheVertices) got no memory for it.
        RenderBufferReference buffer = stream.converted.buffer != nullptr
                                           ? stream.converted.buffer->at(stream.converted.offset)
                                       : stream.data != nullptr ? Upload(stream.data, stream.size, 16)
                                                                : RenderBufferReference();
        if (buffer.ref == nullptr && stream.size != 0)
            return;
        views[i] = RenderVertexBufferView(buffer, stream.size);
        slots[i] = InputSlot(draw, i);
    }

    // Without pulled vertices the shaders read none: any valid address does.
    const RenderBufferReference roots[4] = { vertexConstants, pixelConstants, sharedConstants,
        draw.pulledCount != 0 ? pulledVertices : sharedConstants };
    SetFramebuffer(list, framebuffer);
    if (d.dxil)
    {
        // D3D12: only what changed since the last draw of this command list. Setting the root signature unbinds every
        // root argument, so it is set once per command list with the descriptor heaps.
        Context::BoundGraphics& bound = g_context->bound;
        if (!bound.valid)
        {
            list.setGraphicsPipelineLayout(d.layout.get());
            for (uint32_t heap = 0; heap < 4; heap++)
                list.setGraphicsDescriptorSet(d.heaps[heap].get(), heap);
            bound = {};
            bound.valid = true;
        }
        if (bound.pipeline != pipeline)
        {
            list.setPipeline(pipeline);
            bound.pipeline = pipeline;
        }
        const plume::RenderViewport &boundViewport = bound.viewport, &viewport = draw.viewport;
        if (!bound.hasViewport || !SameBits(boundViewport.x, viewport.x) || !SameBits(boundViewport.y, viewport.y) ||
            !SameBits(boundViewport.width, viewport.width) || !SameBits(boundViewport.height, viewport.height) ||
            !SameBits(boundViewport.minDepth, viewport.minDepth) ||
            !SameBits(boundViewport.maxDepth, viewport.maxDepth))
            list.setViewports(draw.viewport);
        if (!bound.hasViewport || memcmp(&bound.scissor, &draw.scissor, sizeof(draw.scissor)) != 0)
            list.setScissors(draw.scissor);
        if (!bound.hasViewport || !SameBits(bound.blendFactor[0], draw.blendFactor[0]) ||
            !SameBits(bound.blendFactor[1], draw.blendFactor[1]) ||
            !SameBits(bound.blendFactor[2], draw.blendFactor[2]) ||
            !SameBits(bound.blendFactor[3], draw.blendFactor[3]))
            list.setBlendFactor(draw.blendFactor);
        bound.hasViewport = true;
        bound.viewport = draw.viewport;
        bound.scissor = draw.scissor;
        memcpy(bound.blendFactor, draw.blendFactor, sizeof(bound.blendFactor));
        for (uint32_t i = 0; i < 4; i++)
        {
            if (bound.roots[i].ref == roots[i].ref && bound.roots[i].offset == roots[i].offset)
                continue;
            list.setGraphicsRootDescriptor(roots[i], i);
            bound.roots[i] = roots[i];
        }
    }
    else
    {
        list.setViewports(draw.viewport);
        list.setScissors(draw.scissor);
        list.setBlendFactor(draw.blendFactor);
        list.setGraphicsPipelineLayout(d.layout.get());
        list.setPipeline(pipeline);
        for (uint32_t heap = 0; heap < 4; heap++)
            list.setGraphicsDescriptorSet(d.heaps[heap].get(), heap);
        if (constantsSet != nullptr)
            list.setGraphicsDescriptorSet(constantsSet, 4);
        list.setGraphicsPushConstants(0, &push);
    }
    if (draw.streamCount != 0)
        list.setVertexBuffers(0, views, draw.streamCount, slots);

    RenderIndexBufferView index;
    if (indexed)
    {
        RenderBufferReference buffer = draw.indicesConverted.buffer != nullptr
                                           ? draw.indicesConverted.buffer->at(draw.indicesConverted.offset)
                                           : Upload(draw.indices, draw.indexBytes, 16);
        if (buffer.ref == nullptr)
            return;
        index = RenderIndexBufferView(
            buffer, draw.indexBytes, draw.indices32 ? RenderFormat::R32_UINT : RenderFormat::R16_UINT);
        list.setIndexBuffer(&index);
        list.drawIndexedInstanced(draw.count, 1, draw.first, draw.baseVertex, 0);
    }
    else
    {
        list.drawInstanced(draw.count, 1, draw.first, 0);
    }

    // Upscaling's object mask: kept to be drawn again at the upscale (ReplayObjects), with the same uploads.
    if (draw.object != 0 && draw.depthTarget != nullptr && g_objectReplays.size() < MaxObjectReplays)
        if (RenderPipeline* replay = ObjectPipeline(draw))
        {
            if (g_objectReplays.capacity() == 0)
                g_objectReplays.reserve(MaxObjectReplays);
            ObjectReplay& r = g_objectReplays.emplace_back();
            r.depth = draw.depthTarget;
            r.object = draw.object;
            r.pipeline = replay;
            r.push = push;
            r.constantsSet = constantsSet;
            std::copy(std::begin(roots), std::end(roots), r.roots);
            std::copy(views, views + draw.streamCount, r.views);
            std::copy(slots, slots + draw.streamCount, r.slots);
            r.streamCount = draw.streamCount;
            r.indexed = indexed;
            r.index = index;
            r.count = draw.count, r.first = draw.first, r.baseVertex = draw.baseVertex;
            r.viewport = draw.viewport;
            r.scissor = draw.scissor;
        }
}

uint32_t gpu::detail::ReplayObjects(Texture* depth, Texture* mask)
{
    DrawContext& d = Draws();
    RenderCommandList& list = Record();
    Transition(list, *mask, RenderTextureLayout::COLOR_WRITE, RenderBarrierStage::GRAPHICS);
    Transition(list, *depth, RenderTextureLayout::DEPTH_WRITE, RenderBarrierStage::GRAPHICS);
    SetFramebuffer(list, Framebuffer(&mask, 1, depth));
    list.clearColor(0, RenderColor(0.0f, 0.0f, 0.0f, 0.0f));
    uint32_t drawn = 0;
    for (const ObjectReplay& r : g_objectReplays)
    {
        if (r.depth != depth)
            continue;
        if (drawn++ == 0)
        {
            list.setGraphicsPipelineLayout(d.layout.get());
            for (uint32_t heap = 0; heap < 4; heap++)
                list.setGraphicsDescriptorSet(d.heaps[heap].get(), heap);
        }
        list.setPipeline(r.pipeline);
        list.setViewports(r.viewport);
        list.setScissors(r.scissor);
        const float number = float(r.object) / 255.0f;
        const float factor[4] = { number, number, number, number };
        list.setBlendFactor(factor);
        if (d.dxil)
            for (uint32_t i = 0; i < 4; i++)
                list.setGraphicsRootDescriptor(r.roots[i], i);
        else
        {
            if (r.constantsSet != nullptr)
                list.setGraphicsDescriptorSet(r.constantsSet, 4);
            list.setGraphicsPushConstants(0, &r.push);
        }
        if (r.streamCount != 0)
            list.setVertexBuffers(0, r.views, r.streamCount, r.slots);
        if (r.indexed)
        {
            list.setIndexBuffer(&r.index);
            list.drawIndexedInstanced(r.count, 1, r.first, r.baseVertex, 0);
        }
        else
            list.drawInstanced(r.count, 1, r.first, 0);
    }
    g_objectReplays.clear();
    g_context->bound = {}; // D3D12: the next draw binds everything again
    return drawn;
}

void gpu::ClearColor(Texture* target, const float rgba[4], const plume::RenderRect* rect)
{
    ProducerLock producer;
    std::array<float, 4> color{ rgba[0], rgba[1], rgba[2], rgba[3] };
    bool hasRect = rect != nullptr;
    plume::RenderRect area = hasRect ? *rect : plume::RenderRect();
    Enqueue([=] { ClearColorNow(target, color.data(), hasRect ? &area : nullptr); });
}

void gpu::detail::ClearColorNow(Texture* target, const float rgba[4], const plume::RenderRect* rect)
{
    std::lock_guard lock(g_mutex);
    if (DeviceLost() || !Made(target))
        return;
    Draws();
    for (size_t i = 0; i < g_pendingCopies.size();)
    {
        PendingCopy& pending = g_pendingCopies[i];
        if (rect == nullptr && pending.source == target &&
            SameStorageShape(pending.destination->desc, pending.source->desc))
        {
            // The target's content survives only in the texture: hand it over instead of copying.
            SwapStorage(pending.destination, pending.source);
            g_pendingCopies.erase(g_pendingCopies.begin() + std::ptrdiff_t(i));
            g_copyStats.swapped++;
        }
        else if (rect == nullptr && pending.destination == target)
        {
            g_pendingCopies.erase(g_pendingCopies.begin() + std::ptrdiff_t(i));
            g_copyStats.dropped++;
        }
        else if (pending.source == target || pending.destination == target)
            RecordPending(i);
        else
            i++;
    }
    RenderCommandList& list = Record();
    Transition(list, *target, RenderTextureLayout::COLOR_WRITE, RenderBarrierStage::GRAPHICS);
    SetFramebuffer(list, Framebuffer(&target, 1, nullptr));
    list.clearColor(0, RenderColor(rgba[0], rgba[1], rgba[2], rgba[3]), rect, rect != nullptr ? 1 : 0);
}

void gpu::ClearDepthStencil(
    Texture* target, bool depth, bool stencil, float z, uint8_t stencilValue, const plume::RenderRect* rect)
{
    ProducerLock producer;
    bool hasRect = rect != nullptr;
    plume::RenderRect area = hasRect ? *rect : plume::RenderRect();
    Enqueue([=] { ClearDepthStencilNow(target, depth, stencil, z, stencilValue, hasRect ? &area : nullptr); });
}

void gpu::detail::ClearDepthStencilNow(
    Texture* target, bool depth, bool stencil, float z, uint8_t stencilValue, const plume::RenderRect* rect)
{
    std::lock_guard lock(g_mutex);
    if (DeviceLost() || !Made(target))
        return;
    Draws();
    SettleCopies(target);
    RenderCommandList& list = Record();
    Transition(list, *target, RenderTextureLayout::DEPTH_WRITE, RenderBarrierStage::GRAPHICS);
    SetFramebuffer(list, Framebuffer(nullptr, 0, target));
    list.clearDepthStencil(depth, stencil, z, stencilValue, rect, rect != nullptr ? 1 : 0);
}

void gpu::CopyTexture(
    Texture* destination, uint32_t x, uint32_t y, Texture* source, const plume::RenderRect& region, uint32_t slice)
{
    ProducerLock producer;
    Enqueue([=] { CopyTextureNow(destination, x, y, source, region, slice); });
}

void gpu::detail::CopyTextureNow(
    Texture* destination, uint32_t x, uint32_t y, Texture* source, const plume::RenderRect& region, uint32_t slice)
{
    std::lock_guard lock(g_mutex);
    if (DeviceLost() || !Made(destination) || !Made(source))
        return;
    const bool whole = x == 0 && y == 0 && slice == 0 && region.left == 0 && region.top == 0 &&
                       region.right == int32_t(source->desc.width) && region.bottom == int32_t(source->desc.height);
    for (size_t i = 0; i < g_pendingCopies.size();)
    {
        const PendingCopy& pending = g_pendingCopies[i];
        if (pending.destination == destination && whole && g_deferCopies)
        {
            // Nothing read the texture since: this resolve replaces the other's content entirely.
            g_pendingCopies.erase(g_pendingCopies.begin() + std::ptrdiff_t(i));
            g_copyStats.dropped++;
        }
        else if (pending.destination == destination || pending.destination == source || pending.source == destination)
            RecordPending(i);
        else
            i++;
    }
    if (whole && g_deferCopies && destination != source)
    {
        g_pendingCopies.push_back({ destination, source });
        g_copyStats.deferred++;
        return;
    }
    RecordCopy(destination, x, y, source, region, slice);
}

void gpu::ResolveDepth(Texture* destination, uint32_t x, uint32_t y, Texture* source, const plume::RenderRect& region)
{
    ProducerLock producer;
    Enqueue([=] { ResolveDepthNow(destination, x, y, source, region); });
}

void gpu::detail::ResolveDepthNow(
    Texture* destination, uint32_t x, uint32_t y, Texture* source, const plume::RenderRect& region)
{
    std::lock_guard lock(g_mutex);
    if (DeviceLost() || !Made(destination) || !Made(source))
        return;
    DrawContext& d = Draws();
    Context& c = *g_context;
    SettleCopies(destination);
    SettleCopies(source);
    std::unique_ptr<RenderDescriptorSet>& set = d.depthSets[source];
    if (set == nullptr)
    {
        RenderDescriptorSetBuilder builder;
        builder.begin();
        builder.addTexture(0);
        builder.end();
        set = builder.create(c.device.get());
        set->setTexture(0, source->texture.get(), RenderTextureLayout::SHADER_READ);
    }

    RenderCommandList& list = Record();
    Transition(list, *source, RenderTextureLayout::SHADER_READ, RenderBarrierStage::GRAPHICS);
    Transition(list, *destination, RenderTextureLayout::COLOR_WRITE, RenderBarrierStage::GRAPHICS);
    const int32_t offset[2] = { region.left - int32_t(x), region.top - int32_t(y) };
    SetFramebuffer(list, Framebuffer(&destination, 1, nullptr));
    list.setViewports(RenderViewport(0.0f, 0.0f, float(destination->desc.width), float(destination->desc.height)));
    list.setScissors(RenderRect(
        int32_t(x), int32_t(y), int32_t(x) + region.right - region.left, int32_t(y) + region.bottom - region.top));
    c.bound = {};
    list.setGraphicsPipelineLayout(c.resolveDepthLayout.get());
    list.setPipeline(c.resolveDepthPipeline.get());
    list.setGraphicsDescriptorSet(set.get(), 0);
    list.setGraphicsPushConstants(0, offset);
    list.drawInstanced(3, 1, 0, 0);
}

uint32_t gpu::detail::DrawTimeBuilds() { return g_pipelineList.drawBuilds; }

void gpu::detail::ReadDebugDrawSnapshot(DebugSnapshot& result)
{
    // Caller holds g_mutex. Do not call Draws(): the accessor must not start cache loading.
    if (!g_drawCreated.load(std::memory_order_acquire) || g_draw == nullptr)
        return;
#if defined(ARKEYAN_SHADER_CACHE)
    result.shaders = g_shaderCacheEntryCount;
#endif
    {
        std::lock_guard lock(g_draw->shaderMutex);
        for (const auto& [hash, shader] : g_draw->shaders)
            if (shader == nullptr)
                result.missingShaders++;
    }
    {
        std::lock_guard lock(g_draw->pipelineMutex);
        for (const auto& [hash, entry] : g_draw->pipelines)
            if (entry.ready && entry.pipeline != nullptr)
                result.pipelinesReady++;
    }
    result.drawTimeBuilds = g_pipelineList.drawBuilds;
}

std::filesystem::path gpu::detail::PlayerDataFile(const char* name)
{
#if defined(ARKEYAN_SHADER_CACHE)
    std::filesystem::path list = PipelineListPath();
    return list.empty() ? list : list.parent_path() / name;
#else
    (void)name;
    return {};
#endif
}
