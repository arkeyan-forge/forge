#include "gpu.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace ctr::pica
{
    namespace
    {
        uint8_t Byte(float value) { return std::isfinite(value) ? uint8_t(std::clamp(value, 0.0f, 255.0f)) : 0; }
        Colour RegisterColour(uint32_t value)
        {
            return { uint8_t(value), uint8_t(value >> 8), uint8_t(value >> 16), uint8_t(value >> 24) };
        }
        bool Test(unsigned function, unsigned a, unsigned b)
        {
            switch (function & 7)
            {
            case 0: return false;
            case 1: return true;
            case 2: return a == b;
            case 3: return a != b;
            case 4: return a < b;
            case 5: return a <= b;
            case 6: return a > b;
            default: return a >= b;
            }
        }
        uint8_t Stencil(unsigned operation, uint8_t old, uint8_t reference)
        {
            switch (operation & 7)
            {
            case 0: return old;
            case 1: return 0;
            case 2: return reference;
            case 3: return uint8_t(std::min(unsigned(old) + 1, 255u));
            case 4: return old ? old - 1 : 0;
            case 5: return uint8_t(~old);
            case 6: return old + 1;
            default: return old - 1;
            }
        }
        uint8_t Logic(unsigned op, uint8_t s, uint8_t d)
        {
            switch (op & 15)
            {
            case 0: return 0;
            case 1: return s & d;
            case 2: return s & ~d;
            case 3: return s;
            case 4: return 255;
            case 5: return ~s;
            case 6: return d;
            case 7: return ~d;
            case 8: return ~(s & d);
            case 9: return s | d;
            case 10: return ~(s | d);
            case 11: return s ^ d;
            case 12: return ~(s ^ d);
            case 13: return ~s & d;
            case 14: return s | ~d;
            default: return ~s | d;
            }
        }
    }
    void Gpu::Triangle(const Vertex& a, const Vertex& b, const Vertex& c)
    {
        auto inside = [](const Vertex& v) {
            const auto& p = v.position;
            return p[3] - 1e-6f >= 0 && -p[2] >= 0 && p[2] + p[3] >= 0 && p[0] + p[3] >= 0 && p[3] - p[0] >= 0 &&
                   p[1] + p[3] >= 0 && p[3] - p[1] >= 0;
        };
        if (inside(a) && inside(b) && inside(c)) // most triangles: nothing to clip
        {
            m_batch.push_back({ a, b, c });
            return;
        }
        std::array<Vertex, 12> polygon{}, next{};
        polygon[0] = a;
        polygon[1] = b;
        polygon[2] = c;
        unsigned count = 3;
        for (unsigned plane = 0; plane < 7 && count; ++plane)
        {
            auto distance = [plane](const Vertex& v) {
                const auto& p = v.position;
                switch (plane)
                {
                case 0: return p[3] - 1e-6f;
                case 1: return -p[2];
                case 2: return p[2] + p[3];
                case 3: return p[0] + p[3];
                case 4: return p[3] - p[0];
                case 5: return p[1] + p[3];
                default: return p[3] - p[1];
                }
            };
            unsigned used = 0;
            Vertex previous = polygon[count - 1];
            float pd = distance(previous);
            for (unsigned i = 0; i < count; ++i)
            {
                const Vertex current = polygon[i];
                const float cd = distance(current);
                if ((pd >= 0) != (cd >= 0))
                {
                    const float t = pd / (pd - cd);
                    Vertex v;
                    for (unsigned j = 0; j < 4; ++j)
                    {
                        v.position[j] = previous.position[j] + t * (current.position[j] - previous.position[j]);
                        v.colour[j] = previous.colour[j] + t * (current.colour[j] - previous.colour[j]);
                        for (unsigned u = 0; u < 3; ++u)
                            v.uv[u][j] = previous.uv[u][j] + t * (current.uv[u][j] - previous.uv[u][j]);
                    }
                    if (used < next.size())
                        next[used++] = v;
                }
                if (cd >= 0 && used < next.size())
                    next[used++] = current;
                previous = current;
                pd = cd;
            }
            polygon = next;
            count = used;
        }
        for (unsigned i = 1; i + 1 < count; ++i)
            m_batch.push_back({ polygon[0], polygon[i], polygon[i + 1] });
    }
    namespace
    {
        constexpr float SerialPixels = 2048; // below that many pixels a batch is rasterized on one thread
    }
    struct Gpu::Workers
    {
        // Draws come a few microseconds apart, sooner than a sleeping thread wakes: a worker spins that long first.
        static constexpr auto Spin = std::chrono::microseconds(50);
        std::vector<std::thread> threads;
        std::mutex lock;
        std::condition_variable start;
        const std::function<void(unsigned)>* job = nullptr;
        std::atomic<uint64_t> generation{ 0 };
        std::atomic<unsigned> busy{ 0 }, sleeping{ 0 };
        std::atomic<bool> stop{ false };
        static void Relax()
        {
#if defined(__aarch64__)
            __asm__ __volatile__("yield");
#elif defined(__x86_64__)
            __builtin_ia32_pause();
#endif
        }
        explicit Workers(unsigned count)
        {
            for (unsigned n = 0; n < count; ++n)
                threads.emplace_back([this, n] {
                    uint64_t seen = 0;
                    for (;;)
                    {
                        const auto until = std::chrono::steady_clock::now() + Spin;
                        for (unsigned spin = 0; generation == seen && !stop; ++spin)
                        {
                            Relax();
                            if ((spin & 255) == 0 && std::chrono::steady_clock::now() > until)
                            {
                                std::unique_lock guard(lock);
                                ++sleeping;
                                start.wait(guard, [&] { return stop || generation != seen; });
                                --sleeping;
                            }
                        }
                        if (stop)
                            return;
                        seen = generation;
                        (*job)(n + 1);
                        --busy;
                    }
                });
        }
        ~Workers()
        {
            stop = true;
            {
                std::lock_guard guard(lock);
            }
            start.notify_all();
            for (auto& thread : threads)
                thread.join();
        }
        // Band 0 runs on the calling thread, the others on the workers.
        void Run(const std::function<void(unsigned)>& work)
        {
            job = &work;
            busy = unsigned(threads.size());
            ++generation;
            if (sleeping > 0)
            {
                {
                    std::lock_guard guard(lock);
                }
                start.notify_all();
            }
            work(0);
            while (busy > 0)
                Relax();
        }
    };
    Gpu::Gpu(Memory memory) : m_memory(std::move(memory)) {}
    Gpu::~Gpu() = default;
    void Gpu::Parallel(const std::function<void(unsigned)>& work)
    {
        if (!m_workers)
            m_workers = std::make_unique<Workers>(Bands() - 1);
        m_workers->Run(work);
    }
    unsigned Gpu::Bands() const { return std::clamp(std::thread::hardware_concurrency(), 2u, 8u); }
    void Gpu::Flush()
    {
        if (m_batch.empty())
            return;
        if (m_decodedBytes > (64u << 20)) // here, before Prepare hands out pointers into the cache
        {
            m_decoded.clear();
            m_decodedBytes = 0;
        }
        const Target target = PrepareTarget();
        if (target.colour)
        {
            // Waking the threads costs more than a few small triangles: those are drawn here alone.
            const float halfWidth = Float24(m_regs[0x41]), halfHeight = Float24(m_regs[0x43]);
            float pixels = 0;
            for (const auto& t : m_batch)
            {
                float x[3], y[3];
                for (unsigned i = 0; i < 3; ++i)
                {
                    x[i] = t[i].position[0] / t[i].position[3] * halfWidth;
                    y[i] = t[i].position[1] / t[i].position[3] * halfHeight;
                }
                pixels += std::abs((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) / 2;
            }
            const unsigned used = UsedTextures();
            std::array<Texture, 3> units{};
            for (unsigned unit = 0; unit < 3; ++unit)
                if (used & (1u << unit))
                    units[unit] = Prepare(unit);
            PrepareCombiner();
            if (!(pixels >= SerialPixels)) // NaN too
                for (const auto& t : m_batch)
                    Raster(t[0], t[1], t[2], target, units, 0, 1);
            else
            {
                const unsigned bands = Bands();
                Parallel([&](unsigned band) {
                    for (const auto& t : m_batch)
                        Raster(t[0], t[1], t[2], target, units, band, bands);
                });
            }
        }
        m_batch.clear();
    }
    void Gpu::Raster(const Vertex& a, const Vertex& b, const Vertex& c, const Target& target,
        const std::array<Texture, 3>& units, unsigned band, unsigned bands)
    {
        const Vertex* vertices[] = { &a, &b, &c };
        float x[3], y[3], z[3], iw[3];
        const unsigned width = m_regs[0x11e] & 2047, height = ((m_regs[0x11e] >> 12) & 1023) + 1;
        if (!width)
            return;
        const float halfWidth = Float24(m_regs[0x41]), halfHeight = Float24(m_regs[0x43]);
        const unsigned originX = m_regs[0x68] & 1023, originY = (m_regs[0x68] >> 16) & 1023;
        for (unsigned i = 0; i < 3; ++i)
        {
            const Vec& p = vertices[i]->position;
            iw[i] = 1 / p[3];
            x[i] = (p[0] * iw[i] + 1) * halfWidth + originX;
            y[i] = (p[1] * iw[i] + 1) * halfHeight + originY;
            z[i] = p[2] * iw[i];
            if (!std::isfinite(x[i]) || !std::isfinite(y[i]))
                return;
        }
        auto edge = [](float ax, float ay, float bx, float by, float px, float py) {
            return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
        };
        const float area = edge(x[0], y[0], x[1], y[1], x[2], y[2]);
        if (!std::isfinite(area) || area == 0)
            return;
        const float perArea = 1 / area;
        const unsigned cull = m_regs[0x40] & 3;
        if ((cull == 1 && area > 0) || (cull == 2 && area < 0))
            return;
        const int left = int(std::clamp(std::floor(std::min({ x[0], x[1], x[2] })), 0.0f, float(width)));
        const int right = int(std::min(float(width - 1), std::ceil(std::max({ x[0], x[1], x[2] }))));
        const int bottom = int(std::clamp(std::floor(std::min({ y[0], y[1], y[2] })), 0.0f, float(height)));
        const int top = int(std::min(float(height - 1), std::ceil(std::max({ y[0], y[1], y[2] }))));
        const unsigned scissor = m_regs[0x65] & 3;
        const bool early = (m_regs[0x107] & 1) && target.depth && !(m_regs[0x104] & 1) &&
                           !((m_regs[0x105] & 1) && target.depthFormat == 3);
        const int scissorLeft = int(m_regs[0x66] & 1023), scissorBottom = int((m_regs[0x66] >> 16) & 1023),
                  scissorRight = int(m_regs[0x67] & 1023), scissorTop = int((m_regs[0x67] >> 16) & 1023);
        const bool depthMap = m_regs[0x4c] & 1, wBuffer = m_regs[0x6d] & 1, flat = m_regs[0x58] & 1;
        const float depthScale = Float24(m_regs[0x4d]), depthOffset = Float24(m_regs[0x4e]);
        const bool secondCoordinate = m_regs[0x80] & (1 << 13);
        for (int py = bottom; py <= top; ++py)
        {
            if (unsigned(py / 8) % bands != band)
            {
                py |= 7;
                continue;
            }
            for (int px = left; px <= right; ++px)
            {
                const bool inside = px >= scissorLeft && py >= scissorBottom && px <= scissorRight && py <= scissorTop;
                if ((scissor == 1 && inside) || (scissor == 3 && !inside))
                    continue;
                float bary[3] = { edge(x[1], y[1], x[2], y[2], px + 0.5f, py + 0.5f) * perArea,
                    edge(x[2], y[2], x[0], y[0], px + 0.5f, py + 0.5f) * perArea,
                    edge(x[0], y[0], x[1], y[1], px + 0.5f, py + 0.5f) * perArea };
                bool covered = true;
                for (unsigned i = 0; i < 3; ++i)
                {
                    if (bary[i] < 0)
                        covered = false;
                    if (bary[i] == 0)
                    {
                        const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
                        const float dx = (x[k] - x[j]) * (area > 0 ? 1 : -1), dy = (y[k] - y[j]) * (area > 0 ? 1 : -1);
                        if (!(dy > 0 || (dy == 0 && dx < 0)))
                            covered = false;
                    }
                }
                if (!covered)
                    continue;
                float inverse = 0, depth = 0;
                for (unsigned i = 0; i < 3; ++i)
                {
                    inverse += bary[i] * iw[i];
                    depth += bary[i] * z[i];
                }
                if (inverse <= 0)
                    continue;
                depth = depthMap ? depth * depthScale + depthOffset : -depth;
                if (!wBuffer)
                    depth /= inverse;
                if (early && Hidden(target, unsigned(px), unsigned(py), depth))
                    continue;
                Colour primary{};
                std::array<Colour, 3> textures{};
                for (unsigned channel = 0; channel < 4; ++channel)
                {
                    float value = 0;
                    for (unsigned i = 0; i < 3; ++i)
                        value += bary[i] * iw[i] * vertices[i]->colour[channel];
                    primary[channel] = Byte((flat ? c.colour[channel] : value / inverse) * 255);
                }
                for (unsigned unit = 0; unit < 3; ++unit)
                {
                    if (!units[unit].data)
                        continue;
                    const unsigned coordinate = unit == 2 && secondCoordinate ? 1 : unit;
                    float u = 0, v = 0;
                    for (unsigned i = 0; i < 3; ++i)
                    {
                        u += bary[i] * iw[i] * vertices[i]->uv[coordinate][0];
                        v += bary[i] * iw[i] * vertices[i]->uv[coordinate][1];
                    }
                    textures[unit] = Sample(units[unit], u / inverse, v / inverse);
                }
                Fragment(target, unsigned(px), unsigned(py), depth, Combine(primary, textures));
            }
        }
    }
    Gpu::Texture Gpu::Prepare(unsigned unit)
    {
        Texture texture;
        if (!(m_regs[0x80] & (1 << unit)))
            return texture;
        const unsigned base = unit == 0 ? 0x81 : unit == 1 ? 0x91 : 0x99;
        const uint32_t dim = m_regs[base + 1];
        texture.width = (dim >> 16) & 2047;
        texture.height = dim & 2047;
        texture.format = m_regs[unit == 0 ? 0x8e : unit == 1 ? 0x96 : 0x9e] & 15;
        texture.config = m_regs[base + 2];
        texture.border = m_regs[base];
        if (!texture.width || !texture.height || texture.format > 13)
            return texture;
        static constexpr unsigned bits[] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 };
        texture.size = uint64_t((texture.width + 7) / 8) * ((texture.height + 7) / 8) * 64 * bits[texture.format] / 8;
        texture.data = Map(uint64_t(m_regs[base + 4] & 0xfffffff) * 8, texture.size);
        if (texture.data)
            texture.texels = Decode(texture);
        return texture;
    }
    const Colour* Gpu::Decode(const Texture& texture)
    {
        // Decoding each texel again for every sample cost more than the rest of the rasterizer.
        uint64_t hash = texture.size;
        size_t at = 0;
        for (; at + 8 <= texture.size; at += 8)
        {
            uint64_t word;
            memcpy(&word, texture.data + at, 8);
            hash = (std::rotl(hash, 23) ^ word) * 0x9E3779B97F4A7C15ull;
        }
        for (; at < texture.size; ++at)
            hash = (std::rotl(hash, 23) ^ texture.data[at]) * 0x9E3779B97F4A7C15ull;
        const uint64_t key = uint64_t(reinterpret_cast<uintptr_t>(texture.data)) ^ uint64_t(texture.format) << 40 ^
                             uint64_t(texture.width) << 44 ^ uint64_t(texture.height) << 54;
        Decoded& entry = m_decoded[key];
        const size_t count = size_t(texture.width) * texture.height;
        if (entry.texels.size() == count && entry.hash == hash)
            return entry.texels.data();
        m_decodedBytes += count * sizeof(Colour) - entry.texels.size() * sizeof(Colour);
        entry.hash = hash;
        entry.texels.assign(count, Colour{});
        auto rows = [&](unsigned band, unsigned bands) {
            for (unsigned y = band; y < texture.height; y += bands)
                for (unsigned x = 0; x < texture.width; ++x)
                    DecodeTexel(texture.data, texture.size, texture.width, texture.height, texture.format, x, y,
                        entry.texels[size_t(y) * texture.width + x]);
        };
        if (float(count) < SerialPixels * 8)
            rows(0, 1);
        else
            Parallel([&, bands = Bands()](unsigned band) { rows(band, bands); });
        return entry.texels.data();
    }
    unsigned Gpu::UsedTextures() const
    {
        unsigned used = 0;
        for (unsigned stage = 0; stage < 6; ++stage)
        {
            const uint32_t sources = m_regs[stage < 4 ? 0xc0 + stage * 8 : 0xf0 + (stage - 4) * 8];
            for (unsigned i = 0; i < 6; ++i)
            {
                unsigned id = (sources >> ((i < 3 ? 0 : 16) + (i % 3) * 4)) & 15;
                if (id == 15 && stage == 0) // the first stage's "previous" stands for another source
                    id = (sources >> (i < 3 ? 8 : 24)) & 15;
                if (id >= 3 && id <= 5)
                    used |= 1u << (id - 3);
            }
        }
        return used;
    }
    Colour Gpu::Sample(const Texture& texture, float u, float v)
    {
        if (!std::isfinite(u) || !std::isfinite(v))
            return {};
        const uint8_t* data = texture.data;
        const uint64_t size = texture.size;
        const unsigned width = texture.width, height = texture.height, format = texture.format;
        const uint32_t config = texture.config;
        auto wrap = [](int value, int extent, unsigned mode, int& out) {
            if (mode == 0)
                out = std::clamp(value, 0, extent - 1);
            else if (mode == 1)
            {
                if (value < 0 || value >= extent)
                    return false;
                out = value;
            }
            else if (mode == 2)
                out = (value % extent + extent) % extent;
            else
            {
                const int phase = (value % (extent * 2) + extent * 2) % (extent * 2);
                out = phase < extent ? phase : extent * 2 - 1 - phase;
            }
            return true;
        };
        auto texel = [&](int x, int y) {
            int wx, wy;
            Colour colour{};
            if (!wrap(x, int(width), (config >> 12) & 3, wx) || !wrap(y, int(height), (config >> 8) & 3, wy))
                return RegisterColour(texture.border);
            // t grows upwards, rows in memory downwards.
            if (texture.texels)
                return texture.texels[size_t(height - 1 - unsigned(wy)) * width + unsigned(wx)];
            DecodeTexel(data, size, width, height, format, unsigned(wx), height - 1 - unsigned(wy), colour);
            return colour;
        };
        const float fx = std::clamp(u * width, -1000000.0f, 1000000.0f),
                    fy = std::clamp(v * height, -1000000.0f, 1000000.0f);
        if (!(config & 2))
            return texel(int(std::floor(fx)), int(std::floor(fy)));
        const int x = int(std::floor(fx - 0.5f)), y = int(std::floor(fy - 0.5f));
        const float tx = fx - 0.5f - x, ty = fy - 0.5f - y;
        const Colour a = texel(x, y), b = texel(x + 1, y), c = texel(x, y + 1), d = texel(x + 1, y + 1);
        Colour out{};
        for (unsigned i = 0; i < 4; ++i)
            out[i] = Byte((a[i] * (1 - tx) + b[i] * tx) * (1 - ty) + (c[i] * (1 - tx) + d[i] * tx) * ty);
        return out;
    }
    Colour Gpu::FlatLight() const
    {
        // Colours are 8 bits in 10-bit fields: blue at 0, green at 10, red at 20.
        auto add = [](float* sum, uint32_t value, float scale) {
            for (unsigned i = 0; i < 3; ++i)
                sum[i] += float((value >> (20 - i * 10)) & 255) * scale;
        };
        float sum[3] = {};
        add(sum, m_regs[0x1c0], 1);
        const unsigned lights = (m_regs[0x1c2] & 7) + 1;
        for (unsigned slot = 0; slot < lights; ++slot)
        {
            const unsigned light = (m_regs[0x1d9] >> (slot * 4)) & 7;
            add(sum, m_regs[0x143 + light * 0x10], 1);    // ambient
            add(sum, m_regs[0x142 + light * 0x10], 0.5f); // diffuse, half way
        }
        Colour lit{ 0, 0, 0, 255 };
        for (unsigned i = 0; i < 3; ++i)
            lit[i] = uint8_t(std::min(sum[i], 255.0f));
        return lit;
    }

    void Gpu::PrepareCombiner()
    {
        m_buffer = RegisterColour(m_regs[0xfd]);
        for (unsigned stage = 0; stage < 6; ++stage)
        {
            Stage& s = m_stages[stage];
            const unsigned r = stage < 4 ? 0xc0 + stage * 8 : 0xf0 + (stage - 4) * 8;
            const uint32_t sources = m_regs[r], operands = m_regs[r + 1], functions = m_regs[r + 2],
                           scales = m_regs[r + 4];
            s.constant = RegisterColour(m_regs[r + 3]);
            s.bufferRgb = stage >= 1 && stage <= 4 && (m_regs[0xe0] & (1u << (7 + stage)));
            s.bufferAlpha = stage >= 1 && stage <= 4 && (m_regs[0xe0] & (1u << (11 + stage)));
            // The previous stage's colour replaced by itself: the stages a game leaves unused.
            s.skip = stage && (sources & 0xf000f) == 0xf000f && (operands & 0x700f) == 0 &&
                     (functions & 0xf000f) == 0 && (scales & 0x30003) == 0;
            auto input = [&](unsigned id, bool alphaSource) -> uint8_t {
                if (id == 15 && stage == 0) // the first stage's "previous" stands for another source
                {
                    id = (sources >> (alphaSource ? 24 : 8)) & 15;
                    if (id == 13 || id == 15)
                        return 8;
                }
                if (id <= 1)
                    return uint8_t(id);
                if (id >= 3 && id <= 5)
                    return uint8_t(id - 1);
                if (id == 13)
                    return stage == 0 ? 8 : 5;
                if (id == 14)
                    return 6;
                if (id == 15)
                    return 7;
                return 8;
            };
            for (unsigned i = 0; i < 3; ++i)
            {
                s.rgbSource[i] = input((sources >> (i * 4)) & 15, false);
                s.alphaSource[i] = input((sources >> (16 + i * 4)) & 15, true);
                const unsigned operand = (operands >> (i * 4)) & 15;
                s.rgbChannel[i] = uint8_t(operand < 2     ? 4
                                          : operand >= 12 ? 2
                                          : operand >= 8  ? 1
                                          : operand >= 4  ? 0
                                                          : 3);
                s.rgbInvert[i] = operand & 1;
                const unsigned ao = (operands >> (12 + i * 4)) & 7;
                s.alphaChannel[i] = uint8_t(ao >= 6 ? 2 : ao >= 4 ? 1 : ao >= 2 ? 0 : 3);
                s.alphaInvert[i] = ao & 1;
            }
            s.rgbFunction = uint8_t(functions & 15);
            s.alphaFunction = uint8_t((functions >> 16) & 15);
            s.rgbScale = uint8_t(std::min(scales & 3, 2u));
            s.alphaScale = uint8_t(std::min((scales >> 16) & 3, 2u));
            s.alphaFromRed = (functions & 15) == 7;
        }
    }
    Colour Gpu::Combine(Colour primary, const std::array<Colour, 3>& textures) const
    {
        Colour in[9] = { primary, m_lit, textures[0], textures[1], textures[2], m_buffer, {}, {}, {} };
        for (const Stage& s : m_stages)
        {
            if (s.bufferRgb)
                for (unsigned i = 0; i < 3; ++i)
                    in[5][i] = in[7][i];
            if (s.bufferAlpha)
                in[5][3] = in[7][3];
            if (s.skip)
                continue;
            in[6] = s.constant;
            Colour rgb[3];
            int alpha[3];
            for (unsigned i = 0; i < 3; ++i)
            {
                rgb[i] = in[s.rgbSource[i]];
                if (s.rgbChannel[i] < 4)
                    rgb[i].fill(rgb[i][s.rgbChannel[i]]);
                if (s.rgbInvert[i])
                    for (auto& c : rgb[i])
                        c = uint8_t(255 - c);
                const uint8_t a = in[s.alphaSource[i]][s.alphaChannel[i]];
                alpha[i] = s.alphaInvert[i] ? 255 - a : a;
            }
            auto evaluate = [](unsigned function, int a, int b, int c) {
                switch (function)
                {
                case 0: return a;
                case 1: return a * b / 255;
                case 2: return a + b;
                case 3: return a + b - 128;
                case 4: return (a * c + b * (255 - c)) / 255;
                case 5: return a - b;
                case 8: return a * b / 255 + c;
                case 9: return std::min(a + b, 255) * c / 255;
                default: return 0;
                }
            };
            auto dot = [&] {
                int sum = 0;
                for (unsigned j = 0; j < 3; ++j)
                    sum += (int(rgb[0][j]) * 2 - 255) * (int(rgb[1][j]) * 2 - 255);
                return sum / 255;
            };
            Colour result{};
            const bool rgbDot = s.rgbFunction == 6 || s.rgbFunction == 7;
            const int rgbDotValue = rgbDot ? dot() : 0;
            for (unsigned channel = 0; channel < 3; ++channel)
            {
                const int value =
                    rgbDot ? rgbDotValue : evaluate(s.rgbFunction, rgb[0][channel], rgb[1][channel], rgb[2][channel]);
                result[channel] = uint8_t(std::clamp(value * (1 << s.rgbScale), 0, 255));
            }
            const int alphaValue = s.alphaFunction == 6 || s.alphaFunction == 7
                                       ? (rgbDot ? rgbDotValue : dot())
                                       : evaluate(s.alphaFunction, alpha[0], alpha[1], alpha[2]);
            result[3] = uint8_t(std::clamp(alphaValue * (1 << s.alphaScale), 0, 255));
            if (s.alphaFromRed)
                result[3] = result[0];
            in[7] = result;
        }
        return in[7];
    }
    Gpu::Target Gpu::PrepareTarget()
    {
        Target target;
        target.width = m_regs[0x11e] & 2047;
        target.height = ((m_regs[0x11e] >> 12) & 1023) + 1;
        const unsigned format = (m_regs[0x117] >> 16) & 7;
        target.format = format == 2 ? 3 : format == 3 ? 2 : format;
        target.bytes = PixelBytes(target.format);
        target.depthFormat = m_regs[0x116] & 3;
        target.depthBytes = target.depthFormat == 0 ? 2 : target.depthFormat == 2 ? 3 : target.depthFormat == 3 ? 4 : 0;
        if (!target.width || !target.bytes || !target.depthBytes)
            return target;
        const uint64_t pixels = uint64_t((target.width + 7) / 8) * ((target.height + 7) / 8) * 64;
        const bool needDepth = (m_regs[0x107] & 0x1001) || ((m_regs[0x105] & 1) && target.depthFormat == 3);
        if (needDepth)
        {
            target.depth = Map(uint64_t(m_regs[0x11c] & 0xfffffff) * 8, pixels * target.depthBytes);
            if (!target.depth)
                return target;
        }
        target.colour = Map(uint64_t(m_regs[0x11d] & 0xfffffff) * 8, pixels * target.bytes);
        return target;
    }
    bool Gpu::Hidden(const Target& target, unsigned x, unsigned y, float depth) const
    {
        if (!std::isfinite(depth))
            return true;
        const uint8_t* dp = target.depth + uint64_t(Morton(x, target.height - 1 - y, target.width)) * target.depthBytes;
        const uint32_t maxDepth = target.depthFormat == 0 ? 65535 : 16777215;
        const unsigned z = unsigned(double(std::clamp(depth, 0.0f, 1.0f)) * maxDepth);
        unsigned old = 0;
        for (unsigned i = 0; i < (target.depthFormat == 0 ? 2u : 3u); ++i)
            old |= unsigned(dp[i]) << (8 * i);
        return !Test((m_regs[0x107] >> 4) & 7, z, old);
    }
    void Gpu::Fragment(const Target& target, unsigned x, unsigned y, float depth, Colour colour)
    {
        const unsigned alpha = m_regs[0x104];
        if ((alpha & 1) && !Test((alpha >> 4) & 7, colour[3], (alpha >> 8) & 255))
            return;
        y = target.height - 1 - y; // window y grows upwards, the buffer's rows downwards, as a texture's
        const uint64_t index = Morton(x, y, target.width);
        const unsigned colourFormat = target.format, bytes = target.bytes, df = target.depthFormat,
                       db = target.depthBytes;
        if (!std::isfinite(depth))
            return;
        uint8_t* dst = target.colour + index * bytes;
        const uint32_t mask = m_regs[0x107], stencil = m_regs[0x105];
        uint8_t* dp = target.depth ? target.depth + index * db : nullptr;
        const uint32_t maxDepth = df == 0 ? 65535 : 16777215;
        const unsigned z = unsigned(double(std::clamp(depth, 0.0f, 1.0f)) * maxDepth);
        unsigned old = 0;
        if (dp)
            for (unsigned i = 0; i < (df == 0 ? 2u : 3u); ++i)
                old |= unsigned(dp[i]) << (8 * i);
        const bool depthPass = !(mask & 1) || Test((mask >> 4) & 7, z, old);
        const uint8_t reference = uint8_t(stencil >> 16), inputMask = uint8_t(stencil >> 24),
                      writeMask = uint8_t(stencil >> 8);
        const bool stencilPass =
            !(stencil & 1) || df != 3 || Test((stencil >> 4) & 7, reference & inputMask, dp[3] & inputMask);
        // 0x113 and 0x115 turn the colour, depth and stencil writes off whatever the masks say: a pass that only marks
        // the stencil or the depth draws no colour.
        if ((stencil & 1) && df == 3 && (m_regs[0x115] & 1))
        {
            const unsigned operation = (m_regs[0x106] >> (stencilPass ? (depthPass ? 8 : 4) : 0)) & 7;
            dp[3] = (dp[3] & ~writeMask) | (Stencil(operation, dp[3], reference) & writeMask);
        }
        if (!stencilPass || !depthPass)
            return;
        if ((mask & (1 << 12)) && (m_regs[0x115] & 2))
            for (unsigned i = 0; i < (df == 0 ? 2u : 3u); ++i)
                dp[i] = uint8_t(z >> (8 * i));
        if (!(m_regs[0x113] & 15))
            return;
        const Colour destination = DecodeColour(dst, colourFormat), constant = RegisterColour(m_regs[0x103]);
        Colour result{};
        auto factor = [&](unsigned f, unsigned channel) {
            switch (f)
            {
            case 0: return 0;
            case 1: return 255;
            case 2: return int(colour[channel]);
            case 3: return 255 - colour[channel];
            case 4: return int(destination[channel]);
            case 5: return 255 - destination[channel];
            case 6: return int(colour[3]);
            case 7: return 255 - colour[3];
            case 8: return int(destination[3]);
            case 9: return 255 - destination[3];
            case 10: return int(constant[channel]);
            case 11: return 255 - constant[channel];
            case 12: return int(constant[3]);
            case 13: return 255 - constant[3];
            case 14: return channel == 3 ? 255 : std::min(int(colour[3]), 255 - destination[3]);
            default: return 0;
            }
        };
        for (unsigned channel = 0; channel < 4; ++channel)
        {
            if (m_regs[0x100] & (1 << 8))
            {
                const uint32_t blend = m_regs[0x101];
                const bool a = channel == 3;
                const unsigned equation = (blend >> (a ? 8 : 0)) & 7;
                const int s = colour[channel] * factor((blend >> (a ? 24 : 16)) & 15, channel) / 255;
                const int d = destination[channel] * factor((blend >> (a ? 28 : 20)) & 15, channel) / 255;
                const int value = equation == 0 || equation >= 5 ? s + d
                                  : equation == 1                ? s - d
                                  : equation == 2                ? d - s
                                  : equation == 3                ? std::min(colour[channel], destination[channel])
                                                                 : std::max(colour[channel], destination[channel]);
                result[channel] = uint8_t(std::clamp(value, 0, 255));
            }
            else
                result[channel] = Logic(m_regs[0x102], colour[channel], destination[channel]);
            if (!(mask & (1u << (8 + channel))))
                result[channel] = destination[channel];
        }
        EncodeColour(dst, colourFormat, result);
    }
}
