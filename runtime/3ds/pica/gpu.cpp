#include "gpu.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

namespace ctr::pica
{
    namespace
    {
        uint32_t Load(const uint8_t* p)
        {
            return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
        }
        Vec Packed(const uint32_t* p)
        {
            // The first word written holds w and the top of z, the last the bottom of y and x.
            return { Float24(p[2] & 0xffffff), Float24(((p[1] & 65535) << 8) | (p[2] >> 24)),
                Float24(((p[0] & 255) << 16) | (p[1] >> 16)), Float24(p[0] >> 8) };
        }
    }
    uint8_t* Gpu::Map(uint64_t address, uint64_t size) const
    {
        const bool valid = (address >= 0x18000000 && address + size <= 0x18600000) ||
                           (address >= 0x20000000 && address + size <= 0x28000000);
        if (!valid || size > 0x8000000 || !m_memory)
            return nullptr;
        return m_memory(uint32_t(address), size_t(size));
    }
    void Gpu::Warn(unsigned bit, const char* text)
    {
        if (m_warned & (1u << bit))
            return;
        m_warned |= 1u << bit;
        std::fprintf(stderr, "[pica] %s\n", text);
    }
    void Gpu::RunCommandList(uint32_t physical, uint32_t size, const uint8_t* data)
    {
        const uint8_t* p = data ? data : Map(physical, size);
        if (!p || (physical & 7) || (size & 7))
        {
            ++m_faults;
            return;
        }
        uint64_t offset = 0;
        unsigned jumps = 0;
        while (offset + 8 <= size)
        {
            const uint32_t value = Load(p + offset), header = Load(p + offset + 4);
            const unsigned id = header & 65535, extra = (header >> 20) & 2047;
            const uint64_t bytes = (uint64_t(extra) + 2) * 4;
            if (offset + bytes > size)
            {
                ++m_faults;
                return;
            }
            uint32_t mask = 0;
            for (unsigned i = 0; i < 4; ++i)
                if (header & (1u << (16 + i)))
                    mask |= 255u << (i * 8);
            Write(id, value, mask);
            if (id == 0x10 && mask)
                return;
            unsigned last = id;
            for (unsigned i = 0; i < extra; ++i)
            {
                last = id + ((header >> 31) ? i + 1 : 0);
                Write(last, Load(p + offset + 8 + i * 4), mask);
            }
            offset += (bytes + 7) & ~uint64_t(7);
            // A write to 0x23c or 0x23d goes on with the list its channel names (0x238 or 0x239 its size, 0x23a or
            // 0x23b its address, both in 8 bytes).
            const unsigned channel = id == 0x23c || last == 0x23c ? 0 : id == 0x23d || last == 0x23d ? 1 : 2;
            if (channel < 2 && mask)
            {
                if (++jumps > 65536)
                {
                    ++m_faults;
                    return;
                }
                physical = m_regs[0x23a + channel] << 3;
                size = m_regs[0x238 + channel] << 3;
                p = Map(physical, size);
                if (!p)
                {
                    ++m_faults;
                    return;
                }
                offset = 0;
            }
        }
    }
    void Gpu::Write(unsigned id, uint32_t value, uint32_t mask)
    {
        if (id >= m_regs.size())
        {
            ++m_faults;
            return;
        }
        value = (m_regs[id] & ~mask) | (value & mask);
        m_regs[id] = value;
        if (!mask)
            return;
        if (id == 0x2cb)
            m_regs[0x2cb] &= 4095;
        if (id >= 0x2cc && id <= 0x2d3)
        {
            m_shader.code[m_regs[0x2cb]++ & 4095] = value;
        }
        if (id >= 0x2d6 && id <= 0x2dd)
        {
            m_shader.descriptors[m_regs[0x2d5]++ & 127] = value;
        }
        if (id == 0x2b0)
            m_shader.booleans = uint16_t(value);
        if (id >= 0x2b1 && id <= 0x2b4)
            for (unsigned i = 0; i < 4; ++i)
                m_shader.integers[id - 0x2b1][i] = uint8_t(value >> (i * 8));
        if (id == 0x2c0)
            m_uniformWords = 0;
        if (id >= 0x2c1 && id <= 0x2c8)
        {
            m_uniformUpload[m_uniformWords++] = value;
            const unsigned words = (m_regs[0x2c0] >> 31) ? 4 : 3;
            if (m_uniformWords == words)
            {
                const unsigned uniform = m_regs[0x2c0] & 255;
                if (uniform < 96)
                {
                    if (words == 3)
                        m_shader.floats[uniform] = Packed(m_uniformUpload.data());
                    else
                        for (unsigned i = 0; i < 4; ++i)
                            m_shader.floats[uniform][3 - i] = std::bit_cast<float>(m_uniformUpload[i]);
                }
                m_regs[0x2c0] = (m_regs[0x2c0] & ~255u) | ((uniform + 1) & 255);
                m_uniformWords = 0;
            }
        }
        if (id == 0x232)
            m_fixedWords = 0;
        if (id == 0x242)
            m_immediateIndex = 0;
        if (id >= 0x233 && id <= 0x235)
        {
            m_fixedUpload[m_fixedWords++] = value;
            if (m_fixedWords == 3)
            {
                const Vec fixed = Packed(m_fixedUpload.data());
                m_fixedWords = 0;
                const unsigned index = m_regs[0x232] & 15;
                if (index == 15)
                {
                    m_immediate[m_immediateIndex++] = fixed;
                    if (m_immediateIndex == ((m_regs[0x242] & 15) + 1))
                    {
                        Vertex vertex;
                        const Shaded shaded = Transform(m_immediate, vertex);
                        if (shaded == Shaded::Ok)
                            Submit(vertex);
                        else if (shaded == Shaded::Failed)
                            ++m_faults;
                        Flush();
                        m_immediateIndex = 0;
                    }
                }
                else
                {
                    m_fixed[index] = fixed;
                    m_regs[0x232] = (index + 1) & 15;
                }
            }
        }
        if (id == 0x25f)
        {
            m_vertexCount = 0;
            m_immediateIndex = 0;
        }
        if ((id == 0x22e || id == 0x22f) && value)
        {
            Draw(id == 0x22f);
            Flush();
        }
    }
    void Gpu::MemoryFill(uint32_t start, uint32_t end, uint32_t value, uint32_t control)
    {
        if (end <= start)
        {
            ++m_faults;
            return;
        }
        const unsigned mode = (control >> 8) & 3;
        const unsigned bytes = mode == 2 ? 4 : mode ? 3 : 2;
        uint8_t* p = Map(start, uint64_t(end) - start);
        if (!p)
        {
            ++m_faults;
            return;
        }
        // One period of every value size (12 bytes), then copies of what is written, doubling each time.
        const uint64_t size = uint64_t(end) - start;
        uint64_t done = std::min<uint64_t>(size, 12);
        for (uint64_t i = 0; i < done; ++i)
            p[i] = uint8_t(value >> ((i % bytes) * 8));
        while (done < size)
        {
            const uint64_t count = std::min(done, size - done);
            memcpy(p + done, p, count);
            done += count;
        }
    }
    void Gpu::TextureCopy(
        uint32_t input, uint32_t output, uint32_t size, uint32_t inDim, uint32_t outDim, uint32_t flags)
    {
        (void)flags;
        const uint64_t iw = (inDim & 65535) * 16ull, ow = (outDim & 65535) * 16ull;
        const uint64_t ig = (inDim >> 16) * 16ull, og = (outDim >> 16) * 16ull;
        if ((!iw && ig) || (!ow && og))
        {
            ++m_faults;
            return;
        }
        const uint64_t ispan = size + (size && iw ? (size - 1) / iw * ig : 0),
                       ospan = size + (size && ow ? (size - 1) / ow * og : 0);
        const uint8_t* src = Map(input, ispan);
        uint8_t* dst = Map(output, ospan);
        if (!src || !dst)
        {
            ++m_faults;
            return;
        }
        std::vector<uint8_t> snapshot(size);
        for (uint64_t i = 0; i < size; ++i)
            snapshot[i] = src[i + (iw ? i / iw * ig : 0)];
        for (uint64_t i = 0; i < size; ++i)
            dst[i + (ow ? i / ow * og : 0)] = snapshot[i];
    }
    void Gpu::DisplayTransfer(uint32_t input, uint32_t output, uint32_t inDim, uint32_t outDim, uint32_t flags)
    {
        const unsigned iw = inDim & 65535, ih = inDim >> 16;
        const unsigned inf = (flags >> 8) & 7, outf = (flags >> 12) & 7, ib = PixelBytes(inf), ob = PixelBytes(outf),
                       scale = (flags >> 24) & 3;
        const unsigned sx = scale ? 2 : 1, sy = scale == 2 ? 2 : 1;
        const unsigned ow = (outDim & 65535) / sx, oh = (outDim >> 16) / sy;
        const bool linearInput = (flags & 2) && !(flags & (1 << 5)), linearOutput = !(flags & 2) && !(flags & (1 << 5));
        if (!iw || !ih || !ow || !oh || !ib || !ob || scale > 2 || uint64_t(ow) * sx > iw || uint64_t(oh) * sy > ih)
        {
            ++m_faults;
            return;
        }
        auto span = [](unsigned w, unsigned h, bool linear) {
            return linear ? uint64_t(w) * h : uint64_t((w + 7) / 8) * ((h + 7) / 8) * 64;
        };
        const uint8_t* src = Map(input, span(iw, ih, linearInput) * ib);
        uint8_t* dst = Map(output, span(ow, oh, linearOutput) * ob);
        if (!src || !dst)
        {
            ++m_faults;
            return;
        }
        std::vector<Colour> snapshot(size_t(ow) * oh);
        for (unsigned y = 0; y < oh; ++y)
            for (unsigned x = 0; x < ow; ++x)
            {
                unsigned sum[4]{};
                for (unsigned yy = 0; yy < sy; ++yy)
                    for (unsigned xx = 0; xx < sx; ++xx)
                    {
                        const unsigned px = x * sx + xx, py = y * sy + yy;
                        const Colour c =
                            DecodeColour(src + (linearInput ? py * iw + px : Morton(px, py, iw)) * ib, inf);
                        for (unsigned channel = 0; channel < 4; ++channel)
                            sum[channel] += c[channel];
                    }
                for (unsigned channel = 0; channel < 4; ++channel)
                    snapshot[y * ow + x][channel] = uint8_t(sum[channel] / (sx * sy));
            }
        for (unsigned y = 0; y < oh; ++y)
            for (unsigned x = 0; x < ow; ++x)
            {
                const unsigned py = (flags & 1) ? oh - 1 - y : y;
                EncodeColour(dst + (linearOutput ? py * ow + x : Morton(x, py, ow)) * ob, outf, snapshot[y * ow + x]);
            }
    }
    bool Gpu::DecodeScreen(uint32_t physical, uint32_t format, uint32_t stride, int width, int height, uint32_t* rgba)
    {
        const unsigned bytes = PixelBytes(format);
        if (!rgba || width <= 0 || height <= 0 || !bytes || uint64_t(height) * bytes > stride)
            return false;
        const uint8_t* src = Map(physical, uint64_t(width - 1) * stride + uint64_t(height) * bytes);
        if (!src)
            return false;
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const Colour c = DecodeColour(src + uint64_t(x) * stride + unsigned(height - 1 - y) * bytes, format);
                rgba[size_t(y) * width + x] =
                    uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16 | uint32_t(c[3]) << 24;
            }
        return true;
    }
    Gpu::Shaded Gpu::Transform(const std::array<Vec, 16>& attributes, Vertex& vertex) const
    {
        vertex.position.fill(1);
        vertex.colour.fill(1);
        for (auto& uv : vertex.uv)
            uv.fill(1);
        std::array<Vec, 16> input{}, output{};
        for (unsigned i = 0; i < ((m_regs[0x242] & 15) + 1); ++i)
            input[(m_regs[0x2bb + i / 8] >> ((i % 8) * 4)) & 15] = attributes[i];
        if (!m_shader.Run(input, output, m_regs[0x2ba] & 65535))
            return Shaded::Failed;
        unsigned slot = 0;
        for (unsigned reg = 0; reg < 16 && slot < 7; ++reg)
        {
            if (!(m_regs[0x2bd] & (1 << reg)))
                continue;
            const uint32_t map = m_regs[0x50 + slot++];
            for (unsigned c = 0; c < 4; ++c)
            {
                const unsigned semantic = (map >> (c * 8)) & 31;
                if (semantic < 4)
                    vertex.position[semantic] = output[reg][c];
                if (semantic >= 8 && semantic < 12)
                    vertex.colour[semantic - 8] = output[reg][c];
                if (semantic >= 12 && semantic < 14)
                    vertex.uv[0][semantic - 12] = output[reg][c];
                if (semantic >= 14 && semantic < 16)
                    vertex.uv[1][semantic - 14] = output[reg][c];
                if (semantic == 16)
                    vertex.uv[0][2] = output[reg][c];
                if (semantic >= 22 && semantic < 24)
                    vertex.uv[2][semantic - 22] = output[reg][c];
            }
        }
        for (float c : vertex.position)
            if (!std::isfinite(c))
                return Shaded::Infinite;
        return Shaded::Ok;
    }
    void Gpu::Draw(bool indexed)
    {
        ++m_draws;
        m_vertexCount = 0;
        if (m_regs[0x229] & 2)
        {
            Warn(0, "geometry shader requested; draw skipped");
            return;
        }
        if (m_regs[0x8f] & 1)
        {
            Warn(1, "fragment lighting requested; drawn with flat lights");
            m_lit = FlatLight();
        }
        if ((m_regs[0xe0] & 7) == 5 || (m_regs[0xe0] & 7) == 1)
            Warn(2, "fog requested; drawing without fog");
        const uint64_t base = uint64_t(m_regs[0x200] & 0x1fffffff) * 8;
        const uint32_t count = m_regs[0x228];
        if (count > 0x100000)
        {
            ++m_faults;
            return;
        }
        const unsigned indexBytes = (m_regs[0x227] >> 31) ? 2 : 1;
        const uint8_t* indices =
            indexed ? Map(base + (m_regs[0x227] & 0xfffffff), uint64_t(count) * indexBytes) : nullptr;
        if (indexed && !indices)
        {
            ++m_faults;
            return;
        }
        m_order.clear();
        if (indexed && m_slot.empty())
        {
            m_slot.resize(0x10000);
            m_slotTag.assign(0x10000, 0);
        }
        for (uint32_t n = 0; n < count; ++n)
        {
            const uint32_t index =
                indexed ? (indexBytes == 1 ? indices[n] : indices[n * 2] | uint32_t(indices[n * 2 + 1]) << 8)
                        : n + m_regs[0x22a];
            if (indexed)
            {
                if (m_slotTag[index] == m_draws)
                    continue;
                m_slotTag[index] = m_draws;
                m_slot[index] = uint32_t(m_order.size());
            }
            m_order.push_back(index);
        }
        m_shaded.resize(m_order.size());
        m_status.resize(m_order.size());
        auto shade = [&](unsigned band, unsigned bands) {
            for (size_t k = band; k < m_order.size(); k += bands)
                m_status[k] = uint8_t(Shade(m_order[k], m_shaded[k]));
        };
        if (m_order.size() < 256) // fewer vertices are shaded sooner than the threads wake
            shade(0, 1);
        else
        {
            const unsigned bands = Bands();
            Parallel([&](unsigned band) { shade(band, bands); });
        }
        for (uint32_t n = 0; n < count; ++n)
        {
            const uint32_t k =
                indexed ? m_slot[indexBytes == 1 ? indices[n] : indices[n * 2] | uint32_t(indices[n * 2 + 1]) << 8] : n;
            if (m_status[k] != Shaded::Ok)
            {
                if (m_status[k] != Shaded::Infinite)
                    ++m_faults;
                return;
            }
            Submit(m_shaded[k]);
        }
    }
    Gpu::Shaded Gpu::Shade(uint32_t index, Vertex& vertex) const
    {
        const uint64_t base = uint64_t(m_regs[0x200] & 0x1fffffff) * 8;
        std::array<Vec, 16> attributes{};
        for (unsigned attribute = 0; attribute < 12; ++attribute)
            if (m_regs[0x202] & (1u << (16 + attribute)))
                attributes[attribute] = m_fixed[attribute];
        for (unsigned loader = 0; loader < 12; ++loader)
        {
            const unsigned r = 0x203 + loader * 3;
            const uint32_t config = m_regs[r + 2];
            const uint64_t mapping = m_regs[r + 1] | uint64_t(config & 65535) << 32;
            const unsigned stride = (config >> 16) & 255, components = config >> 28;
            uint64_t offset = 0;
            for (unsigned i = 0; i < components && i < 12; ++i)
            {
                const unsigned attribute = (mapping >> (i * 4)) & 15;
                if (attribute >= 12)
                {
                    offset = (offset + 3) & ~uint64_t(3);
                    offset += (attribute - 11) * 4;
                    continue;
                }
                const unsigned format = (m_regs[0x201 + attribute / 8] >> ((attribute % 8) * 4)) & 15;
                const unsigned type = format & 3, channels = (format >> 2) + 1,
                               bytes = type == 3   ? 4
                                       : type == 2 ? 2
                                                   : 1;
                offset = (offset + bytes - 1) & ~uint64_t(bytes - 1);
                const uint8_t* p = Map(base + m_regs[r] + uint64_t(index) * stride + offset, channels * bytes);
                if (!p)
                    return Shaded::Unmapped;
                Vec v{ 0, 0, 0, 1 };
                for (unsigned c = 0; c < channels; ++c)
                {
                    if (type == 0)
                        v[c] = float(int8_t(p[c]));
                    if (type == 1)
                        v[c] = float(p[c]);
                    if (type == 2)
                        v[c] = float(int16_t(p[c * 2] | unsigned(p[c * 2 + 1]) << 8));
                    if (type == 3)
                        v[c] = std::bit_cast<float>(Load(p + c * 4));
                }
                attributes[attribute] = v;
                offset += channels * bytes;
            }
        }
        return Transform(attributes, vertex);
    }
    void Gpu::Submit(const Vertex& vertex)
    {
        const unsigned mode = (m_regs[0x25e] >> 8) & 3, n = m_vertexCount++;
        if (n < 2)
        {
            m_primitive[n] = vertex;
            return;
        }
        if (mode == 1)
        {
            if (n & 1)
                Triangle(m_primitive[1], m_primitive[0], vertex);
            else
                Triangle(m_primitive[0], m_primitive[1], vertex);
            m_primitive[0] = m_primitive[1];
            m_primitive[1] = vertex;
        }
        else if (mode == 2)
        {
            Triangle(m_primitive[0], m_primitive[1], vertex);
            m_primitive[1] = vertex;
        }
        else
        {
            m_primitive[n % 3] = vertex;
            if (n % 3 == 2)
                Triangle(m_primitive[0], m_primitive[1], m_primitive[2]);
        }
    }
}
