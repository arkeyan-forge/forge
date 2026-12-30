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
        // An attribute of each vertex, from its place in memory to a row per channel.
        template <typename T>
        void Read(
            const std::array<const uint8_t*, Shader::Width>& data, unsigned count, unsigned channels, Shader::Row* rows)
        {
            for (unsigned c = 0; c < channels; ++c)
                for (unsigned n = 0; n < count; ++n)
                {
                    T value;
                    memcpy(&value, data[n] + c * sizeof(T), sizeof(T));
                    rows[c][n] = float(value);
                }
        }
    }
    bool StagePasses(const Registers& registers, unsigned stage)
    {
        const uint32_t* r = &registers[StageRegister(stage)];
        const uint32_t sources = r[0], operands = r[1], functions = r[2], constant = r[3], scales = r[4];
        if (stage == 0 || (sources & 0xf0000) != 0xf0000 || (operands & 0x7000) != 0 || (functions & 0xf0000) != 0 ||
            (scales & 0x30003) != 0)
            return false;
        // The colour before as it is, mixed with a constant by the alpha, zero, of the stage's own, or with light added
        // while the lights are off.
        const uint32_t function = functions & 15, first = sources & 15;
        return (function == 0 && first == 15 && (operands & 15) == 0) ||
               (function == 4 && (sources & 0xff0) == 0xef0 && (operands & 0xff0) == 0x200 && constant >> 24 == 0) ||
               (function == 8 && (first == 1 || first == 2) && (operands & 0xf01) == 0 && (sources & 0xf00) == 0xf00 &&
                   (registers[0x8f] & 1) == 0);
    }
    std::optional<uint32_t> PlainStage::Source(uint32_t source)
    {
        if (source == 0)
            return PlainInterpolated;
        if (source == 14)
            return PlainConstant;
        if (source < 3 || source == 13 || source == 15) // the lights, a stage before
            return std::nullopt;
        if (source > 5)
            return PlainZero;
        for (unsigned i = 0; i < 2; ++i)
        {
            if (i == images)
                unit[images++] = source - 3;
            if (unit[i] == source - 3)
                return i == 0 ? PlainTexture : PlainSecond;
        }
        return std::nullopt;
    }
    std::optional<PlainStage> Plain(uint32_t sources, uint32_t operands, uint32_t functions)
    {
        PlainStage plain;
        for (unsigned alpha = 0; alpha < 2; ++alpha)
        {
            const unsigned function = (functions >> (alpha * 16)) & 15;
            if (function == 6 || function == 7 || function > 9)
                return std::nullopt;
            const unsigned count = function == 0 ? 1 : function == 4 || function >= 8 ? 3 : 2;
            for (unsigned i = 0; i < count; ++i)
            {
                const auto from = plain.Source((sources >> (alpha * 16 + i * 4)) & 15);
                if (!from || (operands >> (alpha * 12 + i * 4) & (alpha ? 7 : 15)) != 0)
                    return std::nullopt;
                plain.operands |= *from << (alpha * 12 + i * 4);
            }
        }
        return plain;
    }
    bool PlainStage::Multiply(uint32_t sources, uint32_t stageOperands, uint32_t functions)
    {
        if (products == 3)
            return false;
        for (unsigned alpha = 0; alpha < 2; ++alpha)
        {
            const uint32_t function = (functions >> (alpha * 16)) & 15, first = (sources >> (alpha * 16)) & 15,
                           second = (sources >> (alpha * 16 + 4)) & 15;
            const uint32_t parts = stageOperands >> (alpha * 12) & (alpha ? 0x77 : 0xff);
            std::optional<uint32_t> by;
            if (function == 1 && parts == 0 && (first == 15 || second == 15))
                by = Source(first == 15 ? second : first);
            else if (function == 0 && first == 15 && (parts & 15) == 0)
                by = PlainOne;
            if (!by)
                return false;
            factors |= *by << (products * 8 + alpha * 4);
        }
        products++;
        return true;
    }
    unsigned UsedTextures(const Registers& registers)
    {
        unsigned used = 0;
        for (unsigned stage = 0; stage < 6; ++stage)
        {
            const uint32_t sources = registers[StageRegister(stage)];
            for (unsigned i = 0; i < 6; ++i)
            {
                const unsigned id = (sources >> ((i < 3 ? 0 : 16) + (i % 3) * 4)) & 15;
                if (id >= 3 && id <= 5)
                    used |= 1u << (id - 3);
            }
        }
        return used;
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
        if (m_renderer != nullptr)
            m_renderer->Begin();
        RunCommands(physical, size, data);
        Flush();
    }
    void Gpu::RunCommands(uint32_t physical, uint32_t size, const uint8_t* data)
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
        // 0x40 to 0x1ff are the rasterizer's, the textures', the combiners', the lights' and the buffers'; 0x110 and
        // 0x111 only empty the console's caches.
        if (id >= 0x40 && id < 0x200 && value != m_regs[id] && id != 0x110 && id != 0x111 && !m_triangles.empty())
            Flush();
        m_regs[id] = value;
        if (!mask)
            return;
        if (id >= 0xe8 && id <= 0xef)
        {
            const unsigned entry = m_regs[0xe6] & 127;
            TableWrite(Tables::Fog + entry, value);
            m_regs[0xe6] = (m_regs[0xe6] & ~127u) | ((entry + 1) & 127);
        }
        if (id >= 0x1c8 && id <= 0x1cf)
        {
            const unsigned entry = m_regs[0x1c5] & 255, table = (m_regs[0x1c5] >> 8) & 31;
            if (table < 24)
                TableWrite(table * 256 + entry, LightEntry(value));
            m_regs[0x1c5] = (m_regs[0x1c5] & ~255u) | ((entry + 1) & 255);
        }
        if (id == 0x2cb)
            m_regs[0x2cb] &= 4095;
        if (id >= 0x2cc && id <= 0x2d3)
        {
            m_shader.SetCode(m_regs[0x2cb]++, value);
        }
        if (id >= 0x2d6 && id <= 0x2dd)
        {
            m_shader.SetDescriptor(m_regs[0x2d5]++, value);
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
                        uint8_t shaded = Shaded::Failed;
                        PrepareShader(true);
                        Shader::Batch batch;
                        FillInputs(batch);
                        Transform(batch, 1, &vertex, &shaded);
                        if (shaded == Shaded::Ok)
                        {
                            m_vertices.push_back(vertex);
                            Submit(uint32_t(m_vertices.size() - 1));
                        }
                        else if (shaded == Shaded::Failed)
                            ++m_faults;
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
            Draw(id == 0x22f);
    }
    void Gpu::TableWrite(unsigned entry, uint32_t value)
    {
        if (m_tables.entries[entry] == value)
            return;
        if (!m_triangles.empty())
            Flush();
        m_tables.entries[entry] = value;
        ++m_tables.version;
    }
    void Gpu::Flush()
    {
        if (!m_triangles.empty())
        {
            if (m_renderer != nullptr)
                m_renderer->Draw(m_regs, m_tables, m_vertices, m_triangles);
            else
                Rasterize();
            m_triangles.clear();
        }
        // An immediate strip goes on with its last two vertices after a flush.
        const unsigned kept = std::min(m_vertexCount, 2u);
        std::array<Vertex, 2> last;
        for (unsigned i = 0; i < kept; ++i)
            last[i] = m_vertices[m_primitive[i]];
        m_vertices.assign(last.begin(), last.begin() + kept);
        for (unsigned i = 0; i < kept; ++i)
            m_primitive[i] = i;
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
        if (m_renderer != nullptr)
            m_renderer->Filled(start, end);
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
        // All of it is read before any is written: the two may overlap.
        std::vector<uint8_t> snapshot(size);
        const auto lines = [size](uint64_t width, uint64_t gap, auto copy) {
            for (uint64_t at = 0, line = 0; at < size; at += width, ++line)
                copy(at, line * (width + gap), std::min(width, size - at));
        };
        lines(
            iw ? iw : size, ig, [&](uint64_t to, uint64_t from, uint64_t n) { memcpy(&snapshot[to], src + from, n); });
        lines(
            ow ? ow : size, og, [&](uint64_t from, uint64_t to, uint64_t n) { memcpy(dst + to, &snapshot[from], n); });
        if (m_renderer != nullptr)
            m_renderer->Written(output, uint32_t(output + ospan));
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
        if (m_renderer != nullptr && m_renderer->Copy({ .input = input,
                                         .output = output,
                                         .inputWidth = iw,
                                         .inputHeight = ih,
                                         .inputFormat = inf,
                                         .width = ow,
                                         .height = oh,
                                         .outputFormat = outf,
                                         .scaleX = sx,
                                         .scaleY = sy,
                                         .linearInput = linearInput,
                                         .linearOutput = linearOutput,
                                         .flip = (flags & 1) != 0 }))
            return;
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
        if (m_renderer != nullptr)
            m_renderer->Written(output, uint32_t(output + span(ow, oh, linearOutput) * ob));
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
    void Gpu::Triangle(uint32_t a, uint32_t b, uint32_t c)
    {
        m_triangles.insert(m_triangles.end(), { uint16_t(a), uint16_t(b), uint16_t(c) });
        if ((m_regs[0x8f] & 1) != 0)
            AlignQuaternions(m_triangles.size() - 3);
    }
    // A quaternion and its opposite turn alike, but not what lies between them: the console flips one.
    void Gpu::AlignQuaternions(size_t triangle)
    {
        const Vec first = m_vertices[m_triangles[triangle]].quaternion;
        for (unsigned i = 1; i < 3; ++i)
        {
            const Vertex& corner = m_vertices[m_triangles[triangle + i]];
            const Vec& q = corner.quaternion;
            if (first[0] * q[0] + first[1] * q[1] + first[2] * q[2] + first[3] * q[3] >= 0 ||
                m_vertices.size() >= 0x10000)
                continue;
            Vertex turned = corner;
            for (float& value : turned.quaternion)
                value = -value;
            m_triangles[triangle + i] = uint16_t(m_vertices.size());
            m_vertices.push_back(turned);
        }
    }
    void Gpu::PrepareShader(bool immediate)
    {
        m_inputsRead = m_shader.Prepare(m_regs[0x2ba] & 65535);
        m_inputs = {};
        m_inputRow.fill(NoRow);
        for (unsigned i = 0; i < ((m_regs[0x242] & 15) + 1); ++i)
        {
            const unsigned input = (m_regs[0x2bb + i / 8] >> ((i % 8) * 4)) & 15;
            std::replace(m_inputRow.begin(), m_inputRow.end(), uint8_t(input * 4), NoRow); // the last one is read
            if ((m_inputsRead >> input) & 1)
                m_inputRow[i] = uint8_t(input * 4);
            m_inputs[input] = immediate                                           ? m_immediate[i]
                              : i < 12 && (m_regs[0x202] & (1u << (16 + i))) != 0 ? m_fixed[i]
                                                                                  : Vec{};
        }
        m_outputs.clear();
        unsigned slot = 0;
        for (unsigned reg = 0; reg < 16 && slot < 7; ++reg)
        {
            if (!(m_regs[0x2bd] & (1 << reg)))
                continue;
            const uint32_t map = m_regs[0x50 + slot++];
            for (unsigned c = 0; c < 4; ++c)
            {
                static_assert(offsetof(Vertex, uv12) == 18 * sizeof(float));
                static constexpr int8_t Place[32] = { 0, 1, 2, 3, 8, 9, 10, 11, 4, 5, 6, 7, 15, 16, 18, 19, 17, -1, 12,
                    13, 14, -1, 20, 21, -1, -1, -1, -1, -1, -1, -1, -1 };
                if (const int8_t place = Place[(map >> (c * 8)) & 31]; place >= 0)
                    m_outputs.push_back({ uint8_t(Shader::Results + reg * 4 + c), uint8_t(place) });
            }
        }
    }
    void Gpu::FillInputs(Shader::Batch& batch) const
    {
        for (unsigned input = 0; input < 16; ++input)
            if ((m_inputsRead >> input) & 1)
                for (unsigned c = 0; c < 4; ++c)
                    batch.rows[input * 4 + c].fill(m_inputs[input][c]);
    }
    void Gpu::Transform(Shader::Batch& batch, unsigned count, Vertex* vertices, uint8_t* status) const
    {
        const unsigned ran = m_shader.Run(batch, count);
        for (const auto [row, place] : m_outputs)
        {
            const float* const from = batch.rows[row].data();
            float* const to = reinterpret_cast<float*>(vertices) + place;
            for (unsigned v = 0; v < count; ++v)
                to[v * (sizeof(Vertex) / sizeof(float))] = from[v];
        }
        for (unsigned v = 0; v < count; ++v)
        {
            const Vec& p = vertices[v].position;
            const bool finite =
                std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::isfinite(p[3]);
            status[v] = !(ran & (1u << v)) ? Shaded::Failed : finite ? Shaded::Ok : Shaded::Infinite;
        }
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
        if (m_renderer != nullptr && !m_renderer->Wants(m_regs))
            return;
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
        if (count == 0)
            return;
        m_order.resize(std::max<size_t>(m_order.size(), count));
        m_places.resize(std::max<size_t>(m_places.size(), count));
        uint32_t distinct = count;
        if (indexed)
            distinct = indexBytes == 1 ? Order<uint8_t>(indices, count) : Order<uint16_t>(indices, count);
        else
            for (uint32_t n = 0; n < count; ++n)
            {
                m_order[n] = n + m_regs[0x22a];
                m_places[n] = uint16_t(n);
            }
        if (distinct > 0x10000)
        {
            ++m_faults;
            return;
        }
        if (m_vertices.size() + distinct > 0x10000)
            Flush();
        PrepareShader(false);
        const auto [lowest, highest] = std::minmax_element(m_order.begin(), m_order.begin() + distinct);
        PrepareStreams(*lowest, *highest);
        const size_t first = m_vertices.size();
        m_vertices.resize(first + distinct);
        m_status.resize(distinct);
        Shader::Batch batch;
        FillInputs(batch);
        for (uint32_t k = 0; k < distinct; k += Shader::Width)
            Shade(batch, &m_order[k], std::min(Shader::Width, distinct - k), &m_vertices[first + k], &m_status[k]);
        const unsigned mode = (m_regs[0x25e] >> 8) & 3;
        if ((mode == 0 || mode == 3) && std::ranges::count(m_status, Shaded::Ok) == distinct)
        {
            const size_t at = m_triangles.size(), whole = count - count % 3;
            m_triangles.resize(at + whole);
            for (size_t n = 0; n < whole; ++n)
                m_triangles[at + n] = uint16_t(first + m_places[n]);
            if ((m_regs[0x8f] & 1) != 0)
                for (size_t n = 0; n < whole; n += 3)
                    AlignQuaternions(at + n);
            return;
        }
        for (uint32_t n = 0; n < count; ++n)
        {
            const uint32_t k = m_places[n];
            if (m_status[k] != Shaded::Ok)
            {
                if (m_status[k] != Shaded::Infinite)
                    ++m_faults;
                return;
            }
            Submit(uint32_t(first + k));
        }
        m_vertexCount = 0;
    }
    template <typename T>
    uint32_t Gpu::Order(const uint8_t* indices, uint32_t count)
    {
        m_slots.resize(0x10000);
        const uint32_t draw = uint32_t(m_draws);
        uint32_t distinct = 0;
        for (uint32_t n = 0; n < count; ++n)
        {
            T index;
            memcpy(&index, indices + n * sizeof(T), sizeof(T));
            Slot& slot = m_slots[index];
            if (slot.draw != draw)
            {
                slot = { draw, distinct };
                m_order[distinct++] = index;
            }
            m_places[n] = uint16_t(slot.place);
        }
        return distinct;
    }
    // Where each attribute lies, for the vertices `first` to `last`: read from the registers once per draw.
    void Gpu::PrepareStreams(uint32_t first, uint32_t last)
    {
        m_streams.clear();
        const uint64_t base = uint64_t(m_regs[0x200] & 0x1fffffff) * 8;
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
                const bool read = m_inputRow[attribute] != NoRow;
                Stream stream{ base + m_regs[r] + offset, nullptr, stride, read ? m_inputRow[attribute] : uint8_t(0),
                    uint8_t(type), uint8_t(read ? channels : 0), uint8_t(channels * bytes) };
                offset += stream.bytes;
                const uint64_t start = stream.address + uint64_t(first) * stride;
                stream.data = Map(start, uint64_t(last - first) * stride + stream.bytes);
                if (stream.data != nullptr)
                    stream.first = first;
                if (read)
                    m_inputs[stream.row / 4] = { 0, 0, 0, 1 }; // the channels it does not have
                if (read || stream.data == nullptr) // one the program does not read still fails a vertex out of memory
                    m_streams.push_back(stream);
            }
        }
    }
    void Gpu::Shade(
        Shader::Batch& batch, const uint32_t* indices, unsigned count, Vertex* vertices, uint8_t* status) const
    {
        unsigned unmapped = 0;
        for (const Stream& stream : m_streams)
        {
            std::array<const uint8_t*, Shader::Width> data;
            for (unsigned n = 0; n < count; ++n)
            {
                // Without `data` the draw's vertices are not all in memory: this one may be.
                data[n] = stream.data ? stream.data + size_t(indices[n] - stream.first) * stream.stride
                                      : Map(stream.address + uint64_t(indices[n]) * stream.stride, stream.bytes);
                static constexpr uint8_t Nothing[16]{};
                if (data[n] == nullptr)
                {
                    unmapped |= 1u << n;
                    data[n] = Nothing;
                }
            }
            Shader::Row* const rows = &batch.rows[stream.row];
            switch (stream.type)
            {
            case 0: Read<int8_t>(data, count, stream.channels, rows); break;
            case 1: Read<uint8_t>(data, count, stream.channels, rows); break;
            case 2: Read<int16_t>(data, count, stream.channels, rows); break;
            default: Read<float>(data, count, stream.channels, rows); break;
            }
        }
        Transform(batch, count, vertices, status);
        for (unsigned n = 0; n < count; ++n)
            if (unmapped & (1u << n))
                status[n] = Shaded::Unmapped;
    }
    void Gpu::Submit(uint32_t vertex)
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
