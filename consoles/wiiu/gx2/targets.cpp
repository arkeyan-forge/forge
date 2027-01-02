#include "d3d/render_scale.h"
#include "wiiu/gx2/state.h"
#include "wiiu/surface/formats.h"
#include "wiiu/surface/surface.h"
#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>

namespace wiiu::gx2
{
    namespace
    {
        // One host texture per piece of guest memory seen as a target of one shape. A game reuses its fast memory for
        // targets of several shapes: each keeps its texture, the last one bound is the one the memory holds.
        using Key =
            std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>; // image, slice, format, w, h, depth
        std::map<Key, std::unique_ptr<HostTarget>> g_targets;
        std::vector<HostTarget*> g_byNumber; // by TargetView number
        std::unordered_map<const gpu::Texture*, HostTarget*> g_byTexture;
        uint64_t g_frame = 0;

        uint32_t MipSize(uint32_t size, uint32_t mip) { return std::max(size >> mip, 1u); }

        HostTarget* Make(const TargetView& view)
        {
            const surface::Surface& s = view.surface;
            const uint32_t image = surface::LevelAddress(s, view.mip);
            const uint32_t width = MipSize(s.width, view.mip), height = MipSize(s.height, view.mip);
            const gpu::Format format =
                view.depth != 0 ? gpu::Format::D32_FLOAT_S8_UINT : surface::FormatOf(s.format, true).format;
            if (format == gpu::Format::UNKNOWN || image == 0)
            {
                fprintf(stderr, "[wiiu] gx2: no host format for a %ux%u target (format %03X, image %08X): not drawn\n",
                    width, height, s.format, image);
                return nullptr;
            }
            std::unique_ptr<HostTarget>& target =
                g_targets[{ image, view.firstSlice, uint32_t(format), width, height, view.depth }];
            if (target != nullptr)
                return target.get();
            target = std::make_unique<HostTarget>();
            target->width = width;
            target->height = height;
            target->depth = view.depth != 0;
            target->image = image;
            target->scale = d3d::TargetScale(width, height, float(gpu::g_settings.resolutionScale));
            gpu::TextureDesc desc{ .width = d3d::HostSize(width, target->scale),
                .height = d3d::HostSize(height, target->scale) };
            desc.format = format;
            desc.usage = target->depth ? gpu::TextureUsage::DepthStencil
                                       : gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled;
            target->texture = gpu::CreateTexture(desc);
            fprintf(stderr,
                "[wiiu] gx2: %s target %08X, %ux%u (x%g), format %03X, tile mode %u, mip %u, slice %u of %u, aa %u\n",
                target->depth ? "depth" : "colour", image, width, height, target->scale, s.format, s.tileMode, view.mip,
                view.firstSlice, s.depth, s.aa);
            if (target->texture == nullptr)
                return nullptr;
            g_byTexture[target->texture] = target.get();
            const float black[4] = {}; // a target may be sampled before its first draw or clear
            if (target->depth)
                gpu::ClearDepthStencil(target->texture, true, true, 1.0f, 0);
            else
                gpu::ClearColor(target->texture, black);
            return target.get();
        }
    }

    HostTarget* TargetAtRest(uint32_t number)
    {
        if (number == 0)
            return nullptr;
        if (g_byNumber.size() <= number)
            g_byNumber.resize(TheTables().targets.Count() + 1);
        HostTarget*& target = g_byNumber[number];
        if (target == nullptr)
            target = Make(TheTables().targets.Get(number));
        if (target == nullptr || target->texture == nullptr)
            return nullptr;
        target->used = g_frame;
        return target;
    }

    HostTarget* TargetFor(uint32_t number)
    {
        HostTarget* target = TargetAtRest(number);
        if (target != nullptr)
        {
            const TargetView& view = TheTables().targets.Get(number);
            surface::RegisterTarget(view.surface, view.mip, view.firstSlice, target->texture, target->depth);
        }
        return target;
    }

    void TargetsFrameDone()
    {
        if (++g_frame % 64 != 0)
            return;
        // A level makes some of its targets in its own heap, at another address each time.
        std::erase_if(g_targets, [](const auto& item) {
            HostTarget* target = item.second.get();
            if (g_frame - target->used <= surface::UnusedFrames || surface::TargetLives(target->texture))
                return false;
            surface::UnregisterTarget(target->texture);
            g_byTexture.erase(target->texture);
            std::ranges::replace(g_byNumber, target, nullptr);
            gpu::DestroyTexture(target->texture);
            gpu::DestroyTexture(target->sample);
            return true;
        });
    }

    HostTarget* FindTarget(const gpu::Texture* texture)
    {
        const auto it = g_byTexture.find(texture);
        return it != g_byTexture.end() ? it->second : nullptr;
    }

    gpu::Texture* SampledCopy(HostTarget& target)
    {
        const gpu::TextureDesc& source = gpu::Desc(target.texture);
        const plume::RenderRect whole(0, 0, int32_t(source.width), int32_t(source.height));
        if (target.sample == nullptr)
        {
            gpu::TextureDesc desc{ .width = source.width, .height = source.height };
            desc.format = target.depth ? gpu::Format::R32_FLOAT : source.format;
            desc.usage = gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled;
            target.sample = gpu::CreateTexture(desc);
            target.sampled = ~0ull;
        }
        if (target.sample != nullptr && target.sampled != target.written)
        {
            target.sampled = target.written;
            if (target.depth)
                gpu::ResolveDepth(target.sample, 0, 0, target.texture, whole);
            else
                gpu::CopyTexture(target.sample, 0, 0, target.texture, whole);
        }
        return target.sample;
    }

    void ClearColor(uint32_t number, const float rgba[4])
    {
        HostTarget* target = TargetFor(number);
        if (target == nullptr || target->depth)
            return;
        target->written++;
        gpu::ClearColor(target->texture, rgba);
        CaptureTarget(target, false);
    }

    void ClearDepth(uint32_t number, uint32_t flags, float depth, uint32_t stencil)
    {
        HostTarget* target = TargetFor(number);
        if (target == nullptr || !target->depth || (flags & 3) == 0)
            return;
        target->written++;
        gpu::ClearDepthStencil(target->texture, (flags & 1) != 0, (flags & 2) != 0, depth, uint8_t(stencil));
    }

    void DepthToTexture(uint32_t depthBuffer, uint32_t destination)
    {
        // The texture's own memory now stands for the depth target: reading it samples a copy of the target as it is
        // when a draw reads it.
        HostTarget* target = TargetFor(depthBuffer);
        const TargetView& to = TheTables().targets.Get(destination);
        if (target != nullptr)
            surface::RegisterTarget(to.surface, to.mip, to.firstSlice, target->texture, true);
        CaptureTarget(target, false);
    }
}
