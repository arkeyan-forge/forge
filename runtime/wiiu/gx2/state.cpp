#include "game.h"
#include "gpu/edge_smoothing.h"
#include "gpu/gpu.h"
#include "wiiu/gx2/gx2.h"
#include "wiiu/gx2/state.h"
#include "wiiu/guest.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <utility>

namespace wiiu::gx2
{
    namespace
    {
        // The registers a context state shadows live here, by the guest structure's address; 0 is the state without one.
        std::map<uint32_t, std::unique_ptr<State>> g_contexts;
        State* g_state = nullptr;
        uint32_t g_uniformVersion = 0;

        State& ContextAt(uint32_t address)
        {
            std::unique_ptr<State>& state = g_contexts[address];
            if (state == nullptr)
            {
                state = std::make_unique<State>();
                state->SetDefaults();
            }
            return *state;
        }

        State& Current()
        {
            if (g_state == nullptr)
                g_state = &ContextAt(0);
            return *g_state;
        }

        void SetUniforms(State& state, uint32_t bank, uint32_t first, const uint32_t* words, uint32_t count)
        {
            if (first >= 1024 || count > 1024 - first)
            {
                static bool logged = false;
                if (!std::exchange(logged, true))
                    fprintf(stderr, "[wiiu] gx2: uniform registers %u + %u past the bank\n", first, count);
                count = first < 1024 ? 1024 - first : 0;
            }
            if (count == 0 || memcmp(&state.uniforms[bank][first], words, size_t(count) * 4) == 0)
                return;
            memcpy(&state.uniforms[bank][first], words, size_t(count) * 4);
            for (uint32_t group = first / 16; group <= (first + count - 1) / 16; group++)
                state.uniformGroups[bank * 64 + group] = ++g_uniformVersion;
        }

        float Float(uint32_t word) { return std::bit_cast<float>(word); }

        EdgeFilter g_edgeFilter;

        // The state to draw with: `state`, or a copy for the game's edge filter (SetEdgeFilter).
        const State& ForDraw(const State& state)
        {
            if (state.pixelShader == 0 || g_edgeFilter.pixelShader == 0 ||
                TheTables().shaders.Get(state.pixelShader).Hash() != g_edgeFilter.pixelShader)
                return state;
            const uint32_t scale = gpu::g_settings.resolutionScale;
            const uint32_t mode = EdgeSmoothing();
            static State& filtered = *new State;
            filtered = state;
            const auto change = [&](uint32_t bank, uint32_t first, uint32_t count, auto&& value) {
                for (uint32_t i = first; i < first + count; i++)
                {
                    const float old = Float(ByteSwap(state.uniforms[bank][i]));
                    const uint32_t word = ByteSwap(std::bit_cast<uint32_t>(float(value(old))));
                    SetUniforms(filtered, bank, i, &word, 1);
                }
            };
            const auto host = [scale](float step) { return step / float(scale); };
            const bool thresholds = g_edgeFilter.threshold != 0;
            const float reach = thresholds || mode == edgesmoothing::Game ? 1.0f
                                : mode == edgesmoothing::Off              ? 0.0f // every sample is the pixel itself
                                                                          : 0.5f;
            change(0, g_edgeFilter.vertexTexel, 2, host);
            change(1, g_edgeFilter.pixelSteps, g_edgeFilter.pixelStepCount,
                [&](float step) { return host(step) * reach; });
            if (thresholds && mode != edgesmoothing::Game)
            {
                const bool off = mode == edgesmoothing::Off;
                change(1, g_edgeFilter.threshold, 1,
                    [off](float) { return off ? edgesmoothing::OffThreshold : edgesmoothing::LightThreshold; });
                change(1, g_edgeFilter.minimum, 1,
                    [off](float) { return off ? edgesmoothing::OffMinimum : edgesmoothing::LightMinimum; });
            }
            return filtered;
        }
    }

    void SetEdgeFilter(const EdgeFilter& filter) { g_edgeFilter = filter; }

    uint32_t EdgeSmoothing()
    {
        return edgesmoothing::Resolve(
            edgesmoothing::Mode(gpu::g_settings.edgeSmoothing), gpu::g_settings.resolutionScale, ::game::InMenuLevel());
    }

    Tables& TheTables()
    {
        static Tables& tables = *new Tables; // the guest's threads use it until the process ends
        return tables;
    }

    std::unique_lock<std::recursive_mutex> Lock()
    {
        static std::recursive_mutex& mutex = *new std::recursive_mutex;
        return std::unique_lock(mutex);
    }

    void State::SetDefaults()
    {
        // The registers GX2SetDefaultState writes; textures, shaders, buffers and uniforms keep their values.
        scissor[0] = scissor[1] = 0;
        scissor[2] = scissor[3] = 8192;
        clipControl = 1 | 2 | 0; // rasterised, clipped, z from -w to w
        alphaTest = 1;           // off, LESS
        alphaReference = 0;
        const BlendControl over{ 4, 5, 0, 1, 4, 5, 0 }; // source alpha over
        std::fill_n(blend, ColorSlots, over.Pack());
        colorControl = 0xCC | 1u << 17; // copy, no blending, colour written
        channelMasks = 0xFFFFFFFF;
        const DepthStencil depth{ 1, 1, 1, 0, 0, 7, 2, 2, 2, 7, 2, 2, 2 };
        depthStencil = depth.Pack();
        stencilMasks[0] = stencilMasks[1] = 0xFF | 0xFF << 8 | 1 << 16;
        polygon = PolygonControl{ 0, 0, 0, 0, 2, 2, 0, 0, 0 }.Pack();
        std::fill_n(polygonOffset, 5, 0.0f);
        for (uint32_t& group : uniformGroups)
            if (group == 0)
                group = ++g_uniformVersion;
    }

    gpu::SamplerState HostSampler(const SamplerWords& sampler, bool mipmapped)
    {
        using namespace samplerbits;
        const uint32_t w = sampler.words[0];
        const auto address = [&](uint32_t axis) {
            switch (Get(w, Clamp + axis * 3, 3))
            {
            case 0: return plume::RenderTextureAddressMode::WRAP;
            case 1: return plume::RenderTextureAddressMode::MIRROR;
            case 3:
            case 5:
            case 7: return plume::RenderTextureAddressMode::MIRROR_ONCE;
            case 6: return plume::RenderTextureAddressMode::BORDER;
            default: return plume::RenderTextureAddressMode::CLAMP;
            }
        };
        const auto filter = [&](uint32_t at) {
            return Get(w, at, 2) == 0 ? plume::RenderFilter::NEAREST : plume::RenderFilter::LINEAR;
        };
        gpu::SamplerState state{};
        state.minFilter = filter(Min);
        state.magFilter = filter(Mag);
        const uint32_t mip = Get(w, Mip, 2);
        state.mipFilter = mip == 2 ? plume::RenderMipmapMode::LINEAR : plume::RenderMipmapMode::NEAREST;
        state.addressU = address(0);
        state.addressV = address(1);
        state.addressW = address(2);
        // shortcut: a colour the game makes itself (3) is transparent black too, until one shows on a picture
        const uint32_t border = Get(w, Border, 2);
        state.borderColor = border == 1   ? plume::RenderBorderColor::OPAQUE_BLACK
                            : border == 2 ? plume::RenderBorderColor::OPAQUE_WHITE
                                          : plume::RenderBorderColor::TRANSPARENT_BLACK;
        const bool linear =
            state.minFilter == plume::RenderFilter::LINEAR && state.magFilter == plume::RenderFilter::LINEAR;
        // The player's anisotropy raises what the game asks for, on mipmapped textures only: one without mips is a target
        // read at computed coordinates or a table.
        state.maxAnisotropy =
            linear && mipmapped ? std::max(1u << std::min(Get(w, Aniso, 3), 4u), gpu::g_settings.anisotropy) : 1;
        state.minLod = float(sampler.words[1] & 0xFFFF) / 64.0f;
        state.maxLod = mip == 0 ? state.minLod : float(sampler.words[1] >> 16) / 64.0f;
        state.mipLodBias = Float(sampler.words[2]);
        return state;
    }

    void ExecuteList(uint32_t address, uint32_t bytes)
    {
        const auto list = static_cast<const uint8_t*>(g_memory.Translate(address));
        if (!ForEachCommand(list, bytes, [](uint32_t header, const uint32_t* words) { Execute(header, words); }))
        {
            static uint32_t logged = 0;
            if (logged++ < 8)
                fprintf(stderr, "[wiiu] gx2: the display list at %08X (%u bytes) is not one of ours\n", address, bytes);
        }
    }

    void Execute(uint32_t header, const uint32_t* w)
    {
        State& state = Current();
        const uint32_t extra = ExtraOf(header), count = WordsOf(header);
        if (CaptureActive())
            CaptureCommand(header, w);
        switch (OpOf(header))
        {
        case Op::Nop:
        case Op::Count: break;
        case Op::CallList: ExecuteList(w[0], w[1]); break;
        case Op::Context: g_state = &ContextAt(w[0]); break;
        case Op::SetupContext:
            g_state = &ContextAt(w[0]);
            g_state->SetDefaults();
            break;
        case Op::DefaultState: state.SetDefaults(); break;
        case Op::VertexUniforms: SetUniforms(state, 0, w[0], w + 1, count - 1); break;
        case Op::PixelUniforms: SetUniforms(state, 1, w[0], w + 1, count - 1); break;
        case Op::VertexUniformBlock:
        case Op::PixelUniformBlock:
        {
            // shortcut: uniform blocks are not bound, only the Mii library uses them; add them if a shader reads one.
            static bool logged = false;
            if (!std::exchange(logged, true))
                fprintf(stderr, "[wiiu] gx2: a uniform block (slot %u, %u bytes) is not supported\n", extra, w[0]);
            break;
        }
        case Op::AttribBuffer:
            if (extra < 16)
                state.attribBuffers[extra] = { w[0], w[1], w[2] };
            break;
        case Op::FetchShader: state.fetchShader = w[0]; break;
        case Op::VertexShader: state.vertexShader = w[0]; break;
        case Op::PixelShader: state.pixelShader = w[0]; break;
        case Op::VertexTexture:
            if (extra < TextureUnits)
                state.vertexTextures[extra] = w[0];
            break;
        case Op::PixelTexture:
            if (extra < TextureUnits)
                state.pixelTextures[extra] = w[0];
            break;
        case Op::VertexSampler:
            if (extra < TextureUnits)
                state.vertexSamplers[extra] = { { w[0], w[1], w[2] } };
            break;
        case Op::PixelSampler:
            if (extra < TextureUnits)
                state.pixelSamplers[extra] = { { w[0], w[1], w[2] } };
            break;
        case Op::ColorBuffer:
            if (extra < ColorSlots)
                state.colorBuffers[extra] = w[0];
            break;
        case Op::DepthBuffer: state.depthBuffer = w[0]; break;
        case Op::Viewport: memcpy(state.viewport, w, sizeof(state.viewport)); break;
        case Op::Scissor:
            state.scissor[0] = w[0] & 0xFFFF;
            state.scissor[1] = w[0] >> 16;
            state.scissor[2] = w[1] & 0xFFFF;
            state.scissor[3] = w[1] >> 16;
            break;
        case Op::DepthRange:
            state.viewport[4] = Float(w[1]) - Float(w[0]);
            state.viewport[5] = Float(w[1]) + Float(w[0]);
            break;
        case Op::ClipControl: state.clipControl = w[0]; break;
        case Op::AlphaTest:
            state.alphaTest = w[0];
            state.alphaReference = Float(w[1]);
            break;
        case Op::BlendControl:
            if (extra < ColorSlots)
                state.blend[extra] = w[0];
            break;
        case Op::ColorControl: state.colorControl = w[0]; break;
        case Op::ChannelMasks: state.channelMasks = w[0]; break;
        case Op::DepthStencil: state.depthStencil = w[0]; break;
        case Op::StencilMask:
            state.stencilMasks[0] = w[0];
            state.stencilMasks[1] = w[1];
            break;
        case Op::Polygon: state.polygon = w[0]; break;
        case Op::PolygonOffset: memcpy(state.polygonOffset, w, sizeof(state.polygonOffset)); break;
        case Op::Draw: Draw(ForDraw(state), extra, w[0], w[1], w[2]); break;
        case Op::DrawIndexed: DrawIndexed(ForDraw(state), extra, w[0], w[1], w[2], w[3], w[4]); break;
        case Op::ClearColor:
        {
            const float rgba[4] = { Float(w[1]), Float(w[2]), Float(w[3]), Float(w[4]) };
            ClearColor(w[0], rgba);
            break;
        }
        case Op::ClearDepth: ClearDepth(w[0], extra, Float(w[1]), w[2]); break;
        case Op::CopyToScan: ScanOut(w[0], extra); break;
        case Op::DepthToTexture: DepthToTexture(w[0], w[1]); break;
        case Op::CopySurface:
        {
            const TargetView &source = TheTables().targets.Get(w[0]), &target = TheTables().targets.Get(w[1]);
            surface::CopySurface(
                source.surface, source.mip, source.firstSlice, target.surface, target.mip, target.firstSlice);
            break;
        }
        case Op::CopySurfaceEx:
        {
            const TargetView &source = TheTables().targets.Get(w[0]), &target = TheTables().targets.Get(w[1]);
            const uint32_t rects = (count - 2) / 6;
            std::vector<surface::CopyRect> from(rects);
            std::vector<std::array<int32_t, 2>> to(rects);
            for (uint32_t i = 0; i < rects; i++)
            {
                memcpy(&from[i], w + 2 + i * 6, 16);
                memcpy(&to[i], w + 2 + i * 6 + 4, 8);
            }
            surface::CopySurfaceEx(source.surface, source.mip, source.firstSlice, target.surface, target.mip,
                target.firstSlice, rects, from.data(), reinterpret_cast<const int32_t (*)[2]>(to.data()));
            break;
        }
        case Op::Invalidate: surface::Invalidate(w[0], w[1], w[2]); break;
        case Op::SampleClock: g_memory.Write<uint64_t>(w[0], Now()); break;
        }
    }
}
