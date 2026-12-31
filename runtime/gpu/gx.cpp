#include "gpu/gx.h"
#include "gpu/context.h"
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <set>
#include <map>
#include <memory>
#include <vector>

#if defined(ARKEYAN_METAL)
#include "shaders/gx_metallib.h"
#else
#if defined(_WIN32)
#include "shaders/gx_GxVS_dxil.h"
#include "shaders/gx_GxPS_dxil.h"
#include "shaders/gx_GxCopyPS_dxil.h"
#endif
#if !defined(PLUME_D3D12_COREWINDOW)
#include "shaders/gx_GxVS_spirv.h"
#include "shaders/gx_GxPS_spirv.h"
#include "shaders/gx_GxCopyPS_spirv.h"
#endif
#endif

using namespace plume;
using namespace gpu::detail;

namespace
{
    struct Instance
    {
        std::unique_ptr<RenderDescriptorSet> set;
        std::unique_ptr<RenderBuffer> constants;
        uint8_t* mapped = nullptr;
        ~Instance()
        {
            if (mapped != nullptr)
                constants->unmap();
        }
    };
    struct GxContext
    {
        std::unique_ptr<RenderShader> vs, ps, copy;
        RenderDescriptorSetBuilder builder;
        std::unique_ptr<RenderPipelineLayout> layout;
        std::map<uint64_t, std::unique_ptr<RenderPipeline>> pipelines;
        std::map<std::pair<RenderTexture*, RenderTexture*>, std::unique_ptr<RenderFramebuffer>> framebuffers;
        std::vector<std::unique_ptr<Instance>> instances[2];
        uint32_t parity = 0;
        size_t used = 0;
    };
    std::unique_ptr<GxContext> g_gx;
    std::set<uint64_t> g_prepared, g_refused;
    constexpr uint32_t ConstantBytes = (sizeof(gpu::GxConstants) + 255) & ~255u;
    uint64_t PipelineKey(const gpu::GxDrawDesc& draw)
    {
        return (draw.constants.bp[0x40] & 31) | uint64_t(draw.constants.bp[0x41] & 0xFFFF) << 8 |
               uint64_t(draw.depth == nullptr) << 32;
    }

    std::unique_ptr<RenderShader> Shader(uint32_t kind)
    {
        auto& c = *g_context;
        const auto format = c.renderInterface->getCapabilities().shaderFormat;
        const char* entry = kind == 0 ? "GxVS" : kind == 1 ? "GxPS" : "GxCopyPS";
#if defined(ARKEYAN_METAL)
        return c.device->createShader(g_gxMetallib, sizeof(g_gxMetallib), entry, format);
#else
        std::span<const uint8_t> blob;
#if defined(_WIN32)
        if (format == RenderShaderFormat::DXIL)
            blob = kind == 0   ? std::span<const uint8_t>(g_gxGxVSDxil)
                   : kind == 1 ? std::span<const uint8_t>(g_gxGxPSDxil)
                               : std::span<const uint8_t>(g_gxGxCopyPSDxil);
#endif
#if !defined(PLUME_D3D12_COREWINDOW)
        if (format == RenderShaderFormat::SPIRV)
            blob = kind == 0   ? std::span<const uint8_t>(g_gxGxVSSpirv)
                   : kind == 1 ? std::span<const uint8_t>(g_gxGxPSSpirv)
                               : std::span<const uint8_t>(g_gxGxCopyPSSpirv);
#endif
        return blob.empty() ? nullptr : c.device->createShader(blob.data(), blob.size(), entry, format);
#endif
    }

    bool Initialize()
    {
        if (g_context == nullptr || DeviceLost())
            return false;
        if (g_gx != nullptr)
            return g_gx->layout != nullptr;
        g_gx = std::make_unique<GxContext>();
        auto& g = *g_gx;
        g.vs = Shader(0);
        g.ps = Shader(1);
        g.copy = Shader(2);
        if (g.vs == nullptr || g.ps == nullptr || g.copy == nullptr)
            return false;
        g.builder.begin();
        for (uint32_t i = 0; i < 8; ++i)
            g.builder.addTexture(i);
        g.builder.addConstantBuffer(8);
        g.builder.end();
        RenderPipelineLayoutBuilder layout;
        // D3D12 refuses every pipeline with an input layout unless its root signature allows one.
        layout.begin(false, true);
        layout.addDescriptorSet(g.builder);
        layout.end();
        g.layout = layout.create(g_context->device.get());
        return g.layout != nullptr;
    }

    RenderBlend Factor(uint32_t factor, bool source)
    {
        switch (factor)
        {
        case 0: return RenderBlend::ZERO;
        case 1: return RenderBlend::ONE;
        case 2: return source ? RenderBlend::DEST_COLOR : RenderBlend::SRC_COLOR;
        case 3: return source ? RenderBlend::INV_DEST_COLOR : RenderBlend::INV_SRC_COLOR;
        case 4: return RenderBlend::SRC_ALPHA;
        case 5: return RenderBlend::INV_SRC_ALPHA;
        case 6: return RenderBlend::DEST_ALPHA;
        default: return RenderBlend::INV_DEST_ALPHA;
        }
    }
    RenderBlend AlphaFactor(RenderBlend value)
    {
        switch (value)
        {
        case RenderBlend::SRC_COLOR: return RenderBlend::SRC_ALPHA;
        case RenderBlend::INV_SRC_COLOR: return RenderBlend::INV_SRC_ALPHA;
        case RenderBlend::DEST_COLOR: return RenderBlend::DEST_ALPHA;
        case RenderBlend::INV_DEST_COLOR: return RenderBlend::INV_DEST_ALPHA;
        default: return value;
        }
    }

    RenderPipeline* Pipeline(const gpu::GxDrawDesc& draw)
    {
        const uint32_t z = draw.constants.bp[0x40] & 31, blend = draw.constants.bp[0x41] & 0xFFFF;
        const bool copy = draw.depth == nullptr;
        const uint64_t key = PipelineKey(draw);
        auto [made, first] = g_gx->pipelines.try_emplace(key);
        auto& pipeline = made->second;
        if (pipeline != nullptr)
            return pipeline.get();
        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = g_gx->layout.get();
        desc.vertexShader = g_gx->vs.get();
        desc.pixelShader = copy ? g_gx->copy.get() : g_gx->ps.get();
        desc.renderTargetCount = 1;
        desc.renderTargetFormat[0] = gpu::Format::R8G8B8A8_UNORM;
        auto& b = desc.renderTargetBlend[0];
        b = RenderBlendDesc::Copy();
        b.blendEnabled = (blend & 1) != 0;
        b.srcBlend = Factor((blend >> 8) & 7, true);
        b.dstBlend = Factor((blend >> 5) & 7, false);
        b.srcBlendAlpha = AlphaFactor(b.srcBlend);
        b.dstBlendAlpha = AlphaFactor(b.dstBlend);
        b.blendOp = b.blendOpAlpha =
            (blend & 0x800) != 0 ? RenderBlendOperation::REV_SUBTRACT : RenderBlendOperation::ADD;
        b.renderTargetWriteMask = ((blend & 8) != 0 ? 7 : 0) | ((blend & 16) != 0 ? 8 : 0);
        desc.depthTargetFormat = copy ? gpu::Format::UNKNOWN : gpu::Format::D32_FLOAT;
        desc.depthEnabled = !copy && (z & 1) != 0;
        desc.depthWriteEnabled = !copy && (z & 17) == 17;
        static constexpr RenderComparisonFunction Compare[] = { RenderComparisonFunction::NEVER,
            RenderComparisonFunction::LESS, RenderComparisonFunction::EQUAL, RenderComparisonFunction::LESS_EQUAL,
            RenderComparisonFunction::GREATER, RenderComparisonFunction::NOT_EQUAL,
            RenderComparisonFunction::GREATER_EQUAL, RenderComparisonFunction::ALWAYS };
        desc.depthFunction = Compare[(z >> 1) & 7];
        desc.cullMode = RenderCullMode::NONE;
        desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
        // Screen-space depths have already been clamped to the GX viewport range.
        desc.depthClipEnabled = false;
        RenderInputSlot slot(0, sizeof(gpu::GxVertex));
        RenderInputElement elements[11];
        elements[0] = RenderInputElement("ATTRIBUTE", 0, 0, gpu::Format::R32G32B32A32_FLOAT, 0, 0);
        elements[1] = RenderInputElement("ATTRIBUTE", 1, 1, gpu::Format::R32G32B32A32_FLOAT, 0, 16);
        elements[2] = RenderInputElement("ATTRIBUTE", 2, 2, gpu::Format::R32G32B32A32_FLOAT, 0, 32);
        for (uint32_t i = 0; i < 8; ++i)
            elements[3 + i] = RenderInputElement("ATTRIBUTE", 3 + i, 3 + i, gpu::Format::R32G32_FLOAT, 0, 48 + 8 * i);
        desc.inputSlots = &slot;
        desc.inputSlotsCount = 1;
        desc.inputElements = elements;
        desc.inputElementsCount = 11;
        pipeline = g_context->device->createGraphicsPipeline(desc);
        if (pipeline == nullptr && first)
            fprintf(stderr, "[gpu] pipeline failed: %s, depth mode %02X, blend mode %04X\n",
                copy ? "GxCopyPS" : "GxVS and GxPS", z, blend);
        return pipeline.get();
    }

    bool DrawNow(const gpu::GxDrawDesc& draw)
    {
        std::lock_guard lock(g_mutex);
        if (!Initialize() || !Made(draw.colour) || (draw.depth != nullptr && !Made(draw.depth)))
            return false;
        auto* pipeline = Pipeline(draw);
        if (pipeline == nullptr)
            return false;
        auto& g = *g_gx;
        auto& instances = g.instances[g.parity];
        if (g.used == instances.size())
        {
            auto instance = std::make_unique<Instance>();
            instance->set = g.builder.create(g_context->device.get());
            instance->constants = MakeBuffer(RenderBufferDesc::UploadBuffer(ConstantBytes, RenderBufferFlag::CONSTANT));
            if (instance->set == nullptr || instance->constants == nullptr)
                return false;
            instance->mapped = static_cast<uint8_t*>(instance->constants->map());
            if (instance->mapped == nullptr)
                return false;
            instances.push_back(std::move(instance));
        }
        Instance& instance = *instances[g.used++];
        memcpy(instance.mapped, &draw.constants, sizeof(draw.constants));
        instance.set->setBuffer(8, instance.constants.get(), ConstantBytes);
        auto& framebuffer =
            g.framebuffers[{ draw.colour->texture.get(), draw.depth != nullptr ? draw.depth->texture.get() : nullptr }];
        if (framebuffer == nullptr)
        {
            const RenderTexture* colour[] = { draw.colour->texture.get() };
            framebuffer = g_context->device->createFramebuffer(
                RenderFramebufferDesc(colour, 1, draw.depth != nullptr ? draw.depth->texture.get() : nullptr));
            if (framebuffer == nullptr)
                return false;
        }
        auto& list = Record();
        for (uint32_t i = 0; i < 8; ++i)
        {
            Transition(list, *draw.textures[i], RenderTextureLayout::SHADER_READ, RenderBarrierStage::GRAPHICS);
            instance.set->setTexture(i, draw.textures[i]->texture.get(), RenderTextureLayout::SHADER_READ);
        }
        Transition(list, *draw.colour, RenderTextureLayout::COLOR_WRITE, RenderBarrierStage::GRAPHICS);
        if (draw.depth != nullptr)
            Transition(list, *draw.depth, RenderTextureLayout::DEPTH_WRITE, RenderBarrierStage::GRAPHICS);
        RenderBuffer* buffer = nullptr;
        uint64_t offset = AllocateStaging(draw.vertices.size_bytes(), buffer, 16);
        if (StagingMemory() == nullptr)
            return false;
        memcpy(StagingMemory() + offset, draw.vertices.data(), draw.vertices.size_bytes());
        SetFramebuffer(list, framebuffer.get());
        list.setViewports(RenderViewport(0, 0, float(draw.colour->desc.width), float(draw.colour->desc.height)));
        list.setScissors(draw.scissor);
        list.setGraphicsPipelineLayout(g.layout.get());
        list.setPipeline(pipeline);
        list.setGraphicsDescriptorSet(instance.set.get(), 0);
        RenderVertexBufferView view(buffer->at(offset), draw.vertices.size_bytes());
        RenderInputSlot slot(0, sizeof(gpu::GxVertex));
        list.setVertexBuffers(0, &view, 1, &slot);
        list.drawInstanced(uint32_t(draw.vertices.size()), 1, 0, 0);
        g_context->bound = {};
        if (++g_context->drawsSinceFlush >= 128)
            Flush();
        return true;
    }
}

bool gpu::GxAvailable()
{
    ProducerLock producer;
    bool ready = false;
    RunAndWait([&] {
        std::lock_guard lock(g_mutex);
        ready = Initialize();
    });
    return ready;
}

void gpu::GxFinish()
{
    ProducerLock producer;
    RunAndWait([] {
        std::lock_guard lock(g_mutex);
        if (g_context != nullptr && !DeviceLost())
            WaitForGpu();
    });
}

bool gpu::GxDraw(const GxDrawDesc& draw)
{
    ProducerLock producer;
    // Logic operations are handled by the reference path because plume exposes no portable logic-op pipeline state.
    if ((draw.constants.bp[0x41] & 3) == 2)
        return false;
    if (draw.vertices.empty())
        return true;
    const uint64_t key = PipelineKey(draw);
    if (g_refused.contains(key))
        return false;
    if (!g_prepared.contains(key))
    {
        bool ready = false;
        RunAndWait([&] {
            std::lock_guard lock(g_mutex);
            ready = Initialize() && Pipeline(draw) != nullptr;
        });
        if (!ready)
        {
            // Asked once: the driver's attempt holds the game thread, and asking at every draw cost seconds a frame.
            g_refused.insert(key);
            return false;
        }
        g_prepared.insert(key);
    }
    GxDrawDesc snapshot = draw;
    snapshot.vertices = { static_cast<const GxVertex*>(FrameCopy(draw.vertices.data(), draw.vertices.size_bytes())),
        draw.vertices.size() };
    Enqueue([snapshot] {
        if (!DrawNow(snapshot))
        {
            static bool reported = false;
            if (!reported)
                fprintf(stderr, "[gx] GPU draw failed\n");
            reported = true;
        }
    });
    return true;
}

void gpu::detail::GxFrameDone()
{
    if (g_gx == nullptr)
        return;
    g_gx->parity ^= 1;
    g_gx->used = 0;
}
void gpu::detail::GxShutdown()
{
    g_gx.reset();
    g_prepared.clear();
    g_refused.clear();
}
void gpu::detail::GxForgetTexture(Texture* texture)
{
    if (g_gx == nullptr)
        return;
    for (auto it = g_gx->framebuffers.begin(); it != g_gx->framebuffers.end();)
        if (it->first.first == texture->texture.get() || it->first.second == texture->texture.get())
            it = g_gx->framebuffers.erase(it);
        else
            ++it;
}
