#include "wii/gx_gpu.h"
#include "host/atlas_glyphs.h"
#include "wii/gx_texture.h"
#include "wii/memory_map.h"
#include "gpu/draw.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#define XXH_INLINE_ALL
#include <xxhash.h>

namespace wii::gx
{
    namespace
    {
        uint64_t Hash(const uint8_t* bytes, size_t size, uint64_t seed = 0)
        {
            return XXH3_64bits_withSeed(bytes, size, seed);
        }
        gpu::Texture* Target(uint32_t width, uint32_t height, gpu::Format format, uint32_t usage)
        {
            gpu::TextureDesc desc;
            desc.width = width;
            desc.height = height;
            desc.format = format;
            desc.usage = usage;
            return gpu::CreateTexture(desc);
        }
        plume::RenderRect Full() { return { 0, 0, int32_t(EfbWidth), int32_t(EfbHeight) }; }
    }

    bool UseGpuRenderer(bool backendReady, const char* selection)
    {
        return backendReady && (selection == nullptr || strcmp(selection, "gpu") == 0);
    }

    GpuRenderer::GpuRenderer() : m_readback(std::make_unique<Efb>()) {}
    GpuRenderer::~GpuRenderer()
    {
        for (auto& image : m_displays)
            if (image.texture != nullptr)
                gpu::DestroyTexture(image.texture);
        for (auto& entry : m_cache)
            gpu::DestroyTexture(entry.texture);
        for (auto* texture : { m_colour, m_depth, m_depthResolve, m_white })
            if (texture != nullptr)
                gpu::DestroyTexture(texture);
    }
    bool GpuRenderer::Start()
    {
        if (m_colour != nullptr)
            return m_depth != nullptr && m_depthResolve != nullptr && m_white != nullptr;
        if (!gpu::GxAvailable())
            return false;
        m_colour = Target(EfbWidth, EfbHeight, gpu::Format::R8G8B8A8_UNORM,
            gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled);
        m_depth = Target(
            EfbWidth, EfbHeight, gpu::Format::D32_FLOAT, gpu::TextureUsage::DepthStencil | gpu::TextureUsage::Sampled);
        m_depthResolve = Target(
            EfbWidth, EfbHeight, gpu::Format::R32_FLOAT, gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled);
        m_white = Target(1, 1, gpu::Format::R8G8B8A8_UNORM, gpu::TextureUsage::Sampled);
        if (m_colour == nullptr || m_depth == nullptr || m_depthResolve == nullptr || m_white == nullptr)
            return false;
        const uint32_t white = 0xFFFFFFFF;
        gpu::UploadTexture(m_white, &white, 4);
        Clear(0, 0);
        m_cache.reserve(256);
        return true;
    }
    void GpuRenderer::Bp(uint8_t index, uint32_t value) { m_reference.Bp(index, value); }

    gpu::Texture* GpuRenderer::Map(const CommandProcessor& gp, const uint8_t* base, uint32_t map)
    {
        const uint32_t group = map < 4 ? 0x80 + map : 0xA0 + map - 4;
        const uint32_t image = gp.Bp(uint8_t(group + 8)), address = (gp.Bp(uint8_t(group + 0x14)) << 5) & 0x1FFFFFFF;
        const uint32_t width = (image & 1023) + 1, height = ((image >> 10) & 1023) + 1, format = (image >> 20) & 15;
        const uint32_t size = EncodedSize(TextureFormat(format), width, height), cached = address | 0x80000000u;
        if (base == nullptr || size == 0 || !InMemory(cached, size))
            return m_white;
        const bool indexed = format >= 8 && format <= 10;
        const uint32_t palette = indexed ? gp.Bp(uint8_t(group + 0x18)) & 0xFFF : 0;
        const uint32_t offset = (palette & 1023) * 32;
        const uint32_t entries = indexed ? std::min((32768 - offset) / 2, format == 8   ? 16u
                                                                          : format == 9 ? 256u
                                                                                        : 16384u)
                                         : 0;
        uint64_t hash = Hash(base + cached, size);
        // A listed glyph atlas (wii/glyphs.h): cached per style generation, redrawn after its decode.
        const uint64_t content = hash;
        const bool glyphCandidate = !indexed && glyphs::Candidate(width, height);
        if (glyphCandidate)
            hash ^= 0x9E3779B97F4A7C15ull * glyphs::Generation();
        if (indexed)
            hash = Hash(gp.Tlut() + offset, entries * 2, hash);
        CachedTexture* slot = nullptr;
        for (auto& entry : m_cache)
            if (entry.address == address && entry.width == width && entry.height == height && entry.format == format &&
                entry.palette == palette)
            {
                if (entry.hash == hash)
                {
                    ++cacheHits;
                    return entry.texture;
                }
                slot = &entry;
                break;
            }
        m_rgba.resize(size_t(width) * height * 4);
        if (!Decode(TextureFormat(format), base + cached, size, width, height, m_rgba.data(), gp.Tlut() + offset,
                TlutFormat((palette >> 10) & 3), entries))
            return m_white;
        if (glyphCandidate)
            glyphs::Redraw(content, width, height, m_rgba.data());
        if (slot == nullptr)
        {
            // Bound resident memory even when command streams cycle through transient texture addresses.
            if (m_cache.size() == 256)
            {
                gpu::DestroyTexture(m_cache.front().texture);
                m_cache.erase(m_cache.begin());
            }
            auto* texture = Target(width, height, gpu::Format::R8G8B8A8_UNORM, gpu::TextureUsage::Sampled);
            if (texture == nullptr)
                return m_white;
            m_cache.push_back({ address, width, height, format, palette, hash, texture });
            slot = &m_cache.back();
        }
        if (slot->texture == nullptr)
            return m_white;
        slot->hash = hash;
        gpu::UploadTexture(slot->texture, m_rgba.data(), width * 4);
        ++uploads;
        return slot->texture;
    }

    void GpuRenderer::Draw(const CommandProcessor& gp, const uint8_t* base, const DrawCall& draw)
    {
        if ((gp.Bp(0x41) & 3) == 2)
        {
            if (!Readback(*m_readback))
                return;
            m_reference.Draw(gp, base, draw, *m_readback);
            ++fallbackDraws;
            Restore();
            return;
        }
        auto triangles = m_reference.Prepare(gp, base, draw);
        if (triangles.empty())
            return;
        gpu::GxDrawDesc desc;
        desc.colour = m_colour;
        desc.depth = m_depth;
        std::copy_n(gp.BpRegisters(), 256, desc.constants.bp);
        memcpy(desc.constants.registers, m_reference.TevRegisters(), sizeof(desc.constants.registers));
        memcpy(desc.constants.konst, m_reference.KonstRegisters(), sizeof(desc.constants.konst));
        std::fill_n(desc.textures, 8, m_white);
        const uint32_t stages = ((gp.Bp(0) >> 10) & 15) + 1;
        bool used[8]{};
        for (uint32_t stage = 0; stage < stages; ++stage)
        {
            const uint32_t order = gp.Bp(uint8_t(0x28 + stage / 2)) >> ((stage & 1) * 12);
            if ((order & 64) != 0 && !used[order & 7])
            {
                used[order & 7] = true;
                desc.textures[order & 7] = Map(gp, base, order & 7);
            }
        }
        m_vertices.clear();
        for (const auto& triangle : triangles)
            for (const auto* vertex : { &triangle.a, &triangle.b, &triangle.c })
            {
                gpu::GxVertex output;
                const float w = 1 / vertex->inverseW;
                output.position[0] = (vertex->x * 2 / float(EfbWidth) - 1) * w;
                output.position[1] = (1 - vertex->y * 2 / float(EfbHeight)) * w;
                output.position[2] = vertex->z / 16777215.0f * w;
                output.position[3] = w;
                memcpy(output.colour, vertex->colour, sizeof(output.colour));
                memcpy(output.texture, vertex->texture, sizeof(output.texture));
                m_vertices.push_back(output);
            }
        desc.vertices = m_vertices;
        desc.scissor = { std::clamp(int32_t((gp.Bp(0x20) >> 12) & 2047) - 342, 0, int32_t(EfbWidth)),
            std::clamp(int32_t(gp.Bp(0x20) & 2047) - 342, 0, int32_t(EfbHeight)),
            std::clamp(int32_t((gp.Bp(0x21) >> 12) & 2047) - 341, 0, int32_t(EfbWidth)),
            std::clamp(int32_t(gp.Bp(0x21) & 2047) - 341, 0, int32_t(EfbHeight)) };
        if (!gpu::GxDraw(desc) && Readback(*m_readback))
        {
            m_reference.Draw(gp, base, draw, *m_readback);
            ++fallbackDraws;
            Restore();
        }
    }

    void GpuRenderer::Clear(uint32_t colour, uint32_t depth)
    {
        float rgba[4];
        for (uint32_t i = 0; i < 4; ++i)
            rgba[i] = float((colour >> (8 * i)) & 255) / 255;
        gpu::ClearColor(m_colour, rgba);
        gpu::ClearDepthStencil(m_depth, true, false, float(depth & 0xFFFFFF) / 16777215.0f, 0);
    }
    bool GpuRenderer::Readback(Efb& efb, bool depth)
    {
        uint32_t width = 0, height = 0;
        if (!gpu::ReadbackTexture(m_colour, m_pixels, width, height) || width != EfbWidth || height != EfbHeight)
            return false;
        std::copy(m_pixels.begin(), m_pixels.end(), efb.colour);
        if (!depth)
            return true;
        gpu::ResolveDepth(m_depthResolve, 0, 0, m_depth, Full());
        if (!gpu::ReadbackTexture(m_depthResolve, m_pixels, width, height, true))
            return false;
        for (size_t i = 0; i < m_pixels.size(); ++i)
            efb.depth[i] = uint32_t(std::clamp(std::bit_cast<float>(m_pixels[i]) * 16777215.0f, 0.0f, 16777215.0f));
        return true;
    }
    void GpuRenderer::Restore()
    {
        gpu::UploadTexture(m_colour, m_readback->colour, EfbWidth * 4);
        m_depthPixels.resize(EfbWidth * EfbHeight);
        for (size_t i = 0; i < m_depthPixels.size(); ++i)
            m_depthPixels[i] = float(m_readback->depth[i]) / 16777215.0f;
        gpu::UploadTexture(m_depth, m_depthPixels.data(), EfbWidth * 4);
    }
    void GpuRenderer::ClearAfter(const uint32_t bp[256])
    {
        if ((bp[0x52] & copy::ClearAfter) == 0)
            return;
        // The copy shader still reads the EFB; its snapshot must finish before a clear can replace the source.
        gpu::GxFinish();
        const uint32_t left = bp[0x49] & 1023, top = (bp[0x49] >> 10) & 1023;
        const uint32_t width = (bp[0x4A] & 1023) + 1, height = ((bp[0x4A] >> 10) & 1023) + 1;
        const plume::RenderRect rect(int32_t(std::min(left, EfbWidth)), int32_t(std::min(top, EfbHeight)),
            int32_t(std::min(left + width, EfbWidth)), int32_t(std::min(top + height, EfbHeight)));
        if (rect.left >= rect.right || rect.top >= rect.bottom)
            return;
        const float rgba[] = { float(bp[0x4F] & 255) / 255, float((bp[0x50] >> 8) & 255) / 255,
            float(bp[0x50] & 255) / 255, float((bp[0x4F] >> 8) & 255) / 255 };
        gpu::ClearColor(m_colour, rgba, &rect);
        gpu::ClearDepthStencil(m_depth, true, false, float(bp[0x51] & 0xFFFFFF) / 16777215.0f, 0, &rect);
    }

    gpu::Texture* GpuRenderer::CopyTarget(const uint32_t bp[256], uint32_t width, uint32_t height, gpu::Texture* reuse)
    {
        if (reuse != nullptr && (gpu::Desc(reuse).width != width || gpu::Desc(reuse).height != height))
        {
            gpu::DestroyTexture(reuse);
            reuse = nullptr;
        }
        auto* target = reuse != nullptr ? reuse
                                        : Target(width, height, gpu::Format::R8G8B8A8_UNORM,
                                              gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled);
        if (target == nullptr)
            return nullptr;
        gpu::GxDrawDesc desc;
        desc.colour = target;
        std::copy_n(bp, 256, desc.constants.bp);
        desc.constants.bp[0x40] = 0;
        desc.constants.bp[0x41] = 24;
        std::fill_n(desc.textures, 8, m_white);
        desc.textures[0] = m_colour;
        gpu::GxVertex vertices[3]{};
        const float positions[3][4] = { { -1, 1, 0, 1 }, { 3, 1, 0, 1 }, { -1, -3, 0, 1 } };
        for (uint32_t i = 0; i < 3; ++i)
            std::copy_n(positions[i], 4, vertices[i].position);
        desc.vertices = vertices;
        desc.scissor = { 0, 0, int32_t(width), int32_t(height) };
        if (!gpu::GxDraw(desc))
        {
            gpu::DestroyTexture(target);
            return nullptr;
        }
        return target;
    }
    gpu::Texture* GpuRenderer::Display(const uint8_t* base, uint32_t address)
    {
        address &= 0x1FFFFFFF;
        for (size_t i = 0; i < m_displays.size(); ++i)
        {
            auto& image = m_displays[(m_nextDisplay + m_displays.size() - 1 - i) % m_displays.size()];
            if (image.texture != nullptr && image.copy.address == address)
                return Hash(base + (address | 0x80000000u), size_t(image.copy.stride) * image.copy.height) == image.hash
                           ? image.texture
                           : nullptr;
        }
        return nullptr;
    }

    bool GpuRenderer::Copy(const CommandProcessor& gp, uint8_t* base, XfbCopy& display)
    {
        const auto* bp = gp.BpRegisters();
        if (!Readback(*m_readback, (bp[0x43] & 7) == 3))
            return false;
        bool success;
        if ((bp[0x52] & copy::ToXfb) != 0)
        {
            success = CopyToXfb(*m_readback, base, bp, display);
            if (success)
            {
                auto& image = m_displays[m_nextDisplay];
                m_nextDisplay = (m_nextDisplay + 1) % m_displays.size();
                image.copy = display;
                image.hash = Hash(base + (display.address | 0x80000000u), size_t(display.stride) * display.height);
                image.texture = CopyTarget(bp, display.width, display.height, image.texture);
            }
        }
        else
        {
            success = CopyToTexture(*m_readback, base, bp);
            const SampledCopy done = SampledCopyOf(bp);
            if (success && done.size != 0)
            {
                CachedTexture* slot = nullptr;
                for (auto& entry : m_cache)
                    if (entry.address == done.address && entry.width == done.width && entry.height == done.height &&
                        entry.format == done.format && entry.palette == 0)
                    {
                        slot = &entry;
                        break;
                    }
                gpu::Texture* reuse = slot != nullptr ? slot->texture : nullptr;
                if (reuse != nullptr && (gpu::Desc(reuse).usage & gpu::TextureUsage::RenderTarget) == 0)
                {
                    gpu::DestroyTexture(reuse);
                    reuse = nullptr;
                }
                auto* target = CopyTarget(bp, done.width, done.height, reuse);
                if (target != nullptr)
                {
                    const uint64_t hash = Hash(base + (done.address | 0x80000000u), done.size);
                    if (slot != nullptr)
                        *slot = { done.address, done.width, done.height, done.format, 0, hash, target };
                    else
                    {
                        if (m_cache.size() == 256)
                        {
                            gpu::DestroyTexture(m_cache.front().texture);
                            m_cache.erase(m_cache.begin());
                        }
                        m_cache.push_back({ done.address, done.width, done.height, done.format, 0, hash, target });
                    }
                }
                else if (slot != nullptr)
                    m_cache.erase(m_cache.begin() + (slot - m_cache.data()));
            }
        }
        if (success)
            ClearAfter(bp);
        return success;
    }
}
