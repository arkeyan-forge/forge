#include "host_renderer.h"
#include "gpu/draw.h"
#include "host/texture_pack.h"
#include "host/atlas_glyphs.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>

#define XXH_INLINE_ALL
#include <xxhash.h>

namespace ctr::pica
{
    static_assert(
        sizeof(Vertex) == sizeof(gpu::PicaVertex) && offsetof(Vertex, uv12) == offsetof(gpu::PicaVertex, uv12));
    static_assert(sizeof(Tables::entries) == sizeof(gpu::PicaTables) && Tables::Fog == gpu::PicaTables::Fog);

    namespace
    {
        constexpr uint32_t VramStart = 0x18000000, VramEnd = 0x18600000;
        constexpr uint64_t KeptLists = 1800; // a texture not drawn for that many command lists goes

        constexpr uint32_t PackFormat = 0x40; // past the Xbox 360's and the Wii U's numbers in a pack file's name

        gpu::Format PackHostFormat(dds::Format format)
        {
            switch (format)
            {
            case dds::Format::BC1: return gpu::Format::BC1_UNORM;
            case dds::Format::BC2: return gpu::Format::BC2_UNORM;
            case dds::Format::BC3: return gpu::Format::BC3_UNORM;
            case dds::Format::BC4: return gpu::Format::BC4_UNORM;
            case dds::Format::BC5: return gpu::Format::BC5_UNORM;
            default: return gpu::Format::R8G8B8A8_UNORM;
            }
        }

        void UploadPack(gpu::Texture* texture, const texpack::Replacement& pack)
        {
            for (uint32_t level = 0; level < pack.info.levels; level++)
                gpu::UploadTextureAsync(texture, level, 0, [&pack, level](uint8_t* out, uint32_t pitch) {
                    std::vector<uint8_t> data;
                    if (!texpack::ReadLevel(pack, level, data))
                        return;
                    const dds::LevelSize size =
                        dds::SizeOfLevel(pack.info.format, pack.info.width, pack.info.height, level);
                    for (uint32_t row = 0; row < size.rows; row++)
                        memcpy(out + size_t(row) * pitch, data.data() + size_t(row) * size.rowBytes,
                            std::min(size.rowBytes, pitch));
                });
        }

        unsigned DepthBytes(unsigned format) { return format == 0 ? 2 : format == 2 ? 3 : format == 3 ? 4 : 0; }
        // The buffers' colour formats have 2 and 3 the other way round than the transfers and the screens.
        unsigned Swapped(unsigned format) { return format == 2 ? 3 : format == 3 ? 2 : format; }
        bool HasAlpha(unsigned format) { return format == 0 || format == 3 || format == 4; }

        // Small floats of the lights' registers: `exponentBits` and `mantissaBits`, under a sign.
        float SmallFloat(uint32_t value, unsigned exponentBits, unsigned mantissaBits)
        {
            const uint32_t mantissa = value & ((1u << mantissaBits) - 1),
                           exponent = (value >> mantissaBits) & ((1u << exponentBits) - 1);
            if (exponent == 0 && mantissa == 0)
                return 0;
            const float magnitude = std::ldexp(1.0f + float(mantissa) / float(1u << mantissaBits),
                int(exponent) - int((1u << (exponentBits - 1)) - 1));
            return (value >> (exponentBits + mantissaBits)) & 1 ? -magnitude : magnitude;
        }
        float Fixed(uint32_t value) { return float(int32_t(value << 19) >> 19) / 2048.0f; } // 1.1.11 bits

        using Compare = plume::RenderComparisonFunction;
        constexpr Compare Comparisons[8] = { Compare::NEVER, Compare::ALWAYS, Compare::EQUAL, Compare::NOT_EQUAL,
            Compare::LESS, Compare::LESS_EQUAL, Compare::GREATER, Compare::GREATER_EQUAL };
        using StencilOp = plume::RenderStencilOp;
        constexpr StencilOp StencilOps[8] = { StencilOp::KEEP, StencilOp::ZERO, StencilOp::REPLACE,
            StencilOp::INCREMENT_AND_CLAMP, StencilOp::DECREMENT_AND_CLAMP, StencilOp::INVERT,
            StencilOp::INCREMENT_AND_WRAP, StencilOp::DECREMENT_AND_WRAP };

        using Blend = plume::RenderBlend;
        using BlendOp = plume::RenderBlendOperation;
        // A buffer without alpha reads as opaque.
        Blend Factor(unsigned factor, bool alpha, bool targetAlpha)
        {
            switch (factor)
            {
            case 0: return Blend::ZERO;
            case 1: return Blend::ONE;
            case 2: return alpha ? Blend::SRC_ALPHA : Blend::SRC_COLOR;
            case 3: return alpha ? Blend::INV_SRC_ALPHA : Blend::INV_SRC_COLOR;
            case 4: return alpha ? targetAlpha ? Blend::DEST_ALPHA : Blend::ONE : Blend::DEST_COLOR;
            case 5: return alpha ? targetAlpha ? Blend::INV_DEST_ALPHA : Blend::ZERO : Blend::INV_DEST_COLOR;
            case 6: return Blend::SRC_ALPHA;
            case 7: return Blend::INV_SRC_ALPHA;
            case 8: return targetAlpha ? Blend::DEST_ALPHA : Blend::ONE;
            case 9: return targetAlpha ? Blend::INV_DEST_ALPHA : Blend::ZERO;
            case 10:
            case 12: return Blend::BLEND_FACTOR; // 12 is the constant's alpha: Draw gives it in every channel
            case 11:
            case 13: return Blend::INV_BLEND_FACTOR;
            default: return alpha ? Blend::ONE : Blend::SRC_ALPHA_SAT;
            }
        }
        BlendOp Operation(unsigned equation)
        {
            return equation == 1   ? BlendOp::SUBTRACT
                   : equation == 2 ? BlendOp::REV_SUBTRACT
                   : equation == 3 ? BlendOp::MIN
                   : equation == 4 ? BlendOp::MAX
                                   : BlendOp::ADD;
        }

        plume::RenderTextureAddressMode Address(unsigned mode)
        {
            using Mode = plume::RenderTextureAddressMode;
            return mode == 0 ? Mode::CLAMP : mode == 1 ? Mode::BORDER : mode == 2 ? Mode::WRAP : Mode::MIRROR;
        }

        // Whether a draw paints its whole viewport black: the end of a fade, which a game leaves up while a movie plays
        // on the other screen, or a screen with nothing on it. Only the ways the games draw it, over everything: an
        // opaque picture times black, or a black of its own.
        bool Curtain(const Registers& r, const gpu::BlendState& blend, std::span<const Vertex> vertices,
            std::span<const uint16_t> triangles)
        {
            const unsigned stage = StageRegister(0), format = r[TextureFormatRegister(0)] & 15;
            const bool opaque = format == 1 || format == 3 || format == 12;
            const bool faded = opaque && (r[stage] & 0xff) == 0x03 && (r[stage + 2] & 15) == 1;
            const bool plain =
                !blend.enabled && (r[stage] & 15) == 14 && (r[stage + 2] & 15) == 0 && (r[stage + 3] & 0xffffff) == 0;
            if (triangles.size() != 6 || (blend.writeMask & 7) != 7 || (r[0xe0] & 7) == 5 || !(faded || plain) ||
                (r[stage + 1] & 0xff) != 0 ||
                (blend.enabled && (blend.srcColor != Blend::SRC_ALPHA || blend.dstColor != Blend::INV_SRC_ALPHA)) ||
                (r[0x68] & 0x3ff) != 0)
                return false;
            for (unsigned later = 1; later < 6; ++later)
                if (!StagePasses(r, later))
                    return false;
            float low[2] = { INFINITY, INFINITY }, high[2] = { -INFINITY, -INFINITY };
            for (const uint16_t corner : triangles)
            {
                const Vertex& vertex = vertices[corner];
                // What rounds to black and opaque: the games' fades stop just short of them.
                constexpr float Step = 0.5f / 255;
                if ((faded && (std::max({ vertex.colour[0], vertex.colour[1], vertex.colour[2] }) > Step ||
                                  vertex.colour[3] < 1 - Step)) ||
                    vertex.position[3] <= 0)
                    return false;
                for (unsigned axis = 0; axis < 2; ++axis)
                {
                    const float at = vertex.position[axis] / vertex.position[3];
                    low[axis] = std::min(low[axis], at);
                    high[axis] = std::max(high[axis], at);
                }
            }
            return std::max(low[0], low[1]) <= -0.995f && std::min(high[0], high[1]) >= 0.995f;
        }
    }

    HostRenderer::HostRenderer(Memory memory) : m_memory(std::move(memory)) {}
    HostRenderer::~HostRenderer()
    {
        for (const auto& surface : m_surfaces)
            gpu::DestroyTexture(surface->texture);
        for (const auto& [key, cached] : m_textures)
            gpu::DestroyTexture(cached.texture);
    }

    void HostRenderer::Warn(unsigned bit, const char* text)
    {
        if (m_warned & (1u << bit))
            return;
        m_warned |= 1u << bit;
        std::fprintf(stderr, "[pica] %s\n", text);
    }

    void HostRenderer::Configure(unsigned scale, float widen)
    {
        std::lock_guard lock(m_lock);
        scale = std::max(scale, 1u);
        if (scale == m_scale && widen == m_widen)
            return;
        m_scale = scale;
        m_widen = widen;
        for (const auto& surface : m_surfaces) // drawn again at the new size within a frame or two
            gpu::DestroyTexture(surface->texture);
        m_surfaces.clear();
    }

    size_t HostRenderer::Textures()
    {
        std::lock_guard lock(m_lock);
        return m_surfaces.size() + m_textures.size();
    }

    void HostRenderer::Begin()
    {
        std::lock_guard lock(m_lock);
        if (SweepDue(++m_time, m_swept))
            std::erase_if(m_textures, [this](const auto& entry) {
                if (m_time - entry.second.used < KeptLists)
                    return false;
                gpu::DestroyTexture(entry.second.texture);
                return true;
            });
    }

    // ---- The pictures --------------------------------------------------------------------------------------------

    uint64_t HostRenderer::Hash(uint32_t start, uint32_t end) const
    {
        const uint8_t* bytes = m_memory(start, end - start);
        return bytes != nullptr ? XXH3_64bits(bytes, end - start) : 0;
    }

    // Only the GPU's own commands write in VRAM, and they say so (Filled, Written).
    bool HostRenderer::Current(const Surface& surface) const
    {
        return (surface.start >= VramStart && surface.end <= VramEnd) ||
               Hash(surface.start, surface.end) == surface.memory;
    }

    unsigned HostRenderer::HostLength(const Surface& surface) const
    {
        return surface.wide ? unsigned(std::lround(float(surface.height * surface.scale) * m_widen / 2)) * 2
                            : surface.height * surface.scale;
    }
    float HostRenderer::Row(const Surface& surface, float row) const
    {
        const float half = float(surface.height) / 2;
        return float(HostLength(surface)) / 2 + (row - half) * float(surface.scale);
    }

    void HostRenderer::Forget(uint32_t start, uint32_t end)
    {
        std::erase_if(m_surfaces, [&](const std::unique_ptr<Surface>& surface) {
            if (surface->end <= start || surface->start >= end)
                return false;
            gpu::DestroyTexture(surface->texture);
            return true;
        });
    }

    HostRenderer::Surface* HostRenderer::Exact(
        uint32_t address, unsigned width, unsigned height, unsigned bytes, bool depth, bool linear)
    {
        const uint64_t size = uint64_t(width) * height * bytes;
        for (const auto& s : m_surfaces)
            if (s->start == address && s->width == width && s->height == height && s->depth == depth &&
                s->linear == linear && s->end - s->start == size)
                return s.get();
        return nullptr;
    }

    HostRenderer::Surface* HostRenderer::Make(
        uint32_t address, unsigned width, unsigned height, unsigned format, bool depth, bool linear)
    {
        const uint32_t end = address + width * height * (depth ? DepthBytes(format) : PixelBytes(format));
        Forget(address, end);
        auto surface = std::make_unique<Surface>();
        surface->start = address;
        surface->end = end;
        surface->width = width;
        surface->height = height;
        surface->format = format;
        surface->depth = depth;
        surface->linear = linear;
        surface->scale = m_scale;
        surface->wide = height == TopLength && m_widen > 1;
        surface->texture = gpu::CreateTexture({ .width = width * m_scale,
            .height = HostLength(*surface),
            .format = depth ? gpu::Format::D32_FLOAT_S8_UINT : gpu::Format::R8G8B8A8_UNORM,
            .usage = depth ? gpu::TextureUsage::DepthStencil
                           : gpu::TextureUsage::RenderTarget | gpu::TextureUsage::Sampled });
        if (surface->texture == nullptr)
            return nullptr;
        m_surfaces.push_back(std::move(surface));
        return m_surfaces.back().get();
    }

    HostRenderer::Surface* HostRenderer::Target(
        uint32_t address, unsigned width, unsigned height, unsigned format, bool depth)
    {
        const unsigned bytes = depth ? DepthBytes(format) : PixelBytes(format);
        if (bytes == 0 || m_memory(address, size_t(width) * height * bytes) == nullptr)
            return nullptr;
        if (Surface* surface = Exact(address, width, height, bytes, depth, false))
        {
            if (Current(*surface))
            {
                surface->format = format;
                return surface;
            }
        }
        Surface* surface = Make(address, width, height, format, depth, false);
        if (surface != nullptr)
            Load(*surface);
        return surface;
    }

    // What memory holds: nearly always one fill's value.
    void HostRenderer::Load(Surface& surface)
    {
        const uint32_t size = surface.end - surface.start;
        const uint8_t* bytes = m_memory(surface.start, size);
        const unsigned pixel = surface.depth ? DepthBytes(surface.format) : PixelBytes(surface.format);
        surface.memory = Hash(surface.start, surface.end);
        if (surface.depth || memcmp(bytes, bytes + pixel, size - pixel) == 0)
        {
            Clear(surface, 0, surface.height);
            return;
        }
        m_texels.resize(size_t(surface.width) * surface.height);
        DecodeTexture(bytes, surface.width, surface.height, Swapped(surface.format), m_texels.data());
        gpu::Texture* image = gpu::CreateTexture(
            { .width = surface.width, .height = surface.height, .format = gpu::Format::R8G8B8A8_UNORM });
        gpu::UploadTexture(image, m_texels.data(), surface.width * 4);
        gpu::PicaCopy({ .source = image,
            .target = surface.texture,
            .area = plume::RenderRect(0, int32_t(std::lround(Row(surface, 0))), int32_t(surface.width * surface.scale),
                int32_t(std::lround(Row(surface, float(surface.height))))),
            .nearest = true });
        gpu::DestroyTexture(image);
        surface.blankFrom = surface.blankTo = 0;
    }

    // The rows a fill gave one value, read from the first of them.
    void HostRenderer::Clear(Surface& surface, unsigned firstRow, unsigned rows)
    {
        const unsigned pixel = surface.depth ? DepthBytes(surface.format) : PixelBytes(surface.format);
        const uint8_t* bytes = m_memory(surface.start + firstRow * surface.width * pixel, pixel);
        const bool whole = firstRow == 0 && rows == surface.height;
        const plume::RenderRect area(0, firstRow == 0 ? 0 : int32_t(std::lround(Row(surface, float(firstRow)))),
            int32_t(surface.width * surface.scale),
            firstRow + rows == surface.height ? int32_t(HostLength(surface))
                                              : int32_t(std::lround(Row(surface, float(firstRow + rows)))));
        if (surface.depth)
        {
            uint32_t value = 0;
            for (unsigned i = 0; i < std::min(pixel, 3u); ++i)
                value |= uint32_t(bytes[i]) << (8 * i);
            gpu::ClearDepthStencil(surface.texture, true, true, float(value) / (pixel == 2 ? 65535.0f : 16777215.0f),
                pixel == 4 ? bytes[3] : 0, whole ? nullptr : &area);
            return;
        }
        const Colour colour = DecodeColour(bytes, surface.format);
        if ((colour[0] | colour[1] | colour[2]) != 0)
            surface.blankFrom = surface.blankTo = 0;
        else if (whole || surface.blankTo == 0)
        {
            surface.blankFrom = firstRow;
            surface.blankTo = firstRow + rows;
        }
        const float rgba[4] = { float(colour[0]) / 255, float(colour[1]) / 255, float(colour[2]) / 255,
            float(colour[3]) / 255 };
        gpu::ClearColor(surface.texture, rgba, whole ? nullptr : &area);
    }

    void HostRenderer::Filled(uint32_t start, uint32_t end)
    {
        std::lock_guard lock(m_lock);
        ++m_time;
        for (const auto& surface : m_surfaces)
        {
            if (surface->end <= start || surface->start >= end)
                continue;
            const uint32_t rowBytes = (surface->end - surface->start) / surface->height,
                           step = surface->linear ? 1 : 8; // a tiled buffer's bytes go 8 rows at a time
            const uint32_t from = std::max(start, surface->start) - surface->start,
                           to = std::min(end, surface->end) - surface->start;
            const uint32_t first = (from + rowBytes * step - 1) / (rowBytes * step) * step,
                           last = to / (rowBytes * step) * step;
            if (last > first)
                Clear(*surface, first, last - first);
            surface->memory = Hash(surface->start, surface->end);
        }
    }

    void HostRenderer::Written(uint32_t start, uint32_t end)
    {
        std::lock_guard lock(m_lock);
        ++m_time;
        Forget(start, end);
    }

    // ---- Copies --------------------------------------------------------------------------------------------------

    bool HostRenderer::Copy(const Transfer& t)
    {
        std::lock_guard lock(m_lock);
        ++m_time;
        Surface* from = nullptr;
        for (const auto& surface : m_surfaces)
            if (t.input >= surface->start && t.input < surface->end)
                from = surface.get();
        const unsigned bytes = PixelBytes(t.inputFormat), outputBytes = PixelBytes(t.outputFormat);
        if (from == nullptr || from->depth || from->linear != t.linearInput || from->width != t.inputWidth ||
            from->end - from->start != from->width * from->height * bytes || !Current(*from))
            return false;
        // Where the input starts in the picture: a tile's column and row, or a line's.
        const uint32_t texel = (t.input - from->start) / bytes, block = t.linearInput ? 1 : 8;
        const uint32_t inBlocks = texel / (block * block), across = from->width / block;
        const unsigned x = inBlocks % across * block, y = inBlocks / across * block;
        // The right eye's half of a side-by-side picture is never shown.
        if (from->width == ScreenWidth * 2 && x >= ScreenWidth)
            return true;
        const unsigned width = t.width * t.scaleX, height = t.height * t.scaleY;
        if (x + width > from->width || y + height > from->height)
            return false;
        if (t.width * t.height < ScreenWidth * BottomLength && t.linearOutput)
            Warn(0, "a small picture copied in rows, which the program may read itself: not written to memory");

        Surface* to = Exact(t.output, t.width, t.height, outputBytes, false, t.linearOutput);
        if (to == nullptr || to->scale != m_scale)
            to = Make(t.output, t.width, t.height, t.outputFormat, false, t.linearOutput);
        // Making it may have dropped the source, when they overlap.
        if (to == nullptr || std::none_of(m_surfaces.begin(), m_surfaces.end(),
                                 [from](const std::unique_ptr<Surface>& surface) { return surface.get() == from; }))
            return false;
        to->format = t.outputFormat;
        const float length = float(HostLength(*from));
        const bool whole = y == 0 && height == from->height;
        const float top = whole ? 0 : Row(*from, float(y)) / length,
                    bottom = whole ? 1 : Row(*from, float(y + height)) / length;
        gpu::PicaCopy({ .source = from->texture,
            .target = to->texture,
            .area = plume::RenderRect(0, 0, int32_t(t.width * to->scale), int32_t(HostLength(*to))),
            .corner = { float(x) / float(from->width), t.flip ? bottom : top },
            .across = { float(width) / float(from->width), 0 },
            .down = { 0, t.flip ? top - bottom : bottom - top },
            .opaque = !HasAlpha(t.outputFormat) });
        to->blankFrom = 0;
        to->blankTo = y >= from->blankFrom && y + height <= from->blankTo ? to->height : 0;
        to->memory = Hash(to->start, to->end);
        return true;
    }

    bool HostRenderer::Show(uint32_t physical, unsigned length, gpu::Texture* target, const plume::RenderRect& area)
    {
        std::lock_guard lock(m_lock);
        for (const auto& surface : m_surfaces)
            if (surface->start == physical && surface->linear && surface->width == ScreenWidth &&
                surface->height == length)
            {
                if (!Current(*surface))
                    return false;
                if (surface->blankFrom == 0 && surface->blankTo == length)
                    return true;
                // The LCD scans the columns, from the bottom left corner.
                gpu::PicaCopy({ .source = surface->texture,
                    .target = target,
                    .area = area,
                    .corner = { 1, 0 },
                    .across = { 0, 1 },
                    .down = { -1, 0 },
                    .opaque = true });
                return true;
            }
        return false;
    }

    // ---- Draws ---------------------------------------------------------------------------------------------------

    bool HostRenderer::Wants(const Registers& r)
    {
        // The right eye of the top screen, beside the left one's in a buffer twice as wide.
        return (r[0x11e] & 2047) != ScreenWidth * 2 || (r[0x68] & 1023) < ScreenWidth;
    }

    gpu::Texture* HostRenderer::Texture(
        const Registers& r, unsigned unit, const Surface& target, gpu::SamplerState& sampler, float* place)
    {
        const unsigned base = TextureRegister(unit), format = r[TextureFormatRegister(unit)] & 15;
        const unsigned width = (r[base + 1] >> 16) & 2047, height = r[base + 1] & 2047;
        const uint32_t config = r[base + 2], lod = r[base + 3], address = (r[base + 4] & 0xfffffff) * 8;
        place[0] = place[1] = 1;
        place[2] = place[3] = 0;
        const unsigned type = unit == 0 ? (config >> 28) & 7 : 0;
        if (width == 0 || height == 0 || format > 13 || type == 5)
            return nullptr;
        if (type != 0 && type != 3)
        {
            Warn(1, "a cube or shadow texture requested; drawn without");
            return nullptr;
        }

        using Filter = plume::RenderFilter;
        const bool mipped = ((lod >> 16) & 15) != 0;
        sampler.magFilter = config & 2 ? Filter::LINEAR : Filter::NEAREST;
        sampler.minFilter = config & 4 ? Filter::LINEAR : Filter::NEAREST;
        sampler.mipFilter = config & (1 << 24) ? plume::RenderMipmapMode::LINEAR : plume::RenderMipmapMode::NEAREST;
        sampler.addressU = Address((config >> 12) & 3);
        sampler.addressV = Address((config >> 8) & 3);
        sampler.addressW = plume::RenderTextureAddressMode::CLAMP;
        const uint32_t border = r[base];
        sampler.borderColor = (border >> 24) < 128       ? plume::RenderBorderColor::TRANSPARENT_BLACK
                              : (border & 0x808080) != 0 ? plume::RenderBorderColor::OPAQUE_WHITE
                                                         : plume::RenderBorderColor::OPAQUE_BLACK;
        sampler.minLod = float((lod >> 24) & 15);
        sampler.maxLod = float((lod >> 16) & 15);
        if (mipped && sampler.minFilter == Filter::LINEAR && sampler.magFilter == Filter::LINEAR)
            sampler.maxAnisotropy = std::max(gpu::g_settings.anisotropy, 1u);

        // A picture drawn here.
        const uint32_t size = uint32_t(TextureSize(width, height, format));
        for (const auto& surface : m_surfaces)
        {
            if (address < surface->start || address >= surface->end || !Current(*surface))
                continue;
            if (surface.get() == &target || surface->depth || surface->linear || surface->start != address ||
                surface->width != width || format > 4 ||
                (surface->end - surface->start) / (surface->width * surface->height) != PixelBytes(Swapped(format)))
            {
                Warn(2, "a texture inside a picture of another shape; read from memory");
                continue;
            }
            // A widened picture is only drawn over the whole widened screen: all of it, then.
            if (!surface->wide)
                place[1] = float(height) / float(surface->height);
            return surface->texture;
        }

        const uint8_t* bytes = m_memory(address, size);
        if (bytes == nullptr)
            return nullptr;
        unsigned levels =
            std::min(unsigned((lod >> 16) & 15) + 1, unsigned(std::bit_width(std::min(width, height))) - 2);
        levels = std::max(levels, 1u); // no level under 8 texels
        uint32_t all = 0;
        for (unsigned level = 0; level < levels; ++level)
            all += uint32_t(TextureSize(width >> level, height >> level, format));
        if (m_memory(address, all) == nullptr)
        {
            levels = 1;
            all = size;
        }
        const uint64_t key = uint64_t(address) | uint64_t(format) << 32 | uint64_t(width) << 36 |
                             uint64_t(height) << 47 | uint64_t(levels) << 58;
        CachedTexture& cached = m_textures[key];
        cached.used = m_time;
        if (cached.texture != nullptr && cached.checked == m_time)
            return cached.texture;
        cached.checked = m_time;
        const uint64_t hash = XXH3_64bits(bytes, all);
        const uint32_t glyphs = wii::glyphs::Candidate(width, height) ? wii::glyphs::Generation() : 0;
        if (cached.texture == nullptr || cached.hash != hash || cached.glyphs != glyphs)
        {
            cached.hash = hash;
            cached.glyphs = glyphs;
            Upload(cached, bytes, width, height, format, levels);
        }
        return cached.texture;
    }

    void HostRenderer::Upload(
        CachedTexture& cached, const uint8_t* bytes, unsigned width, unsigned height, unsigned format, unsigned levels)
    {
        const auto make = [&cached](const gpu::TextureDesc& desc) {
            if (cached.texture != nullptr)
            {
                const gpu::TextureDesc& now = gpu::Desc(cached.texture);
                if (now.width == desc.width && now.height == desc.height && now.mipLevels == desc.mipLevels &&
                    now.format == desc.format)
                    return;
                gpu::DestroyTexture(cached.texture);
            }
            cached.texture = gpu::CreateTexture(desc);
        };
        for (unsigned level = 0; level < levels; ++level)
        {
            const unsigned w = width >> level, h = height >> level;
            const size_t size = TextureSize(w, h, format);
            m_texels.resize(size_t(w) * h);
            DecodeTexture(bytes, w, h, format, m_texels.data());
            if (level == 0)
            {
                if (cached.glyphs != 0)
                {
                    constexpr uint32_t Larger = wii::glyphs::Larger;
                    const std::vector<uint32_t> redrawn = wii::glyphs::RedrawLarger(wii::glyphs::Hash(bytes, size), w,
                        h, { reinterpret_cast<const uint32_t*>(m_texels.data()), m_texels.size() });
                    if (!redrawn.empty())
                    {
                        make({ .width = w * Larger, .height = h * Larger, .format = gpu::Format::R8G8B8A8_UNORM });
                        gpu::UploadTexture(cached.texture, redrawn.data(), w * Larger * 4, 0);
                        return;
                    }
                }
                if (texpack::Active())
                {
                    auto* rgba = reinterpret_cast<uint8_t*>(m_texels.data());
                    const uint64_t name = texpack::ContentHash(PackFormat | format, w, h, rgba, m_texels.size() * 4);
                    if (texpack::ShouldDump(name))
                        texpack::Dump(name, dds::Format::RGBA8, w, h, { rgba, rgba + m_texels.size() * 4 });
                    const texpack::Replacement* pack = texpack::Find(name);
                    texpack::NoteLookup(pack != nullptr);
                    if (pack != nullptr)
                    {
                        make({ .width = pack->info.width,
                            .height = pack->info.height,
                            .mipLevels = pack->info.levels,
                            .format = PackHostFormat(pack->info.format) });
                        UploadPack(cached.texture, *pack);
                        return;
                    }
                }
                make({ .width = width, .height = height, .mipLevels = levels, .format = gpu::Format::R8G8B8A8_UNORM });
            }
            gpu::UploadTexture(cached.texture, m_texels.data(), w * 4, level);
            bytes += size;
        }
    }

    // A flat picture that reaches the screen's edges reaches the widened screen's; the rest keeps its proportions.
    std::span<const Vertex> HostRenderer::Widen(std::span<const Vertex> vertices, std::span<const uint16_t> triangles)
    {
        constexpr float Edge = 0.995f, Past = 1.005f;
        const float w = vertices[triangles[0]].position[3];
        if (w <= 0)
            return vertices;
        for (const uint16_t corner : triangles)
            if (std::abs(vertices[corner].position[3] - w) > w * 1e-5f) // flat, but for the rounding of its matrices
                return vertices;
        m_edges.assign(vertices.begin(), vertices.end());
        for (size_t i = 0; i + 2 < triangles.size(); i += 3)
        {
            float low = INFINITY, high = -INFINITY;
            for (unsigned k = 0; k < 3; ++k)
            {
                const float y = vertices[triangles[i + k]].position[1] / w;
                low = std::min(low, y);
                high = std::max(high, y);
            }
            const bool across = low <= -Edge && high >= Edge;
            for (unsigned k = 0; k < 3; ++k)
            {
                const float y = vertices[triangles[i + k]].position[1], reach = std::abs(y / w);
                if (reach >= Edge && (across || reach <= Past))
                    // All the way: what lay within half a console pixel of the edge would show as a line here.
                    m_edges[triangles[i + k]].position[1] = std::copysign(std::max(std::abs(y), w), y) * m_widen;
            }
        }
        return m_edges;
    }

    void HostRenderer::Draw(
        const Registers& r, const Tables& tables, std::span<const Vertex> vertices, std::span<const uint16_t> triangles)
    {
        std::lock_guard lock(m_lock);
        const unsigned width = r[0x11e] & 2047, height = ((r[0x11e] >> 12) & 1023) + 1;
        const unsigned format = Swapped((r[0x117] >> 16) & 7), depthFormat = r[0x116] & 3;
        if (width == 0 || PixelBytes(format) == 0 || DepthBytes(depthFormat) == 0)
            return;
        gpu::PicaDrawDesc draw;

        // What it writes.
        const uint32_t mask = r[0x107], stencil = r[0x105], blending = r[0x101];
        const bool targetAlpha = HasAlpha(format);
        draw.blend.writeMask = (r[0x113] & 15) != 0 ? uint8_t((mask >> 8) & (targetAlpha ? 15 : 7)) : 0;
        const bool depthWrite = (mask & (1 << 12)) != 0 && (r[0x115] & 2) != 0;
        draw.depthStencil.depthEnabled = (mask & 1) != 0 || depthWrite;
        draw.depthStencil.depthWrite = depthWrite;
        draw.depthStencil.depthFunction = (mask & 1) != 0 ? Comparisons[(mask >> 4) & 7] : Compare::ALWAYS;
        draw.depthStencil.stencilEnabled = (stencil & 1) != 0 && depthFormat == 3;
        draw.depthStencil.stencilReadMask = uint8_t(stencil >> 24);
        draw.depthStencil.stencilWriteMask = (r[0x115] & 1) != 0 ? uint8_t(stencil >> 8) : 0;
        draw.depthStencil.stencilReference = uint8_t(stencil >> 16);
        draw.depthStencil.front = { .passOp = StencilOps[(r[0x106] >> 8) & 7],
            .failOp = StencilOps[r[0x106] & 7],
            .depthFailOp = StencilOps[(r[0x106] >> 4) & 7],
            .compareFunction = Comparisons[(stencil >> 4) & 7] };
        draw.depthStencil.back = draw.depthStencil.front;
        if ((r[0x100] & (1 << 8)) != 0)
        {
            const unsigned factors[4] = { (blending >> 16) & 15, (blending >> 20) & 15, (blending >> 24) & 15,
                (blending >> 28) & 15 };
            draw.blend.srcColor = Factor(factors[0], false, targetAlpha);
            draw.blend.dstColor = Factor(factors[1], false, targetAlpha);
            draw.blend.srcAlpha = Factor(factors[2], true, targetAlpha);
            draw.blend.dstAlpha = Factor(factors[3], true, targetAlpha);
            draw.blend.colorOp = Operation(blending & 7);
            draw.blend.alphaOp = Operation((blending >> 8) & 7);
            draw.blend.enabled = draw.blend.srcColor != Blend::ONE || draw.blend.dstColor != Blend::ZERO ||
                                 draw.blend.srcAlpha != Blend::ONE || draw.blend.dstAlpha != Blend::ZERO ||
                                 draw.blend.colorOp != BlendOp::ADD || draw.blend.alphaOp != BlendOp::ADD;
            const bool alphaOnly = factors[0] >= 12 || factors[1] == 12 || factors[1] == 13;
            for (unsigned i = 0; i < 4; ++i)
                draw.blendFactor[i] = float((r[0x103] >> (alphaOnly ? 24 : i * 8)) & 255) / 255;
        }
        else if (const unsigned logic = r[0x102] & 15; logic == 6)
            draw.blend.writeMask = 0; // the buffer as it was
        else if (logic != 3)
        {
            // Only the operations a blend can stand for.
            draw.blend.enabled = true;
            draw.blend.colorOp = draw.blend.alphaOp = BlendOp::ADD;
            draw.blend.srcColor = draw.blend.srcAlpha = logic == 1   ? Blend::DEST_COLOR
                                                        : logic == 0 ? Blend::ZERO
                                                                     : Blend::ONE;
            draw.blend.dstColor = draw.blend.dstAlpha = logic == 9 || logic == 4 ? Blend::ONE : Blend::ZERO;
            if (logic == 1)
                draw.blend.srcAlpha = Blend::DEST_ALPHA;
            Warn(3, "a logic operation between colours; drawn as a blend");
        }
        if (draw.blend.writeMask == 0 && !draw.depthStencil.depthWrite &&
            (!draw.depthStencil.stencilEnabled || draw.depthStencil.stencilWriteMask == 0))
            return;

        // Where: the buffers, the viewport, the scissor.
        Surface* colour = Target((r[0x11d] & 0xfffffff) * 8, width, height, format, false);
        const Surface* colourWas = colour;
        Surface* depth = Target((r[0x11c] & 0xfffffff) * 8, width, height, depthFormat, true);
        if (depth == nullptr || colour == nullptr ||
            std::none_of(m_surfaces.begin(), m_surfaces.end(),
                [colourWas](const std::unique_ptr<Surface>& surface) { return surface.get() == colourWas; }))
        {
            Warn(4, "a draw without its own colour and depth buffers skipped");
            return;
        }
        draw.colour = colour->texture;
        draw.depth = depth->texture;
        const float scale = float(colour->scale), length = float(HostLength(*colour));
        const float viewWidth = Float24(r[0x41]) * 2, viewHeight = Float24(r[0x43]) * 2;
        const float left = float(r[0x68] & 1023), bottom = float((r[0x68] >> 16) & 1023);
        if (draw.blend.writeMask != 0)
        {
            const bool black = Curtain(r, draw.blend, vertices, triangles);
            colour->blankTo = black ? unsigned(std::max(float(height) - bottom, 0.0f)) : 0;
            colour->blankFrom = black ? unsigned(std::max(float(height) - bottom - viewHeight, 0.0f)) : 0;
        }
        const bool full = colour->wide && bottom == 0 && viewHeight == float(TopLength);
        draw.viewport = full ? plume::RenderViewport(left * scale, 0, viewWidth * scale, length)
                             : plume::RenderViewport(left * scale, Row(*colour, float(height) - bottom - viewHeight),
                                   viewWidth * scale, viewHeight * scale);
        draw.scissor = plume::RenderRect(0, 0, int32_t(float(width) * scale), int32_t(length));
        if ((r[0x65] & 3) == 3)
        {
            const float x0 = float(r[0x66] & 1023), y0 = float((r[0x66] >> 16) & 1023), x1 = float(r[0x67] & 1023) + 1,
                        y1 = float((r[0x67] >> 16) & 1023) + 1;
            draw.scissor.left = int32_t(x0 * scale);
            draw.scissor.right = std::min(draw.scissor.right, int32_t(x1 * scale));
            if (y1 < float(height))
                draw.scissor.top = std::max(0, int32_t(std::lround(Row(*colour, float(height) - y1))));
            if (y0 > 0)
                draw.scissor.bottom =
                    std::min(draw.scissor.bottom, int32_t(std::lround(Row(*colour, float(height) - y0))));
        }
        else if ((r[0x65] & 3) == 1)
            Warn(5, "a scissor that keeps the outside requested; ignored");
        if (r[0x47] & 1)
            Warn(6, "a clipping plane requested; ignored");
        draw.cull = (r[0x40] & 3) == 1   ? plume::RenderCullMode::FRONT
                    : (r[0x40] & 3) == 2 ? plume::RenderCullMode::BACK
                                         : plume::RenderCullMode::NONE;
        if (full)
            vertices = Widen(vertices, triangles);

        // The pixels.
        gpu::PicaConstants& c = draw.constants;
        const bool mapped = (r[0x4c] & 1) != 0;
        c.position[0] = mapped ? Float24(r[0x4d]) : -1;
        c.position[1] = mapped ? Float24(r[0x4e]) : 0;
        c.position[2] = full ? 1 / m_widen : 1;
        draw.wBuffer = (r[0x6d] & 1) == 0;
        // The stages that pass go, but for those between two when one reads the buffer, which counts them.
        bool buffered = false;
        for (unsigned stage = 1; stage < 6; ++stage)
            for (unsigned i = 0; i < 6; ++i)
                buffered |= ((r[StageRegister(stage)] >> ((i < 3 ? 0 : 16) + (i % 3) * 4)) & 15) == 13;
        unsigned stages = 0, last = 0;
        for (unsigned stage = 0; stage < 6; ++stage)
        {
            const bool passes = StagePasses(r, stage);
            if (passes && !buffered)
                continue;
            const unsigned at = StageRegister(stage), place = stages++;
            if (!passes)
                last = stages;
            uint32_t sources = r[at];
            if (stage == 0) // no stage before it: the third source stands for the previous one, black for the buffer
                for (const unsigned group : { 0u, 16u })
                {
                    const uint32_t third = (sources >> (group + 8)) & 15;
                    const uint32_t instead = third == 13 || third == 15 ? 12 : third;
                    for (unsigned i = 0; i < 3; ++i)
                        if (const uint32_t id = (sources >> (group + i * 4)) & 15; id == 15 || id == 13)
                            sources = (sources & ~(15u << (group + i * 4))) | (id == 15 ? instead : 12u)
                                                                                  << (group + i * 4);
                }
            c.stages[place][0] = sources;
            c.stages[place][1] = r[at + 1];
            c.stages[place][2] = r[at + 2];
            c.stages[place][3] = r[at + 4];
            c.constants[place] = r[at + 3];
        }
        stages = last;
        c.constants[6] = r[0xfd];
        c.mode[0] = stages;
        c.mode[1] = r[0x104];
        c.mode[2] = r[0xe0];
        unsigned used = UsedTextures(r);
        if ((r[0xe0] & 7) == 5)
        {
            c.mode[0] |= gpu::PicaFog | ((r[0xe0] & (1 << 16)) != 0 ? gpu::PicaFogFlip : 0u);
            c.fog[0] = r[0xe1];
        }
        else if ((r[0xe0] & 7) == 7)
            Warn(7, "gas requested; drawn without");
        if ((r[0x8f] & 1) != 0)
        {
            c.mode[0] |= gpu::PicaLit;
            c.mode[3] = (r[0x1c2] & 7) + 1;
            c.lighting[0] = r[0x1c3];
            c.lighting[1] = r[0x1c4];
            c.lighting[2] = r[0x1c0];
            for (unsigned i = 0; i < 3; ++i)
                c.lutInput[i] = r[0x1d0 + i];
            if ((r[0x1c3] >> 28 & 3) != 0)
                used |= 1u << std::min((r[0x1c3] >> 22) & 3, 2u);
            for (unsigned slot = 0; slot < c.mode[3]; ++slot)
            {
                const unsigned light = (r[0x1d9] >> (slot * 4)) & 7, at = 0x140 + light * 16;
                gpu::PicaLight& l = c.lights[slot];
                l.position[0] = SmallFloat(r[at + 4] & 0xffff, 5, 10);
                l.position[1] = SmallFloat(r[at + 4] >> 16, 5, 10);
                l.position[2] = SmallFloat(r[at + 5] & 0xffff, 5, 10);
                l.position[3] = float(r[at + 9] & 1);
                l.spot[0] = Fixed(r[at + 6]);
                l.spot[1] = Fixed(r[at + 6] >> 16);
                l.spot[2] = Fixed(r[at + 7]);
                l.attenuation[0] = SmallFloat(r[at + 10] & 0xfffff, 7, 12);
                l.attenuation[1] = SmallFloat(r[at + 11] & 0xfffff, 7, 12);
                std::copy_n(&r[at], 4, l.colours);
                l.config[0] = r[at + 9];
                l.config[1] = light;
            }
        }
        if ((c.mode[0] & (gpu::PicaFog | gpu::PicaLit)) != 0)
        {
            draw.tables = reinterpret_cast<const gpu::PicaTables*>(tables.entries.data());
            draw.tablesVersion = tables.version;
        }
        if (auto plain =
                (c.mode[0] & gpu::PicaLit) == 0 ? Plain(c.stages[0][0], c.stages[0][1], c.stages[0][2]) : std::nullopt)
        {
            draw.plain = stages <= 4;
            for (unsigned stage = 1; stage < stages && draw.plain; ++stage)
                draw.plain = plain->Multiply(c.stages[stage][0], c.stages[stage][1], c.stages[stage][2]);
            if (draw.plain)
            {
                c.stages[5][0] = plain->operands;
                c.stages[5][1] = plain->images | plain->unit[0] << 4 | plain->unit[1] << 8;
                c.stages[5][2] = plain->factors;
                c.stages[5][3] = plain->products;
            }
        }
        if ((r[0x83] >> 28 & 7) == 3)
            c.mode[0] |= gpu::PicaProject;
        if ((r[0x80] & (1 << 13)) != 0)
            c.mode[0] |= gpu::PicaUnit2Shares;
        for (unsigned unit = 0; unit < 3; ++unit)
        {
            if ((used & (1u << unit)) == 0 || (r[0x80] & (1u << unit)) == 0)
                continue;
            draw.textures[unit] = Texture(r, unit, *colour, draw.samplers[unit], c.textureScale[unit]);
            if (draw.textures[unit] != nullptr)
                c.mode[0] |= gpu::PicaTextures << unit;
        }

        draw.vertices = { reinterpret_cast<const gpu::PicaVertex*>(vertices.data()), vertices.size() };
        draw.indices = triangles;
        gpu::PicaDraw(draw);
        ++m_draws;
    }
}
