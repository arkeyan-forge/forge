#include "gpu.h"
#include <algorithm>
#include <cmath>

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
            Raster(polygon[0], polygon[i], polygon[i + 1]);
    }
    void Gpu::Raster(const Vertex& a, const Vertex& b, const Vertex& c)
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
        const unsigned cull = m_regs[0x40] & 3;
        if ((cull == 1 && area > 0) || (cull == 2 && area < 0))
            return;
        const int left = int(std::clamp(std::floor(std::min({ x[0], x[1], x[2] })), 0.0f, float(width)));
        const int right = int(std::min(float(width - 1), std::ceil(std::max({ x[0], x[1], x[2] }))));
        const int bottom = int(std::clamp(std::floor(std::min({ y[0], y[1], y[2] })), 0.0f, float(height)));
        const int top = int(std::min(float(height - 1), std::ceil(std::max({ y[0], y[1], y[2] }))));
        const unsigned scissor = m_regs[0x65] & 3;
        for (int py = bottom; py <= top; ++py)
            for (int px = left; px <= right; ++px)
            {
                const bool inside = px >= int(m_regs[0x66] & 1023) && py >= int((m_regs[0x66] >> 16) & 1023) &&
                                    px <= int(m_regs[0x67] & 1023) && py <= int((m_regs[0x67] >> 16) & 1023);
                if ((scissor == 1 && inside) || (scissor == 3 && !inside))
                    continue;
                float bary[3] = { edge(x[1], y[1], x[2], y[2], px + 0.5f, py + 0.5f) / area,
                    edge(x[2], y[2], x[0], y[0], px + 0.5f, py + 0.5f) / area,
                    edge(x[0], y[0], x[1], y[1], px + 0.5f, py + 0.5f) / area };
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
                depth = (m_regs[0x4c] & 1) ? depth * Float24(m_regs[0x4d]) + Float24(m_regs[0x4e]) : -depth;
                if (!(m_regs[0x6d] & 1))
                    depth /= inverse;
                Colour primary{};
                std::array<Colour, 3> textures{};
                for (unsigned channel = 0; channel < 4; ++channel)
                {
                    float value = 0;
                    for (unsigned i = 0; i < 3; ++i)
                        value += bary[i] * iw[i] * vertices[i]->colour[channel];
                    primary[channel] = Byte(((m_regs[0x58] & 1) ? c.colour[channel] : value / inverse) * 255);
                }
                for (unsigned unit = 0; unit < 3; ++unit)
                {
                    const unsigned coordinate = unit == 2 && (m_regs[0x80] & (1 << 13)) ? 1 : unit;
                    float u = 0, v = 0;
                    for (unsigned i = 0; i < 3; ++i)
                    {
                        u += bary[i] * iw[i] * vertices[i]->uv[coordinate][0];
                        v += bary[i] * iw[i] * vertices[i]->uv[coordinate][1];
                    }
                    textures[unit] = Sample(unit, u / inverse, v / inverse);
                }
                Fragment(unsigned(px), unsigned(py), depth, Combine(primary, textures));
            }
    }
    Colour Gpu::Sample(unsigned unit, float u, float v)
    {
        if (!(m_regs[0x80] & (1 << unit)) || !std::isfinite(u) || !std::isfinite(v))
            return {};
        const unsigned base = unit == 0 ? 0x81 : unit == 1 ? 0x91 : 0x99;
        const uint32_t dim = m_regs[base + 1], config = m_regs[base + 2];
        const unsigned width = (dim >> 16) & 2047, height = dim & 2047;
        const unsigned format = m_regs[unit == 0 ? 0x8e : unit == 1 ? 0x96 : 0x9e] & 15;
        if (!width || !height || format > 13)
            return {};
        static constexpr unsigned bits[] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 };
        const uint64_t size = uint64_t((width + 7) / 8) * ((height + 7) / 8) * 64 * bits[format] / 8;
        const uint8_t* data = Map(uint64_t(m_regs[base + 4] & 0xfffffff) * 8, size);
        if (!data)
            return {};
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
                return RegisterColour(m_regs[base]);
            // t grows upwards, rows in memory downwards.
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
    Colour Gpu::Combine(Colour primary, const std::array<Colour, 3>& textures)
    {
        Colour previous{}, buffer = RegisterColour(m_regs[0xfd]);
        for (unsigned stage = 0; stage < 6; ++stage)
        {
            const unsigned r = stage < 4 ? 0xc0 + stage * 8 : 0xf0 + (stage - 4) * 8;
            const uint32_t sources = m_regs[r], operands = m_regs[r + 1], functions = m_regs[r + 2],
                           scales = m_regs[r + 4];
            const Colour constant = RegisterColour(m_regs[r + 3]);
            if (stage >= 1 && stage <= 4)
            {
                if (m_regs[0xe0] & (1u << (7 + stage)))
                    for (unsigned i = 0; i < 3; ++i)
                        buffer[i] = previous[i];
                if (m_regs[0xe0] & (1u << (11 + stage)))
                    buffer[3] = previous[3];
            }
            auto source = [&](unsigned id, bool alphaSource) {
                if (id == 0)
                    return primary;
                if (id >= 3 && id <= 5)
                    return textures[id - 3];
                if (id == 13)
                    return stage == 0 ? Colour{} : buffer;
                if (id == 14)
                    return constant;
                if (id == 15)
                {
                    if (stage)
                        return previous;
                    const unsigned fallback = (sources >> (alphaSource ? 24 : 8)) & 15;
                    if (fallback == 0)
                        return primary;
                    if (fallback >= 3 && fallback <= 5)
                        return textures[fallback - 3];
                    if (fallback == 14)
                        return constant;
                    return Colour{};
                }
                return Colour{};
            };
            Colour rgb[3], alpha[3];
            for (unsigned i = 0; i < 3; ++i)
            {
                rgb[i] = source((sources >> (i * 4)) & 15, false);
                alpha[i] = source((sources >> (16 + i * 4)) & 15, true);
                const unsigned operand = (operands >> (i * 4)) & 15;
                const unsigned channel = operand >= 12 ? 2 : operand >= 8 ? 1 : operand >= 4 ? 0 : 3;
                if (operand >= 2)
                    rgb[i].fill(rgb[i][channel]);
                if (operand & 1)
                    for (auto& c : rgb[i])
                        c = 255 - c;
                const unsigned ao = (operands >> (12 + i * 4)) & 7;
                const unsigned ac = ao >= 6 ? 2 : ao >= 4 ? 1 : ao >= 2 ? 0 : 3;
                alpha[i].fill(uint8_t((ao & 1) ? 255 - alpha[i][ac] : alpha[i][ac]));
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
            Colour result{};
            for (unsigned channel = 0; channel < 4; ++channel)
            {
                const bool a = channel == 3;
                const unsigned function = (functions >> (a ? 16 : 0)) & 15;
                int value;
                if (function == 6 || function == 7)
                {
                    int dot = 0;
                    for (unsigned j = 0; j < 3; ++j)
                        dot += (int(rgb[0][j]) * 2 - 255) * (int(rgb[1][j]) * 2 - 255);
                    value = dot / 255;
                }
                else
                    value = evaluate(function, (a ? alpha : rgb)[0][channel], (a ? alpha : rgb)[1][channel],
                        (a ? alpha : rgb)[2][channel]);
                result[channel] =
                    uint8_t(std::clamp(value * int(1u << std::min((scales >> (a ? 16 : 0)) & 3, 2u)), 0, 255));
            }
            if ((functions & 15) == 7)
                result[3] = result[0];
            previous = result;
        }
        return previous;
    }
    void Gpu::Fragment(unsigned x, unsigned y, float depth, Colour colour)
    {
        const unsigned alpha = m_regs[0x104];
        if ((alpha & 1) && !Test((alpha >> 4) & 7, colour[3], (alpha >> 8) & 255))
            return;
        const unsigned width = m_regs[0x11e] & 2047, height = ((m_regs[0x11e] >> 12) & 1023) + 1;
        y = height - 1 - y; // window y grows upwards, the buffer's rows downwards, as a texture's
        const uint64_t index = Morton(x, y, width);
        const unsigned format = (m_regs[0x117] >> 16) & 7;
        const unsigned colourFormat = format == 2 ? 3 : format == 3 ? 2 : format;
        const unsigned bytes = PixelBytes(colourFormat), df = m_regs[0x116] & 3,
                       db = df == 0   ? 2
                            : df == 2 ? 3
                            : df == 3 ? 4
                                      : 0;
        if (!bytes || !db || !std::isfinite(depth))
            return;
        uint8_t* dst = Map(uint64_t(m_regs[0x11d] & 0xfffffff) * 8 + index * bytes, bytes);
        const uint32_t mask = m_regs[0x107], stencil = m_regs[0x105];
        const bool needDepth = (mask & 0x1001) || ((stencil & 1) && df == 3);
        uint8_t* dp = needDepth ? Map(uint64_t(m_regs[0x11c] & 0xfffffff) * 8 + index * db, db) : nullptr;
        if (!dst || (needDepth && !dp))
            return;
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
        if ((stencil & 1) && df == 3)
        {
            const unsigned operation = (m_regs[0x106] >> (stencilPass ? (depthPass ? 8 : 4) : 0)) & 7;
            dp[3] = (dp[3] & ~writeMask) | (Stencil(operation, dp[3], reference) & writeMask);
        }
        if (!stencilPass || !depthPass)
            return;
        if (mask & (1 << 12))
            for (unsigned i = 0; i < (df == 0 ? 2u : 3u); ++i)
                dp[i] = uint8_t(z >> (8 * i));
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
