#include "gpu/pica.h"
#include "gpu/context.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

#define XXH_INLINE_ALL
#include <xxhash.h>

#if defined(ARKEYAN_METAL)
#include "shaders/pica_metallib.h"
#else
#if defined(_WIN32)
#include "shaders/pica_PicaVS_dxil.h"
#include "shaders/pica_PicaPS_dxil.h"
#include "shaders/pica_PicaUnlitPS_dxil.h"
#include "shaders/pica_PicaSolidPS_dxil.h"
#include "shaders/pica_PicaUnlitSolidPS_dxil.h"
#include "shaders/pica_PicaPlainPS_dxil.h"
#include "shaders/pica_PicaPlainSolidPS_dxil.h"
#include "shaders/pica_PicaWPS_dxil.h"
#include "shaders/pica_PicaCopyVS_dxil.h"
#include "shaders/pica_PicaCopyPS_dxil.h"
#endif
#if !defined(PLUME_D3D12_COREWINDOW)
#include "shaders/pica_PicaVS_spirv.h"
#include "shaders/pica_PicaPS_spirv.h"
#include "shaders/pica_PicaUnlitPS_spirv.h"
#include "shaders/pica_PicaSolidPS_spirv.h"
#include "shaders/pica_PicaUnlitSolidPS_spirv.h"
#include "shaders/pica_PicaPlainPS_spirv.h"
#include "shaders/pica_PicaPlainSolidPS_spirv.h"
#include "shaders/pica_PicaWPS_spirv.h"
#include "shaders/pica_PicaCopyVS_spirv.h"
#include "shaders/pica_PicaCopyPS_spirv.h"
#endif
#endif

using namespace plume;
using namespace gpu::detail;

namespace
{
    constexpr uint32_t StatesPerBuffer = 1024, TablesPerBuffer = 16;
    constexpr uint32_t TableBytes = sizeof(gpu::PicaTables);
    constexpr uint32_t BufferSet = 2; // after the bindless textures and samplers (context.h)
    enum BufferBinding : uint32_t
    {
        States,
        Tables,
    };
    enum Shaders : uint32_t
    {
        VertexShader,
        PixelShader, // each followed by its solid one
        PixelShaderSolid,
        PixelShaderUnlit,
        PixelShaderUnlitSolid,
        PixelShaderPlain,
        PixelShaderPlainSolid,
        PixelShaderW,
        CopyVertexShader,
        CopyPixelShader,
        ShaderCount,
    };

    // Written by the GPU thread, a list of them per frame in flight.
    struct MappedBuffer
    {
        std::unique_ptr<RenderBuffer> buffer;
        uint8_t* memory = nullptr;
        ~MappedBuffer()
        {
            if (memory != nullptr)
                buffer->unmap();
        }
    };
    struct Ring
    {
        std::vector<std::unique_ptr<MappedBuffer>> buffers;
        uint32_t used = 0;
    };

    struct PipelineKey // compared bytewise
    {
        uint8_t copy, pixels, cull, blended; // pixels: one of Shaders
        uint8_t srcColour, dstColour, colourOp, srcAlpha, dstAlpha, alphaOp, writeMask;
        uint8_t depthEnabled, depthWrite, depthFunction, stencilEnabled;
        uint8_t stencilRead, stencilWrite, stencilReference, stencilFunction, stencilFail, stencilDepthFail,
            stencilPass;
    };
    struct PicaContext
    {
        std::unique_ptr<RenderShader> shaders[ShaderCount];
        RenderDescriptorSetBuilder builder;
        std::unique_ptr<RenderPipelineLayout> layout;
        std::unordered_map<uint64_t, std::unique_ptr<RenderPipeline>> pipelines;
        std::map<std::pair<const void*, const void*>, std::unique_ptr<RenderFramebuffer>> framebuffers;
        // By the draws' states and their tables.
        std::map<std::pair<const void*, const void*>, std::unique_ptr<RenderDescriptorSet>> sets;
        Ring states[2], tables[2];
        uint32_t parity = 0;
        // The last tables a draw brought, and their place in this frame's ring (nullptr: not written yet).
        gpu::PicaTables current;
        const RenderBuffer* tablesBuffer = nullptr;
        uint32_t tablesIndex = 0;
    };
    std::unique_ptr<PicaContext> g_pica;
    bool g_picaFailed;
    uint64_t g_queuedTables; // the producers' last tablesVersion

    std::unique_ptr<RenderShader> MakeShader(uint32_t which)
    {
        static constexpr const char* Entries[ShaderCount] = { "PicaVS", "PicaPS", "PicaSolidPS", "PicaUnlitPS",
            "PicaUnlitSolidPS", "PicaPlainPS", "PicaPlainSolidPS", "PicaWPS", "PicaCopyVS", "PicaCopyPS" };
        auto& c = *g_context;
        const auto format = c.renderInterface->getCapabilities().shaderFormat;
#if defined(ARKEYAN_METAL)
        return c.device->createShader(g_picaMetallib, sizeof(g_picaMetallib), Entries[which], format);
#else
        std::span<const uint8_t> blob;
#if defined(_WIN32)
        if (format == RenderShaderFormat::DXIL)
        {
            const std::span<const uint8_t> dxil[ShaderCount] = { g_picaPicaVSDxil, g_picaPicaPSDxil,
                g_picaPicaSolidPSDxil, g_picaPicaUnlitPSDxil, g_picaPicaUnlitSolidPSDxil, g_picaPicaPlainPSDxil,
                g_picaPicaPlainSolidPSDxil, g_picaPicaWPSDxil, g_picaPicaCopyVSDxil, g_picaPicaCopyPSDxil };
            blob = dxil[which];
        }
#endif
#if !defined(PLUME_D3D12_COREWINDOW)
        if (format == RenderShaderFormat::SPIRV)
        {
            const std::span<const uint8_t> spirv[ShaderCount] = { g_picaPicaVSSpirv, g_picaPicaPSSpirv,
                g_picaPicaSolidPSSpirv, g_picaPicaUnlitPSSpirv, g_picaPicaUnlitSolidPSSpirv, g_picaPicaPlainPSSpirv,
                g_picaPicaPlainSolidPSSpirv, g_picaPicaWPSSpirv, g_picaPicaCopyVSSpirv, g_picaPicaCopyPSSpirv };
            blob = spirv[which];
        }
#endif
        return blob.empty() ? nullptr : c.device->createShader(blob.data(), blob.size(), Entries[which], format);
#endif
    }

    bool Initialize()
    {
        if (g_context == nullptr || DeviceLost() || g_picaFailed)
            return false;
        if (g_pica != nullptr)
            return true;
        auto pica = std::make_unique<PicaContext>();
        g_picaFailed = true; // until all of it is made
        for (uint32_t i = 0; i < ShaderCount; i++)
        {
            pica->shaders[i] = MakeShader(i);
            if (pica->shaders[i] == nullptr)
                return false;
        }
        pica->builder.begin();
        pica->builder.addStructuredBuffer(States);
        pica->builder.addStructuredBuffer(Tables);
        pica->builder.end();
        RenderPipelineLayoutBuilder layout;
        layout.begin(false, true);
        AddDescriptorHeaps(layout);
        layout.addDescriptorSet(pica->builder);
        layout.addPushConstant(0, 1, 8, RenderShaderStageFlag::VERTEX | RenderShaderStageFlag::PIXEL);
        layout.end();
        pica->layout = layout.create(g_context->device.get());
        if (pica->layout == nullptr)
            return false;
        g_pica = std::move(pica);
        g_picaFailed = false;
        return true;
    }

    // A place for `size` bytes in this frame's ring, `each` of them per buffer.
    const RenderBuffer* Place(Ring& ring, uint32_t each, uint32_t size, uint32_t& index, uint8_t*& memory)
    {
        index = ring.used % each;
        const uint32_t which = ring.used / each;
        if (which == ring.buffers.size())
        {
            auto made = std::make_unique<MappedBuffer>();
            made->buffer = MakeBuffer(RenderBufferDesc::UploadBuffer(uint64_t(each) * size, RenderBufferFlag::STORAGE));
            if (made->buffer == nullptr)
                return nullptr;
            made->memory = static_cast<uint8_t*>(made->buffer->map());
            if (made->memory == nullptr)
                return nullptr;
            ring.buffers.push_back(std::move(made));
        }
        ring.used++;
        memory = ring.buffers[which]->memory + size_t(index) * size;
        return ring.buffers[which]->buffer.get();
    }

    RenderPipeline* Pipeline(const PipelineKey& key)
    {
        const uint64_t hash = XXH3_64bits(&key, sizeof(key));
        auto [made, first] = g_pica->pipelines.try_emplace(hash);
        auto& pipeline = made->second;
        if (pipeline != nullptr)
            return pipeline.get();
        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = g_pica->layout.get();
        desc.cacheKey = hash ^ 0x5049434132303000ull; // apart from the other draws' (d3d12_pipeline_cache.cpp)
        desc.vertexShader = g_pica->shaders[key.copy ? CopyVertexShader : VertexShader].get();
        desc.pixelShader = g_pica->shaders[key.pixels].get();
        desc.renderTargetCount = 1;
        desc.renderTargetFormat[0] = gpu::Format::R8G8B8A8_UNORM;
        auto& blend = desc.renderTargetBlend[0];
        blend = RenderBlendDesc::Copy();
        blend.renderTargetWriteMask = key.writeMask;
        blend.blendEnabled = key.blended != 0;
        if (key.blended)
        {
            blend.srcBlend = RenderBlend(key.srcColour);
            blend.dstBlend = RenderBlend(key.dstColour);
            blend.blendOp = RenderBlendOperation(key.colourOp);
            blend.srcBlendAlpha = RenderBlend(key.srcAlpha);
            blend.dstBlendAlpha = RenderBlend(key.dstAlpha);
            blend.blendOpAlpha = RenderBlendOperation(key.alphaOp);
        }
        desc.cullMode = RenderCullMode(key.cull);
        desc.frontFace = RenderFrontFace::COUNTER_CLOCKWISE;
        desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
        RenderInputSlot slot(0, sizeof(gpu::PicaVertex));
        const RenderInputElement elements[] = {
            RenderInputElement("ATTRIBUTE", 0, 0, gpu::Format::R32G32B32A32_FLOAT, 0, 0),
            RenderInputElement("ATTRIBUTE", 1, 1, gpu::Format::R32G32B32A32_FLOAT, 0, 16),
            RenderInputElement("ATTRIBUTE", 2, 2, gpu::Format::R32G32B32A32_FLOAT, 0, 32),
            RenderInputElement("ATTRIBUTE", 3, 3, gpu::Format::R32G32B32_FLOAT, 0, 48),
            RenderInputElement("ATTRIBUTE", 4, 4, gpu::Format::R32G32B32_FLOAT, 0, 60),
            RenderInputElement("ATTRIBUTE", 5, 5, gpu::Format::R32G32B32A32_FLOAT, 0, 72),
        };
        if (!key.copy)
        {
            desc.depthTargetFormat = gpu::Format::D32_FLOAT_S8_UINT;
            desc.depthEnabled = key.depthEnabled != 0;
            desc.depthWriteEnabled = key.depthWrite != 0;
            desc.depthFunction = RenderComparisonFunction(key.depthFunction);
            desc.stencilEnabled = key.stencilEnabled != 0;
            desc.stencilReadMask = key.stencilRead;
            desc.stencilWriteMask = key.stencilWrite;
            desc.stencilReference = key.stencilReference;
            desc.stencilFrontFace.compareFunction = RenderComparisonFunction(key.stencilFunction);
            desc.stencilFrontFace.failOp = RenderStencilOp(key.stencilFail);
            desc.stencilFrontFace.depthFailOp = RenderStencilOp(key.stencilDepthFail);
            desc.stencilFrontFace.passOp = RenderStencilOp(key.stencilPass);
            desc.stencilBackFace = desc.stencilFrontFace;
            desc.depthClipEnabled = true;
            desc.inputSlots = &slot;
            desc.inputSlotsCount = 1;
            desc.inputElements = elements;
            desc.inputElementsCount = uint32_t(std::size(elements));
        }
        pipeline = g_context->device->createGraphicsPipeline(desc);
        if (pipeline == nullptr)
        {
            CheckDeviceLost();
            if (first)
                fprintf(stderr, "[gpu] pipeline failed: pixel shader %u, copy %u, blended %u, state %016llX\n",
                    unsigned(key.pixels), unsigned(key.copy), unsigned(key.blended),
                    static_cast<unsigned long long>(hash));
        }
        return pipeline.get();
    }

    const RenderDescriptorSet* Set(const RenderBuffer* states, const RenderBuffer* tables)
    {
        auto& set = g_pica->sets[{ states, tables }];
        if (set != nullptr)
            return set.get();
        set = g_pica->builder.create(g_context->device.get());
        if (set != nullptr)
        {
            const RenderBufferStructuredView state(sizeof(gpu::PicaConstants)), entry(sizeof(uint32_t));
            set->setBuffer(States, states, uint64_t(StatesPerBuffer) * sizeof(gpu::PicaConstants), &state);
            set->setBuffer(Tables, tables, uint64_t(TablesPerBuffer) * TableBytes, &entry);
        }
        return set.get();
    }

    bool WriteTables()
    {
        if (g_pica->tablesBuffer != nullptr)
            return true;
        uint8_t* memory = nullptr;
        g_pica->tablesBuffer =
            Place(g_pica->tables[g_pica->parity], TablesPerBuffer, TableBytes, g_pica->tablesIndex, memory);
        if (g_pica->tablesBuffer == nullptr)
            return false;
        memcpy(memory, &g_pica->current, TableBytes);
        return true;
    }

    // What every pass binds: the framebuffer, the pipeline and the resources. Under g_mutex.
    RenderCommandList* Begin(const PipelineKey& key, gpu::Texture* colour, gpu::Texture* depth,
        gpu::Texture* const* wanted, const gpu::SamplerState* samplers, const gpu::PicaConstants& constants)
    {
        RenderPipeline* pipeline = Pipeline(key);
        uint32_t state = 0;
        uint8_t* memory = nullptr;
        const RenderBuffer* states =
            Place(g_pica->states[g_pica->parity], StatesPerBuffer, sizeof(gpu::PicaConstants), state, memory);
        if (pipeline == nullptr || states == nullptr || !WriteTables())
            return nullptr;
        const RenderDescriptorSet* set = Set(states, g_pica->tablesBuffer);
        if (set == nullptr)
            return nullptr;

        auto& framebuffer =
            g_pica->framebuffers[{ colour->texture.get(), depth != nullptr ? depth->texture.get() : nullptr }];
        if (framebuffer == nullptr)
        {
            const RenderTexture* attachment = colour->texture.get();
            framebuffer = g_context->device->createFramebuffer(
                RenderFramebufferDesc(&attachment, 1, depth != nullptr ? depth->texture.get() : nullptr));
            if (framebuffer == nullptr)
                return nullptr;
        }
        auto& list = Record();
        auto& written = *reinterpret_cast<gpu::PicaConstants*>(memory);
        memcpy(&written, &constants, sizeof(constants));
        for (uint32_t i = 0; i < 3; i++)
        {
            gpu::Texture* texture = Made(wanted[i]) && wanted[i] != colour ? wanted[i] : nullptr;
            if (texture != nullptr)
                Transition(list, *texture, RenderTextureLayout::SHADER_READ, RenderBarrierStage::GRAPHICS);
            written.textures[i] = HeapSlot(texture) | HeapSlot(samplers[i]) << 16;
        }
        Transition(list, *colour, RenderTextureLayout::COLOR_WRITE, RenderBarrierStage::GRAPHICS);
        if (depth != nullptr)
            Transition(list, *depth, RenderTextureLayout::DEPTH_WRITE, RenderBarrierStage::GRAPHICS);
        SetFramebuffer(list, framebuffer.get());
        Context::BoundGraphics& bound = g_context->bound;
        if (bound.pica == nullptr)
        {
            bound = {};
            list.setGraphicsPipelineLayout(g_pica->layout.get());
            BindDescriptorHeaps(list);
        }
        if (bound.pipeline != pipeline)
            list.setPipeline(pipeline);
        if (bound.pica != set)
            list.setGraphicsDescriptorSet(const_cast<RenderDescriptorSet*>(set), BufferSet);
        bound.pipeline = pipeline;
        bound.pica = set;
        const uint32_t push[2] = { state, g_pica->tablesIndex * uint32_t(TableBytes / sizeof(uint32_t)) };
        list.setGraphicsPushConstants(0, push);
        return &list;
    }

    void Drawn()
    {
        if (++g_context->drawsSinceFlush >= 128)
            Flush();
    }

    struct QueuedDraw
    {
        gpu::PicaDrawDesc draw;
        UploadRange vertices, indices;
        uint32_t vertexBytes, indexCount;
    };

    void DrawNow(const QueuedDraw& queued)
    {
        std::lock_guard lock(g_mutex);
        const gpu::PicaDrawDesc& draw = queued.draw;
        if (!Initialize() || !Made(draw.colour) || !Made(draw.depth))
            return;
        if (draw.tables != nullptr)
        {
            g_pica->current = *draw.tables;
            g_pica->tablesBuffer = nullptr;
        }
        const gpu::DepthStencilState& depth = draw.depthStencil;
        PipelineKey key{};
        const bool lit = (draw.constants.mode[0] & gpu::PicaLit) != 0;
        key.pixels = uint8_t(draw.wBuffer ? PixelShaderW
                             : draw.plain ? PixelShaderPlain
                             : lit        ? PixelShader
                                          : PixelShaderUnlit);
        if (!draw.wBuffer && (draw.constants.mode[1] & 1) == 0)
            key.pixels++; // solid
        key.cull = uint8_t(draw.cull);
        key.writeMask = draw.blend.writeMask;
        key.blended = draw.blend.enabled;
        if (key.blended != 0)
        {
            key.srcColour = uint8_t(draw.blend.srcColor);
            key.dstColour = uint8_t(draw.blend.dstColor);
            key.colourOp = uint8_t(draw.blend.colorOp);
            key.srcAlpha = uint8_t(draw.blend.srcAlpha);
            key.dstAlpha = uint8_t(draw.blend.dstAlpha);
            key.alphaOp = uint8_t(draw.blend.alphaOp);
        }
        key.depthEnabled = depth.depthEnabled;
        key.depthWrite = depth.depthWrite;
        key.depthFunction = uint8_t(depth.depthFunction);
        key.stencilEnabled = depth.stencilEnabled;
        if (key.stencilEnabled != 0)
        {
            key.stencilRead = depth.stencilReadMask;
            key.stencilWrite = depth.stencilWriteMask;
            key.stencilReference = depth.stencilReference;
            key.stencilFunction = uint8_t(depth.front.compareFunction);
            key.stencilFail = uint8_t(depth.front.failOp);
            key.stencilDepthFail = uint8_t(depth.front.depthFailOp);
            key.stencilPass = uint8_t(depth.front.passOp);
        }
        RenderCommandList* list = Begin(key, draw.colour, draw.depth, draw.textures, draw.samplers, draw.constants);
        if (list == nullptr)
            return;
        list->setViewports(draw.viewport);
        list->setScissors(draw.scissor);
        list->setBlendFactor(draw.blendFactor);
        const RenderVertexBufferView view(queued.vertices.buffer->at(queued.vertices.offset), queued.vertexBytes);
        const RenderInputSlot slot(0, sizeof(gpu::PicaVertex));
        list->setVertexBuffers(0, &view, 1, &slot);
        const RenderIndexBufferView indices(
            queued.indices.buffer->at(queued.indices.offset), queued.indexCount * 2, RenderFormat::R16_UINT);
        list->setIndexBuffer(&indices);
        list->drawIndexedInstanced(queued.indexCount, 1, 0, 0, 0);
        Drawn();
    }

    void CopyNow(const gpu::PicaCopyDesc& copy)
    {
        std::lock_guard lock(g_mutex);
        if (!Initialize() || !Made(copy.source) || !Made(copy.target))
            return;
        PipelineKey key{};
        key.copy = 1;
        key.pixels = CopyPixelShader;
        key.cull = uint8_t(RenderCullMode::NONE);
        key.writeMask = uint8_t(RenderColorWriteEnable::ALL);
        if (copy.blend)
        {
            key.blended = 1;
            key.srcColour = uint8_t(RenderBlend::SRC_ALPHA);
            key.dstColour = key.dstAlpha = uint8_t(RenderBlend::INV_SRC_ALPHA);
            key.srcAlpha = uint8_t(RenderBlend::ONE);
            key.colourOp = key.alphaOp = uint8_t(RenderBlendOperation::ADD);
        }
        gpu::PicaConstants constants;
        constants.mode[0] = copy.opaque ? 1 : 0;
        const float place[6] = { copy.corner[0], copy.corner[1], copy.across[0], copy.across[1], copy.down[0],
            copy.down[1] };
        memcpy(constants.textureScale, place, sizeof(place));
        gpu::SamplerState sampler;
        sampler.addressU = sampler.addressV = sampler.addressW = RenderTextureAddressMode::CLAMP;
        sampler.mipFilter = RenderMipmapMode::NEAREST;
        if (copy.nearest)
            sampler.minFilter = sampler.magFilter = RenderFilter::NEAREST;
        gpu::Texture* const textures[3] = { copy.source, nullptr, nullptr };
        const gpu::SamplerState samplers[3] = { sampler, sampler, sampler };
        RenderCommandList* list = Begin(key, copy.target, nullptr, textures, samplers, constants);
        if (list == nullptr)
            return;
        list->setViewports(RenderViewport(float(copy.area.left), float(copy.area.top),
            float(copy.area.right - copy.area.left), float(copy.area.bottom - copy.area.top)));
        list->setScissors(copy.area);
        list->drawInstanced(3, 1, 0, 0);
        Drawn();
    }
}

void gpu::PicaDraw(const PicaDrawDesc& draw)
{
    ProducerLock producer;
    if (g_context == nullptr || draw.indices.empty() || draw.scissor.right <= draw.scissor.left ||
        draw.scissor.bottom <= draw.scissor.top)
        return;
    auto* queued = new (FrameAllocate(sizeof(QueuedDraw), alignof(QueuedDraw))) QueuedDraw{ draw, {}, {}, 0, 0 };
    queued->vertexBytes = uint32_t(draw.vertices.size_bytes());
    queued->indexCount = uint32_t(draw.indices.size());
    queued->vertices = AllocateUpload(draw.vertices.size_bytes(), 16);
    if (queued->vertices.memory == nullptr)
        return;
    memcpy(queued->vertices.memory, draw.vertices.data(), draw.vertices.size_bytes());
    queued->indices = AllocateUpload(draw.indices.size_bytes(), 16);
    if (queued->indices.memory == nullptr)
        return;
    memcpy(queued->indices.memory, draw.indices.data(), draw.indices.size_bytes());
    if (draw.tables != nullptr && draw.tablesVersion != g_queuedTables)
    {
        queued->draw.tables = static_cast<const PicaTables*>(FrameCopy(draw.tables, sizeof(PicaTables)));
        g_queuedTables = draw.tablesVersion;
    }
    else
        queued->draw.tables = nullptr;
    Enqueue([queued] { DrawNow(*queued); });
}

void gpu::PicaCopy(const PicaCopyDesc& copy)
{
    ProducerLock producer;
    if (g_context == nullptr || copy.area.right <= copy.area.left || copy.area.bottom <= copy.area.top)
        return;
    Enqueue([copy] { CopyNow(copy); });
}

void gpu::detail::PicaFrameDone()
{
    if (g_pica == nullptr)
        return;
    g_pica->parity ^= 1;
    g_pica->states[g_pica->parity].used = 0;
    g_pica->tables[g_pica->parity].used = 0;
    g_pica->tablesBuffer = nullptr;
}

void gpu::detail::PicaShutdown()
{
    g_pica.reset();
    g_picaFailed = false;
    g_queuedTables = 0;
}

void gpu::detail::PicaForgetTexture(Texture* texture)
{
    if (g_pica == nullptr)
        return;
    const void* storage = texture->texture.get();
    std::erase_if(g_pica->framebuffers,
        [storage](const auto& entry) { return entry.first.first == storage || entry.first.second == storage; });
}
