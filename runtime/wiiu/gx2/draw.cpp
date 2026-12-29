#include "d3d/pack_sampling.h"
#include "d3d/render_scale.h"
#include "wiiu/gx2/state.h"
#include "wiiu/guest.h"
#include "wiiu/latte/program.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <unordered_set>
#define XXH_INLINE_ALL
#include <xxhash.h>

namespace wiiu::gx2
{
    namespace
    {
        // The shaders' vertex inputs start here: gpu/draw.cpp reads locations 1-3 and 9 as integers.
        constexpr uint32_t FirstLocation = 10;

        struct HostShader
        {
            const gpu::XenosShader* shader = nullptr;
            bool looked = false;
            uint32_t samplers = 0; // the texture units it samples
        };
        std::deque<HostShader> g_shaders;                       // by ShaderInfo number
        std::vector<std::unique_ptr<std::vector<StreamLayout>>> g_layouts; // by FetchInfo number

        // The units a program's fetches name; every unit when its memory no longer holds it.
        uint32_t SampledUnits(const ShaderInfo& info)
        {
            const auto program = static_cast<const uint8_t*>(g_memory.Translate(info.address));
            if (XXH3_64bits(program, info.bytes) != info.Hash())
                return 0xFFFF;
            uint32_t units = 0;
            for (const latte::ControlFlow& clause : latte::Decode(program, info.bytes).flow)
                for (const latte::TexInstruction& fetch : clause.fetches)
                    units |= 1u << (fetch.resource & 31);
            return units;
        }

        const HostShader& ShaderFor(uint32_t number)
        {
            if (g_shaders.size() <= number)
                g_shaders.resize(TheTables().shaders.Count() + 1);
            HostShader& shader = g_shaders[number];
            if (!shader.looked)
            {
                shader.looked = true;
                const ShaderInfo& info = TheTables().shaders.Get(number);
                shader.shader = gpu::FindXenosShader(info.Linked());
                if (shader.shader == nullptr)
                    shader.shader = gpu::FindXenosShader(info.Hash());
                shader.samplers = SampledUnits(info);
                if (shader.shader == nullptr)
                    fprintf(stderr,
                        "[wiiu] gx2: no translated shader %016llX (%u bytes at %08X): its draws are skipped\n",
                        (unsigned long long)info.Hash(), info.bytes, info.address);
            }
            return shader;
        }

        const std::vector<StreamLayout>& LayoutsFor(uint32_t number)
        {
            if (g_layouts.size() <= number)
                g_layouts.resize(TheTables().fetchShaders.Count() + 1);
            std::unique_ptr<std::vector<StreamLayout>>& layouts = g_layouts[number];
            if (layouts == nullptr)
            {
                const FetchInfo& fetch = TheTables().fetchShaders.Get(number);
                layouts = std::make_unique<std::vector<StreamLayout>>(
                    BuildLayouts({ fetch.attributes, fetch.attributes + fetch.count }));
                for (uint32_t i = 0; i < fetch.count; i++)
                    if (AttributeBytes(fetch.attributes[i].format) == 0)
                        fprintf(stderr, "[wiiu] gx2: unknown vertex format %03X at location %u\n",
                            fetch.attributes[i].format, fetch.attributes[i].location);
            }
            return *layouts;
        }

        void LogOnce(const char* what, uint32_t value)
        {
            static std::unordered_set<uint64_t> logged;
            if (logged.insert(uint64_t(reinterpret_cast<uintptr_t>(what)) * 31 + value).second)
                fprintf(stderr, "[wiiu] gx2: %s (%X)\n", what, value);
        }

        plume::RenderComparisonFunction Compare(uint32_t function)
        {
            using enum plume::RenderComparisonFunction;
            constexpr plume::RenderComparisonFunction Functions[] = { NEVER, LESS, EQUAL, LESS_EQUAL, GREATER,
                NOT_EQUAL, GREATER_EQUAL, ALWAYS };
            return Functions[function & 7];
        }

        plume::RenderStencilOp StencilOp(uint32_t operation)
        {
            using enum plume::RenderStencilOp;
            constexpr plume::RenderStencilOp Operations[] = { KEEP, ZERO, REPLACE, INCREMENT_AND_CLAMP,
                DECREMENT_AND_CLAMP, INVERT, INCREMENT_AND_WRAP, DECREMENT_AND_WRAP };
            return Operations[operation & 7];
        }

        plume::RenderBlend Blend(uint32_t factor)
        {
            using enum plume::RenderBlend;
            constexpr plume::RenderBlend Factors[] = { ZERO, ONE, SRC_COLOR, INV_SRC_COLOR, SRC_ALPHA, INV_SRC_ALPHA,
                DEST_ALPHA, INV_DEST_ALPHA, DEST_COLOR, INV_DEST_COLOR, SRC_ALPHA_SAT, SRC_ALPHA, INV_SRC_ALPHA,
                BLEND_FACTOR, INV_BLEND_FACTOR, SRC1_COLOR, INV_SRC1_COLOR, SRC1_ALPHA, INV_SRC1_ALPHA, BLEND_FACTOR,
                INV_BLEND_FACTOR };
            return factor < std::size(Factors) ? Factors[factor] : ONE;
        }

        // A colour factor in the alpha equation means the colour's own alpha.
        plume::RenderBlend AlphaBlend(uint32_t factor)
        {
            constexpr uint32_t Alpha[] = { 0, 1, 4, 5, 4, 5, 6, 7, 6, 7, 1, 4, 5, 13, 14, 17, 18, 17, 18 };
            return Blend(factor < std::size(Alpha) ? Alpha[factor] : factor);
        }

        plume::RenderBlendOperation BlendOp(uint32_t operation)
        {
            using enum plume::RenderBlendOperation;
            constexpr plume::RenderBlendOperation Operations[] = { ADD, SUBTRACT, MIN, MAX, REV_SUBTRACT };
            return operation < std::size(Operations) ? Operations[operation] : ADD;
        }

        gpu::BlendState BlendFor(const State& state, uint32_t slot, uint32_t mask)
        {
            const BlendControl control = BlendControl::Unpack(state.blend[slot]);
            gpu::BlendState blend{};
            blend.enabled = ((state.colorControl >> (8 + slot)) & 1) != 0;
            blend.srcColor = Blend(control.colorSource);
            blend.dstColor = Blend(control.colorTarget);
            blend.colorOp = BlendOp(control.colorOp);
            const bool own = control.separateAlpha != 0;
            blend.srcAlpha = AlphaBlend(own ? control.alphaSource : control.colorSource);
            blend.dstAlpha = AlphaBlend(own ? control.alphaTarget : control.colorTarget);
            blend.alphaOp = BlendOp(own ? control.alphaOp : control.colorOp);
            blend.writeMask = uint8_t(mask);
            return blend;
        }

        // The targets the draw writes; false when it writes none (or cannot be drawn).
        bool SetTargets(const State& state, const ShaderInfo* pixel, gpu::DrawDesc& draw, HostTarget* targets[5])
        {
            const bool colorWritten = ((state.colorControl >> 17) & 1) != 0;
            if ((state.colorControl & 0xFF) != 0xCC)
                LogOnce("a raster operation other than copy", state.colorControl & 0xFF);
            uint32_t masks[ColorSlots]{}, used = 0;
            for (uint32_t i = 0; i < ColorSlots; i++)
            {
                masks[i] = colorWritten && pixel != nullptr && state.colorBuffers[i] != 0
                               ? (state.channelMasks >> (i * 4)) & 15
                               : 0;
                // Whole outputs only: the shader mask says which outputs exist, their channels are all exported.
                if (pixel != nullptr && ((pixel->outputs >> (i * 4)) & 15) == 0)
                    masks[i] = 0;
                if (masks[i] != 0)
                    used = i + 1;
            }
            if (used > gpu::MaxRenderTargets)
            {
                LogOnce("more than four colour targets", used);
                used = gpu::MaxRenderTargets;
            }
            HostTarget* size = nullptr;
            for (uint32_t i = 0; i < used; i++)
            {
                HostTarget* target = TargetFor(state.colorBuffers[i]);
                if (target != nullptr && size != nullptr &&
                    (target->width != size->width || target->height != size->height))
                {
                    LogOnce("colour targets of different sizes", i);
                    target = nullptr;
                }
                if (target == nullptr)
                {
                    LogOnce("a colour target is missing below the last one written", i);
                    break;
                }
                size = size != nullptr ? size : target;
                targets[i] = target;
                draw.colorTargets[i] = target->texture;
                draw.blend[i] = BlendFor(state, i, masks[i]);
                draw.colorTargetCount = i + 1;
            }

            const DepthStencil depth = DepthStencil::Unpack(state.depthStencil);
            if (state.depthBuffer != 0 && (depth.depthTest || depth.stencilTest))
            {
                HostTarget* target = TargetFor(state.depthBuffer);
                if (target != nullptr && size != nullptr &&
                    (target->width != size->width || target->height != size->height))
                    LogOnce(
                        "a depth buffer of another size than the colour target", target->width << 16 | target->height);
                if (target != nullptr &&
                    (size == nullptr || (target->width >= size->width && target->height >= size->height)))
                {
                    targets[4] = target;
                    draw.depthTarget = target->texture;
                    gpu::DepthStencilState& out = draw.depthStencil;
                    out.depthEnabled = depth.depthTest != 0;
                    out.depthWrite = depth.depthTest != 0 && depth.depthWrite != 0;
                    out.depthFunction = Compare(depth.depthFunction);
                    out.stencilEnabled = depth.stencilTest != 0;
                    out.stencilReadMask = uint8_t(state.stencilMasks[0]);
                    out.stencilWriteMask = uint8_t(state.stencilMasks[0] >> 8);
                    out.stencilReference = uint8_t(state.stencilMasks[0] >> 16);
                    out.front = { StencilOp(depth.frontPass), StencilOp(depth.frontFail),
                        StencilOp(depth.frontDepthFail), Compare(depth.frontFunction) };
                    out.back = depth.backStencil != 0 ? plume::RenderStencilFaceDesc{ StencilOp(depth.backPass),
                        StencilOp(depth.backFail), StencilOp(depth.backDepthFail), Compare(depth.backFunction) }
                                                      : out.front;
                }
            }
            return draw.colorTargetCount != 0 || draw.depthTarget != nullptr;
        }

        void SetTextures(const uint32_t numbers[TextureUnits], const SamplerWords samplers[TextureUnits], uint32_t used,
            uint32_t units, HostTarget* const targets[5], gpu::Texture** textures,
            plume::RenderComponentMapping* swizzles, gpu::SamplerState* states)
        {
            if ((used >> units) != 0)
                LogOnce("a shader samples more textures than the host binds", used);
            for (uint32_t i = 0; i < units; i++)
            {
                if (((used >> i) & 1) == 0 || numbers[i] == 0)
                    continue;
                const surface::TextureView& view = TheTables().textures.Get(numbers[i]);
                surface::Binding binding = surface::Lookup(view);
                if (binding.texture == nullptr)
                    continue;
                if (binding.srgbInShader)
                    LogOnce("an sRGB target is sampled without its decoding", i);
                if (binding.target)
                {
                    HostTarget* target = FindTarget(binding.texture);
                    if (target != nullptr && (binding.depth || std::find(targets, targets + 5, target) != targets + 5))
                        binding.texture = SampledCopy(*target);
                }
                textures[i] = binding.texture;
                swizzles[i] = binding.swizzle;
                states[i] = HostSampler(samplers[i], view.numMips > 1);
                if (binding.packLevels != 0)
                {
                    const d3d::LodRange range = d3d::PackLodRange(
                        uint32_t(states[i].minLod), uint32_t(states[i].maxLod), binding.packScale, binding.packLevels);
                    states[i].minLod = range.minLod;
                    states[i].maxLod = range.maxLod;
                }
            }
        }

        void SetRaster(const State& state, uint32_t primitive, float scale, gpu::DrawDesc& draw)
        {
            const PolygonControl polygon = PolygonControl::Unpack(state.polygon);
            const bool polygonal =
                primitive != Primitive::Points && primitive != Primitive::Lines && primitive != Primitive::LineStrip;
            draw.raster.cullMode = polygonal && polygon.cullFront  ? plume::RenderCullMode::FRONT
                                   : polygonal && polygon.cullBack ? plume::RenderCullMode::BACK
                                                                   : plume::RenderCullMode::NONE;
            draw.raster.frontFace =
                polygon.clockwise ? plume::RenderFrontFace::CLOCKWISE : plume::RenderFrontFace::COUNTER_CLOCKWISE;
            if (polygon.mode != 0 && (polygon.frontMode != 2 || polygon.backMode != 2))
                LogOnce("polygons drawn as lines or points", state.polygon);
            // The host has one bias: the front faces' unless only back faces are drawn.
            const bool back = polygon.cullFront != 0;
            if (polygonal ? (back ? polygon.offsetBack : polygon.offsetFront) != 0 : polygon.offsetLines != 0)
            {
                const float offset = state.polygonOffset[back ? 2 : 0], slope = state.polygonOffset[back ? 3 : 1];
                draw.raster.depthBias = int32_t(offset < 0 ? std::floor(offset) : std::ceil(offset));
                draw.raster.slopeScaledDepthBias = slope * scale;
            }
        }

        std::vector<uint32_t> g_indices, g_expanded;
        const float g_missing[4] = { 0, 0, 0, 1 };

        // The streams of vertices [first, first + count); per-instance ones at `instance`.
        bool SetVertices(
            const State& state, uint32_t used, uint32_t first, uint32_t count, uint32_t instance, gpu::DrawDesc& draw)
        {
            uint32_t provided = 0;
            draw.inputCount = draw.streamCount = 0;
            draw.swappedTexcoords = 0;
            for (const StreamLayout& layout : LayoutsFor(state.fetchShader))
            {
                const AttribBuffer& buffer = state.attribBuffers[layout.buffer];
                uint32_t read = 0;
                for (const ConvertedAttribute& attribute : layout.attributes)
                    read |= 1u << attribute.source.location;
                read &= used & ~provided;
                if (read == 0 || buffer.address == 0 || buffer.size == 0)
                    continue;
                if (draw.streamCount == gpu::MaxVertexStreams)
                {
                    LogOnce("too many vertex streams", draw.streamCount);
                    break;
                }
                const bool constant = layout.perInstance || buffer.stride == 0;
                const uint32_t divisor = std::max(layout.attributes[0].source.divisor, 1u);
                const uint64_t begin = uint64_t(constant ? instance / divisor : first) * buffer.stride;
                const uint32_t vertices = constant ? 1 : count;
                if (begin >= buffer.size || uint64_t(vertices) * layout.hostStride > UINT32_MAX)
                    continue;
                const uint32_t bytes = uint32_t(std::min<uint64_t>(
                    buffer.size - begin, buffer.stride != 0 ? uint64_t(vertices) * buffer.stride : buffer.size));
                struct Context
                {
                    const StreamLayout* layout;
                    uint32_t bytes, stride, vertices;
                } context{ &layout, bytes, buffer.stride, vertices };
                // The layout's address is its identity: LayoutsFor never frees one.
                const gpu::VertexConversion conversion{
                    uint64_t(reinterpret_cast<uintptr_t>(&layout)) * 0x9E3779B97F4A7C15ull + buffer.stride,
                    vertices * layout.hostStride,
                    [](const void* opaque, const uint8_t* data, uint8_t* destination) {
                        const Context& c = *static_cast<const Context*>(opaque);
                        ConvertVertices(*c.layout, data, c.bytes, c.stride, c.vertices, destination);
                    },
                    &context
                };
                const uint32_t address = buffer.address + uint32_t(begin);
                const gpu::BufferRange range =
                    gpu::CacheConvertedVertices(g_memory.Translate(address), address, bytes, conversion);
                if (range.buffer == nullptr)
                    return false;
                const uint32_t slot = draw.streamCount++;
                draw.streams[slot] = { nullptr, conversion.hostBytes, layout.hostStride, constant, range };
                for (const ConvertedAttribute& attribute : layout.attributes)
                    if (((read >> attribute.source.location) & 1) != 0)
                    {
                        draw.inputs[draw.inputCount++] = { FirstLocation + attribute.source.location, slot,
                            attribute.hostOffset, attribute.host };
                        // An integer comes by value; the shader wants its bits and is told which inputs are some.
                        if (IsInteger(attribute.source.format))
                            draw.swappedTexcoords |= 1u << attribute.source.location;
                    }
                provided |= read;
            }
            if (const uint32_t missing = used & ~provided; missing != 0 && draw.streamCount < gpu::MaxVertexStreams)
            {
                const uint32_t slot = draw.streamCount++;
                draw.streams[slot] = { g_missing, sizeof(g_missing), sizeof(g_missing), true, {} };
                for (uint32_t location = 0; location < MaxLocations; location++)
                    if ((missing >> location) & 1)
                        draw.inputs[draw.inputCount++] = { FirstLocation + location, slot, 0,
                            gpu::Format::R32G32B32A32_FLOAT };
            }
            return true;
        }

        // Everything but the vertices and indices; false when nothing would be drawn.
        bool Prepare(const State& state, uint32_t primitive, gpu::DrawDesc& draw, HostTarget* targets[5])
        {
            memset(static_cast<void*>(&draw), 0, sizeof(draw));
            if (state.vertexShader == 0 || state.fetchShader == 0)
                return false;
            if ((state.clipControl & 1) == 0) // rasterisation off
                return false;
            const PolygonControl polygon = PolygonControl::Unpack(state.polygon);
            const bool lines = primitive == Primitive::Points || primitive == Primitive::Lines ||
                               primitive == Primitive::LineStrip || primitive == Primitive::LineLoop;
            if (polygon.cullFront && polygon.cullBack && !lines)
                return false;
            const ShaderInfo* pixel = state.pixelShader != 0 ? &TheTables().shaders.Get(state.pixelShader) : nullptr;
            if (!SetTargets(state, pixel, draw, targets))
                return false;

            const uint32_t function = state.alphaTest & 7;
            const bool alphaTest = (state.alphaTest & 8) != 0 && function != 7;
            if (alphaTest)
            {
                if (function == 0)
                    return false;
                draw.specConstants |= gpu::SpecConstant::AlphaTest;
                draw.alphaThreshold = state.alphaReference;
                draw.booleans |= function << 16; // read by the translated shaders
            }
            const HostShader& vertexHost = ShaderFor(state.vertexShader);
            draw.vertexShader = vertexHost.shader;
            // Without a colour target the pixel shader only matters when it discards or writes the depth.
            const bool pixelNeeded =
                draw.colorTargetCount != 0 || alphaTest || (pixel != nullptr && (pixel->control & 0x41) != 0);
            if (pixel != nullptr && pixelNeeded)
                draw.pixelShader = ShaderFor(state.pixelShader).shader;
            if (draw.vertexShader == nullptr || (pixel != nullptr && pixelNeeded && draw.pixelShader == nullptr))
                return false;

            const HostTarget& size = *(targets[0] != nullptr ? targets[0] : targets[4]);
            const gpu::TextureDesc& desc = gpu::Desc(size.texture);
            const d3d::AxisScale scale{ float(desc.width) / float(size.width),
                float(desc.height) / float(size.height) };
            const float* v = state.viewport;
            // With z from 0 to w (half z), the depth range is what those two ends map to: the middle of the console's
            // near to far, and far. Otherwise the shader brings -w to w into 0 to w first.
            const bool halfZ = (state.clipControl & 4) != 0;
            draw.viewport = plume::RenderViewport(v[0] * scale.x, v[1] * scale.y, v[2] * scale.x, v[3] * scale.y,
                halfZ ? (v[4] + v[5]) * 0.5f : v[4], v[5]);
            draw.booleans |= halfZ ? 0 : 1;
            const d3d::Rect scissor = d3d::DrawScissor(true,
                { int32_t(state.scissor[0]), int32_t(state.scissor[1]), int32_t(state.scissor[0] + state.scissor[2]),
                    int32_t(state.scissor[1] + state.scissor[3]) },
                scale, int32_t(desc.width), int32_t(desc.height));
            if (scissor.right <= scissor.left || scissor.bottom <= scissor.top)
                return false;
            draw.scissor = plume::RenderRect(scissor.left, scissor.top, scissor.right, scissor.bottom);
            const std::array<float, 2> snap = d3d::EdgeSnap(draw.viewport.x, draw.viewport.y, draw.viewport.width,
                draw.viewport.height, int32_t(desc.width), int32_t(desc.height), scale);
            draw.edgeSnap[0] = snap[0];
            draw.edgeSnap[1] = snap[1];
            draw.positionScale[0] = draw.positionScale[1] = 1.0f;
            draw.resolutionScale = scale.y;
            draw.topology = Topology(primitive);
            SetRaster(state, primitive, scale.y, draw);

            if (draw.pixelShader != nullptr)
                SetTextures(state.pixelTextures, state.pixelSamplers, ShaderFor(state.pixelShader).samplers,
                    gpu::MaxSamplers, targets, draw.textures, draw.swizzles, draw.samplers);
            SetTextures(state.vertexTextures, state.vertexSamplers, vertexHost.samplers, gpu::MaxVertexSamplers,
                targets, draw.vertexTextures, draw.vertexSwizzles, draw.vertexSamplers);
            draw.guestConstants = state.uniforms;
            draw.guestConstantGroups = state.uniformGroups;
            return true;
        }

        void CaptureDraw(const State& state, const gpu::DrawDesc& draw)
        {
            const auto hash = [](uint32_t shader) {
                return shader != 0 ? (unsigned long long)TheTables().shaders.Get(shader).Hash() : 0;
            };
            CaptureText(
                "    drawn: %u vertices, %u streams, vs %016llX ps %016llX, viewport %g %g %g %g (%g to %g), textures",
                draw.count, draw.streamCount, hash(state.vertexShader), hash(state.pixelShader), draw.viewport.x,
                draw.viewport.y, draw.viewport.width, draw.viewport.height, draw.viewport.minDepth,
                draw.viewport.maxDepth);
            for (uint32_t i = 0; i < gpu::MaxSamplers; i++)
                if (draw.textures[i] != nullptr)
                {
                    const gpu::TextureDesc& desc = gpu::Desc(draw.textures[i]);
                    CaptureText(" %u:%ux%u format %u (%08X%s)", i, desc.width, desc.height, uint32_t(desc.format),
                        TheTables().textures.Get(state.pixelTextures[i]).surface.image,
                        FindTarget(draw.textures[i]) != nullptr ? "" : ", memory");
                }
            CaptureText("\n");
        }

        void Submit(const State& state, gpu::DrawDesc& draw, HostTarget* const targets[5])
        {
            for (uint32_t i = 0; i < 4; i++)
                if (targets[i] != nullptr && draw.blend[i].writeMask != 0)
                    targets[i]->written++;
            if (targets[4] != nullptr && (draw.depthStencil.depthWrite || draw.depthStencil.stencilEnabled))
                targets[4]->written++;
            gpu::Draw(draw);
            g_frameDraws++;
            if (CaptureActive())
            {
                CaptureDraw(state, draw);
                CaptureTarget(targets[0] != nullptr ? targets[0] : targets[4], true);
            }
        }

        void DrawExpanded(const State& state, uint32_t primitive, uint32_t base, uint32_t instances,
            gpu::DrawDesc& draw, HostTarget* const targets[5])
        {
            if (primitive == Primitive::Rects)
                LogOnce("rectangles are drawn as one triangle", primitive);
            ExpandIndices(primitive, g_indices, g_expanded);
            if (g_expanded.empty())
                return;
            const auto [least, greatest] = std::minmax_element(g_expanded.begin(), g_expanded.end());
            const uint32_t first = *least, count = *greatest - *least + 1;
            for (uint32_t& index : g_expanded)
                index -= first;
            draw.indices = g_expanded.data();
            draw.indexBytes = uint32_t(g_expanded.size() * 4);
            draw.indices32 = true;
            draw.count = uint32_t(g_expanded.size());
            const uint32_t used = TheTables().shaders.Get(state.vertexShader).attributes;
            for (uint32_t instance = 0; instance < instances; instance++)
                if (SetVertices(state, used, base + first, count, instance, draw))
                    Submit(state, draw, targets);
        }
    }

    void Draw(const State& state, uint32_t primitive, uint32_t count, uint32_t first, uint32_t instances)
    {
        gpu::DrawDesc draw;
        HostTarget* targets[5]{};
        if (count == 0 || !Prepare(state, primitive, draw, targets))
            return;
        if (NeedsExpansion(primitive))
        {
            g_indices.resize(count);
            for (uint32_t i = 0; i < count; i++)
                g_indices[i] = i;
            DrawExpanded(state, primitive, first, instances, draw, targets);
            return;
        }
        draw.count = count;
        const uint32_t used = TheTables().shaders.Get(state.vertexShader).attributes;
        for (uint32_t instance = 0; instance < instances; instance++)
            if (SetVertices(state, used, first, count, instance, draw))
                Submit(state, draw, targets);
    }

    void DrawIndexed(const State& state, uint32_t primitive, uint32_t count, uint32_t type, uint32_t address,
        uint32_t first, uint32_t instances)
    {
        gpu::DrawDesc draw;
        HostTarget* targets[5]{};
        if (count == 0 || address == 0 || !Prepare(state, primitive, draw, targets))
            return;
        const auto source = static_cast<const uint8_t*>(g_memory.Translate(address));
        if (NeedsExpansion(primitive) || !IndicesBigEndian(type) || primitive == Primitive::Rects)
        {
            ReadIndices(type, source, count, g_indices);
            DrawExpanded(state, primitive, first, instances, draw, targets);
            return;
        }
        const bool wide = Indices32(type);
        const uint32_t bytes = count * (wide ? 4 : 2);
        uint32_t least = 0, greatest = 0;
        draw.indicesConverted = gpu::CacheIndices(source, address, bytes, least, greatest, wide);
        if (draw.indicesConverted.buffer == nullptr)
            return;
        draw.indexBytes = bytes;
        draw.indices32 = wide;
        draw.count = count;
        // The streams start at the least vertex the draw reads.
        draw.baseVertex = -int32_t(least);
        const uint32_t used = TheTables().shaders.Get(state.vertexShader).attributes;
        for (uint32_t instance = 0; instance < instances; instance++)
            if (SetVertices(state, used, first + least, greatest - least + 1, instance, draw))
                Submit(state, draw, targets);
    }
}
