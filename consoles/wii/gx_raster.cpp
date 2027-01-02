#include "wii/gx_raster.h"
#include "host/atlas_glyphs.h"
#include "host/env.h"
#include "wii/gx_texture.h"
#include "wii/memory_map.h"
#include <algorithm>
#include <array>
#include <bit>
#include <atomic>
#include <charconv>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string_view>
#include <thread>

namespace wii::gx
{
    namespace
    {
        float XfFloat(const CommandProcessor& gp, uint32_t address)
        {
            return std::bit_cast<float>(gp.Xf(uint16_t(address)));
        }

        // The transform unit's registers [the SDK's GXSetViewport, GXSetProjection, GXSetChanCtrl, GXSetTexCoordGen].
        namespace xf
        {
            constexpr uint32_t NormalMatrix = 0x0400, Light = 0x0600, Channels = 0x1009, Ambient = 0x100A,
                               Material = 0x100C, ColourControl = 0x100E, Viewport = 0x101A, Projection = 0x1020,
                               TexGens = 0x103F, TexGen = 0x1040;
        }
        constexpr float ScreenOffset = 342; // the viewport's and the scissor's origin

        constexpr uint8_t TextureInput = 16, RasterInput = 20, KonstInput = 24, OneInput = 28, HalfInput = 29,
                          ZeroInput = 30;

        uint8_t Clamp8(int32_t value) { return uint8_t(std::clamp(value, 0, 255)); }

        // A 32-bit RGBA register (R in the top byte) as 0-255 floats.
        void Unpack(uint32_t rgba, float out[4])
        {
            for (int i = 0; i < 4; i++)
                out[i] = float((rgba >> (24 - 8 * i)) & 0xFF);
        }

        using Vector = std::array<float, 3>;

        float Dot(const Vector& a, const Vector& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

        float Normalize(Vector& vector)
        {
            const float length = std::sqrt(Dot(vector, vector));
            if (length > 0)
                for (float& component : vector)
                    component /= length;
            return length;
        }

        float LightFactor(
            const CommandProcessor& gp, uint32_t light, uint32_t control, const Vector& view, const Vector& normal)
        {
            Vector direction{}, halfAngle{};
            for (uint32_t i = 0; i < 3; ++i)
            {
                direction[i] = XfFloat(gp, light + 10 + i) - view[i];
                halfAngle[i] = XfFloat(gp, light + 13 + i);
            }
            float distance = Normalize(direction);
            const float cosine = Dot(normal, direction);
            float attenuation = 1;
            if ((control & (1 << 9)) != 0)
            {
                const bool spot = (control & (1 << 10)) != 0;
                const float angle = spot         ? std::max(0.0f, Dot(direction, halfAngle))
                                    : cosine > 0 ? std::max(0.0f, Dot(normal, halfAngle))
                                                 : 0;
                // Specular lights reuse both attenuation polynomials with N.H instead of distance.
                if (!spot)
                    distance = angle;
                const float numerator = std::max(
                    0.0f, XfFloat(gp, light + 4) + angle * (XfFloat(gp, light + 5) + angle * XfFloat(gp, light + 6)));
                const float denominator =
                    XfFloat(gp, light + 7) + distance * (XfFloat(gp, light + 8) + distance * XfFloat(gp, light + 9));
                attenuation = denominator > 0 ? numerator / denominator : 0;
            }
            const uint32_t diffuse = (control >> 7) & 3;
            return attenuation * (diffuse == 0 ? 1 : diffuse == 1 ? cosine : std::max(0.0f, cosine));
        }

        void LightChannel(const CommandProcessor& gp, uint32_t control, const Vector& view, const Vector& normal,
            const float ambient[4], const float material[4], int first, int end, float out[4])
        {
            float illumination[4];
            std::copy_n(ambient, 4, illumination);
            const uint32_t mask = ((control >> 2) & 0xF) | ((control >> 7) & 0xF0);
            for (uint32_t i = 0; i < 8; ++i)
            {
                if ((mask & (1 << i)) == 0)
                    continue;
                const uint32_t light = xf::Light + 0x10 * i;
                const float factor = LightFactor(gp, light, control, view, normal);
                float colour[4];
                Unpack(gp.Xf(uint16_t(light + 3)), colour);
                for (int c = first; c < end; ++c)
                    illumination[c] += factor * colour[c];
            }
            for (int c = first; c < end; ++c)
                out[c] = material[c] * std::clamp(illumination[c], 0.0f, 255.0f) / 255;
        }

        void ToScreen(const CommandProcessor& gp, Rasterizer::Screen& out)
        {
            out.inverseW = out.clip[3] != 0 ? 1 / out.clip[3] : 0;
            const float wd = XfFloat(gp, xf::Viewport), ht = XfFloat(gp, xf::Viewport + 1),
                        zRange = XfFloat(gp, xf::Viewport + 2), xOrigin = XfFloat(gp, xf::Viewport + 3),
                        yOrigin = XfFloat(gp, xf::Viewport + 4), farZ = XfFloat(gp, xf::Viewport + 5);
            out.x = xOrigin - ScreenOffset + out.clip[0] * out.inverseW * wd;
            out.y = yOrigin - ScreenOffset + out.clip[1] * out.inverseW * ht;
            out.z = std::clamp(farZ + out.clip[2] * out.inverseW * zRange, 0.0f, 16777215.0f);
        }

        constexpr uint32_t MaxRasterThreads = 8;
        constexpr uint64_t ParallelPixels = 4096;

        uint32_t RasterThreads(uint32_t requested)
        {
            if (requested != 0)
                return std::clamp(requested, 1u, MaxRasterThreads);
            if (const char* value = arkeyanenv::Get("ARKEYAN_WII_RASTER_THREADS"))
            {
                const std::string_view text(value);
                const auto result = std::from_chars(text.data(), text.data() + text.size(), requested);
                if (result.ec == std::errc{} && result.ptr == text.data() + text.size() && requested != 0)
                    return std::min(requested, MaxRasterThreads);
            }
            const uint32_t available = std::thread::hardware_concurrency();
            return std::clamp(available > 1 ? available - 1 : 1u, 1u, MaxRasterThreads);
        }
    }

    struct Rasterizer::Workers
    {
        struct alignas(64) Band
        {
            RasterStats counts;
        };

        Rasterizer& m_rasterizer;
        const uint32_t m_count;
        std::array<std::thread, MaxRasterThreads - 1> m_threads;
        std::array<Band, MaxRasterThreads> m_bands;
        std::mutex m_mutex;
        std::condition_variable m_ready, m_done;
        const CommandProcessor* m_processor = nullptr;
        Efb* m_target = nullptr;
        int32_t m_lastY = 0, m_bandHeight = 0;
        std::atomic<int32_t> m_nextY{ 0 };
        uint32_t m_pending = 0;
        uint64_t m_generation = 0;
        bool m_stopping = false;

        Workers(Rasterizer& owner, uint32_t threadCount) : m_rasterizer(owner), m_count(threadCount)
        {
            try
            {
                for (uint32_t i = 1; i < m_count; ++i)
                    m_threads[i - 1] = std::thread([this, i] { Work(i); });
            }
            catch (...)
            {
                Stop();
                throw;
            }
        }

        ~Workers() { Stop(); }

        void Stop()
        {
            {
                const std::lock_guard lock(m_mutex);
                m_stopping = true;
            }
            m_ready.notify_all();
            for (auto& thread : m_threads)
                if (thread.joinable())
                    thread.join();
        }

        void Render(uint32_t index)
        {
            for (;;)
            {
                const int32_t begin = m_nextY.fetch_add(m_bandHeight, std::memory_order_relaxed);
                if (begin >= m_lastY)
                    return;
                const int32_t end = std::min(begin + m_bandHeight, m_lastY);
                m_rasterizer.RasterBand(*m_processor, *m_target, begin, end, m_bands[index].counts);
            }
        }

        void Work(uint32_t index)
        {
            uint64_t seen = 0;
            std::unique_lock lock(m_mutex);
            for (;;)
            {
                m_ready.wait(lock, [&] { return m_stopping || m_generation != seen; });
                if (m_stopping)
                    return;
                seen = m_generation;
                lock.unlock();
                Render(index);
                lock.lock();
                if (--m_pending == 0)
                    m_done.notify_one();
            }
        }

        void Run(const CommandProcessor& gp, Efb& efb, int32_t begin, int32_t end)
        {
            {
                const std::lock_guard lock(m_mutex);
                m_processor = &gp;
                m_target = &efb;
                m_lastY = end;
                m_bandHeight = std::max(1, (end - begin + int32_t(m_count * 4) - 1) / int32_t(m_count * 4));
                m_nextY.store(begin, std::memory_order_relaxed);
                for (auto& band : m_bands)
                    band.counts = {};
                m_pending = m_count - 1;
                ++m_generation;
            }
            m_ready.notify_all();
            Render(0);
            {
                std::unique_lock lock(m_mutex);
                m_done.wait(lock, [&] { return m_pending == 0; });
            }
            for (uint32_t i = 0; i < m_count; ++i)
            {
                const RasterStats& counts = m_bands[i].counts;
                m_rasterizer.stats.triangles += counts.triangles;
                m_rasterizer.stats.culled += counts.culled;
                m_rasterizer.stats.pixels += counts.pixels;
                m_rasterizer.stats.textured += counts.textured;
                m_rasterizer.stats.badTextures += counts.badTextures;
            }
        }
    };

    Rasterizer::Rasterizer(uint32_t threadCount)
    {
        const uint32_t count = RasterThreads(threadCount);
        if (count > 1)
            m_workers = std::make_unique<Workers>(*this, count);
    }

    Rasterizer::~Rasterizer() = default;

    static Rasterizer::Screen ToClip(const CommandProcessor& gp, const Vertex& vertex)
    {
        Rasterizer::Screen out{};
        const uint32_t row = uint32_t(vertex.positionMatrix) * 4;
        Vector view{};
        for (int r = 0; r < 3; r++)
            view[r] = XfFloat(gp, row + 4 * r) * vertex.position[0] +
                      XfFloat(gp, row + 4 * r + 1) * vertex.position[1] +
                      XfFloat(gp, row + 4 * r + 2) * vertex.position[2] + XfFloat(gp, row + 4 * r + 3);

        float p[6];
        for (int i = 0; i < 6; i++)
            p[i] = XfFloat(gp, xf::Projection + i);
        const bool orthographic = gp.Xf(xf::Projection + 6) != 0;
        float (&clip)[4] = out.clip;
        if (orthographic)
        {
            clip[0] = p[0] * view[0] + p[1];
            clip[1] = p[2] * view[1] + p[3];
            clip[2] = p[4] * view[2] + p[5];
            clip[3] = 1;
        }
        else
        {
            clip[0] = p[0] * view[0] + p[1] * view[2];
            clip[1] = p[2] * view[1] + p[3] * view[2];
            clip[2] = p[4] * view[2] + p[5];
            clip[3] = -view[2];
        }
        const uint32_t channels = std::min(gp.Xf(xf::Channels) & 3, 2u);
        Vector normal{};
        bool needsNormal = false;
        for (uint32_t c = 0; c < channels; ++c)
            needsNormal |=
                ((gp.Xf(uint16_t(xf::ColourControl + c)) | gp.Xf(uint16_t(xf::ColourControl + 2 + c))) & 2) != 0;
        if (needsNormal)
        {
            // Position indices count rows: four words per position row, three per normal row.
            const uint32_t normalRow = xf::NormalMatrix + uint32_t(vertex.positionMatrix) * 3;
            for (uint32_t r = 0; r < 3; ++r)
                for (uint32_t i = 0; i < 3; ++i)
                    normal[r] += XfFloat(gp, normalRow + 3 * r + i) * vertex.normal[i];
            Normalize(normal);
        }
        for (int c = 0; c < 2; c++)
        {
            const uint32_t colourControl = gp.Xf(uint16_t(xf::ColourControl + c)),
                           alphaControl = gp.Xf(uint16_t(xf::ColourControl + 2 + c));
            float material[4];
            Unpack(gp.Xf(uint16_t(xf::Material + c)), material);
            for (int i = 0; i < 3; i++)
                out.colour[c][i] = (colourControl & 1) ? float(vertex.colour[c][i]) : material[i];
            out.colour[c][3] = (alphaControl & 1) ? float(vertex.colour[c][3]) : material[3];
            if (uint32_t(c) >= channels)
                continue;
            float ambient[4];
            Unpack(gp.Xf(uint16_t(xf::Ambient + c)), ambient);
            for (int i = 0; i < 4; ++i)
            {
                material[i] = out.colour[c][i];
                if (((i == 3 ? alphaControl : colourControl) & (1 << 6)) != 0)
                    ambient[i] = float(vertex.colour[c][i]);
            }
            if ((colourControl & 2) != 0)
                LightChannel(gp, colourControl, view, normal, ambient, material, 0, 3, out.colour[c]);
            if ((alphaControl & 2) != 0)
                LightChannel(gp, alphaControl, view, normal, ambient, material, 3, 4, out.colour[c]);
        }

        // Texture coordinates: each generation's source row through its matrix (2 x 4 or 3 x 4).
        const uint32_t generations = std::min(gp.Xf(xf::TexGens) & 0xF, 8u);
        for (uint32_t n = 0; n < generations; n++)
        {
            const uint32_t info = gp.Xf(uint16_t(xf::TexGen + n));
            const uint32_t source = (info >> 7) & 0x1F;
            float input[4] = { 0, 0, 1, 1 };
            if (source == 0)
                for (int i = 0; i < 3; i++)
                    input[i] = vertex.position[i];
            else if (source >= 5 && source <= 12)
            {
                input[0] = vertex.texture[source - 5][0];
                input[1] = vertex.texture[source - 5][1];
            }
            const uint32_t matrix = uint32_t(vertex.textureMatrix[n]) * 4;
            float st[3];
            for (int r = 0; r < 3; r++)
                st[r] = XfFloat(gp, matrix + 4 * r) * input[0] + XfFloat(gp, matrix + 4 * r + 1) * input[1] +
                        XfFloat(gp, matrix + 4 * r + 2) * input[2] + XfFloat(gp, matrix + 4 * r + 3) * input[3];
            if (vertex.textureMatrix[n] == 60) // GX_IDENTITY, whose rows the SDK never loads
            {
                st[0] = input[0];
                st[1] = input[1];
                st[2] = 1;
            }
            const bool projected = (info >> 1) & 1;
            out.texture[n][0] = projected && st[2] != 0 ? st[0] / st[2] : st[0];
            out.texture[n][1] = projected && st[2] != 0 ? st[1] / st[2] : st[1];
        }
        return out;
    }

    Rasterizer::Screen Transform(const CommandProcessor& gp, const Vertex& vertex)
    {
        auto out = ToClip(gp, vertex);
        ToScreen(gp, out);
        return out;
    }

    const Rasterizer::Texture& Rasterizer::Map(const CommandProcessor& gp, const uint8_t* base, uint32_t map)
    {
        Texture& texture = textures[map & 7];
        if (textureDraw[map & 7] == draws)
            return texture;
        textureDraw[map & 7] = draws;
        // Maps 0-3 at BP 0x80/0x88/0x94 + map, 4-7 at 0xA0/0xA8/0xB4 + map - 4 [GXLoadTexObj].
        const uint32_t group = map < 4 ? 0x80 + map : 0xA0 + map - 4;
        const uint32_t image = gp.Bp(uint8_t(group + 8)), address = (gp.Bp(uint8_t(group + 0x14)) & 0xFFFFFF) << 5;
        const uint32_t width = (image & 0x3FF) + 1, height = ((image >> 10) & 0x3FF) + 1, format = (image >> 20) & 0xF;
        texture.mode = gp.Bp(uint8_t(group));
        const uint32_t cached = 0x80000000u | (address & 0x1FFFFFFFu);
        const uint32_t size = EncodedSize(TextureFormat(format), width, height);
        // Exact byte comparison also detects rewrites at the same address, without hash collisions.
        const bool readable = base != nullptr && size != 0 && InMemory(cached, size);
        const bool indexed = format >= 8 && format <= 10;
        const uint32_t palette = indexed ? gp.Bp(uint8_t(group + 0x18)) & 0xFFF : 0;
        const uint32_t paletteOffset = (palette & 0x3FF) * 32;
        const uint32_t entries = indexed ? std::min((32768 - paletteOffset) / 2, format == 8   ? 16u
                                                                                 : format == 9 ? 256u
                                                                                               : 16384u)
                                         : 0;
        const uint32_t paletteSize = entries * 2;
        // A listed glyph atlas is drawn again when the style changes (wii/glyphs.h).
        const bool glyphCandidate = glyphs::Candidate(width, height);
        const uint32_t generation = glyphCandidate ? glyphs::Generation() : 0;
        if (readable && texture.valid && texture.glyphGeneration == generation && texture.address == address &&
            texture.width == width && texture.height == height && texture.format == format &&
            texture.palette == palette && texture.paletteBytes.size() == paletteSize &&
            (paletteSize == 0 ||
                std::memcmp(texture.paletteBytes.data(), gp.Tlut() + paletteOffset, paletteSize) == 0) &&
            texture.encoded.size() == size && std::memcmp(texture.encoded.data(), base + cached, size) == 0)
            return texture;
        texture.address = address;
        texture.width = width;
        texture.height = height;
        texture.format = format;
        texture.palette = palette;
        texture.rgba.resize(size_t(width) * height * 4);
        texture.valid =
            readable && Decode(TextureFormat(format), base + cached, size, width, height, texture.rgba.data(),
                            gp.Tlut() + paletteOffset, TlutFormat((palette >> 10) & 3), entries);
        if (texture.valid)
        {
            texture.paletteBytes.assign(gp.Tlut() + paletteOffset, gp.Tlut() + paletteOffset + paletteSize);
            texture.encoded.resize(size);
            std::memcpy(texture.encoded.data(), base + cached, size);
            if (glyphCandidate)
                glyphs::Redraw(glyphs::Hash(base + cached, size), width, height, texture.rgba.data());
            texture.glyphGeneration = generation;
        }
        if (!texture.valid)
            stats.badTextures++;
        return texture;
    }

    namespace
    {
        // The texture's colour at (s, t), normalised: nearest, or bilinear when its magnification filter is linear.
        void Sample(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height, uint32_t mode, float s, float t,
            int32_t out[4])
        {
            auto wrap = [](int32_t i, int32_t size, uint32_t how) {
                if (how == 1)
                {
                    if (std::has_single_bit(uint32_t(size)))
                        return int32_t(uint32_t(i) & uint32_t(size - 1));
                    const int32_t remainder = i % size;
                    return remainder < 0 ? remainder + size : remainder;
                }
                if (how == 2) // mirror
                {
                    const int32_t period = 2 * size;
                    const int32_t remainder = i % period;
                    const int32_t m = remainder < 0 ? remainder + period : remainder;
                    return m < size ? m : period - 1 - m;
                }
                return std::clamp(i, 0, size - 1);
            };
            const uint32_t wrapS = mode & 3, wrapT = (mode >> 2) & 3;
            const float x = s * float(width) - 0.5f, y = t * float(height) - 0.5f;
            if (((mode >> 4) & 1) == 0)
            {
                const int32_t i = wrap(int32_t(std::floor(x + 0.5f)), int32_t(width), wrapS),
                              j = wrap(int32_t(std::floor(y + 0.5f)), int32_t(height), wrapT);
                const uint8_t* p = &rgba[(size_t(j) * width + size_t(i)) * 4];
                for (int c = 0; c < 4; c++)
                    out[c] = p[c];
                return;
            }
            const float fx = std::floor(x), fy = std::floor(y);
            const float ax = x - fx, ay = y - fy;
            const int32_t i0 = wrap(int32_t(fx), int32_t(width), wrapS),
                          i1 = wrap(int32_t(fx) + 1, int32_t(width), wrapS),
                          j0 = wrap(int32_t(fy), int32_t(height), wrapT),
                          j1 = wrap(int32_t(fy) + 1, int32_t(height), wrapT);
            const uint8_t* p00 = &rgba[(size_t(j0) * width + size_t(i0)) * 4];
            const uint8_t* p10 = &rgba[(size_t(j0) * width + size_t(i1)) * 4];
            const uint8_t* p01 = &rgba[(size_t(j1) * width + size_t(i0)) * 4];
            const uint8_t* p11 = &rgba[(size_t(j1) * width + size_t(i1)) * 4];
            for (int c = 0; c < 4; c++)
                out[c] = int32_t(
                    std::lround((p00[c] * (1 - ax) + p10[c] * ax) * (1 - ay) + (p01[c] * (1 - ax) + p11[c] * ax) * ay));
        }

        // The TEV's constant inputs [GXSetTevKColorSel, GXSetTevKAlphaSel]: fractions of one, or a konst register's
        // colour or one of its components.
        int32_t KonstValue(const int32_t konst[4][4], uint32_t select, int channel, bool alpha)
        {
            if (select < 8)
                return (8 - int32_t(select)) * 255 / 8;
            if (!alpha && select >= 12 && select <= 15)
                return konst[select - 12][channel];
            if (select >= 16 && select <= 31)
                return konst[(select - 16) % 4][(select - 16) / 4];
            return 0;
        }

        bool Compare(uint32_t function, int32_t value, int32_t reference)
        {
            switch (function)
            {
            case 0: return false;
            case 1: return value < reference;
            case 2: return value == reference;
            case 3: return value <= reference;
            case 4: return value > reference;
            case 5: return value != reference;
            case 6: return value >= reference;
            default: return true;
            }
        }

        int32_t BlendFactor(uint32_t factor, bool source, const int32_t src[4], const int32_t dst[4], int channel)
        {
            switch (factor)
            {
            case 0: return 0;
            case 1: return 255;
            case 2: return source ? dst[channel] : src[channel];
            case 3: return 255 - (source ? dst[channel] : src[channel]);
            case 4: return src[3];
            case 5: return 255 - src[3];
            case 6: return dst[3];
            default: return 255 - dst[3];
            }
        }
    } // namespace

    void Rasterizer::Triangle(const CommandProcessor& gp, const Screen& a, const Screen& b, const Screen& c)
    {
        stats.triangles++;
        Screen polygon[9] = { a, b, c }, clipped[9];
        uint32_t count = 3;
        if (gp.Xf(xf::Projection + 6) == 0)
        {
            // Keep the divide away from zero even when the projection's near plane passes through the eye.
            constexpr float MinW = 1e-6f;
            for (int plane = 0; plane < 2; ++plane)
            {
                auto distance = [plane](const Screen& vertex) {
                    return plane == 0 ? vertex.clip[2] + vertex.clip[3] : vertex.clip[3] - MinW;
                };
                auto inside = [plane](float value) { return plane == 0 ? value >= 0 : value > 0; };
                uint32_t output = 0;
                const Screen* previous = &polygon[count - 1];
                float previousDistance = distance(*previous);
                for (uint32_t i = 0; i < count; ++i)
                {
                    const Screen& current = polygon[i];
                    const float currentDistance = distance(current);
                    if (inside(previousDistance) != inside(currentDistance))
                    {
                        const float t = previousDistance / (previousDistance - currentDistance);
                        Screen intersection{};
                        for (int j = 0; j < 4; ++j)
                            intersection.clip[j] = std::lerp(previous->clip[j], current.clip[j], t);
                        for (int channel = 0; channel < 2; ++channel)
                            for (int j = 0; j < 4; ++j)
                                intersection.colour[channel][j] =
                                    std::lerp(previous->colour[channel][j], current.colour[channel][j], t);
                        for (int texture = 0; texture < 8; ++texture)
                            for (int j = 0; j < 2; ++j)
                                intersection.texture[texture][j] =
                                    std::lerp(previous->texture[texture][j], current.texture[texture][j], t);
                        // Roundoff at an intersection must not move it back across the plane.
                        if (plane == 0)
                            intersection.clip[2] = -intersection.clip[3];
                        else
                            intersection.clip[3] = MinW;
                        clipped[output++] = intersection;
                    }
                    if (inside(currentDistance))
                        clipped[output++] = current;
                    previous = &current;
                    previousDistance = currentDistance;
                }
                count = output;
                if (count < 3)
                    return;
                std::copy_n(clipped, count, polygon);
            }
        }
        for (uint32_t i = 0; i < count; ++i)
            ToScreen(gp, polygon[i]);
        float area = 0;
        for (uint32_t i = 1; i + 1 < count && area == 0; ++i)
            area = (polygon[i].x - polygon[0].x) * (polygon[i + 1].y - polygon[0].y) -
                   (polygon[i + 1].x - polygon[0].x) * (polygon[i].y - polygon[0].y);
        if (area == 0)
            return;
        // GX's front faces are clockwise on the screen (y down): area > 0. Cull once for the input triangle.
        const uint32_t cull = (gp.Bp(0x00) >> 14) & 3;
        if (cull == 3 || (cull == 1 && area < 0) || (cull == 2 && area > 0))
        {
            stats.culled++;
            return;
        }
        for (uint32_t i = 1; i + 1 < count; ++i)
            PrepareTriangle(gp, polygon[0], polygon[i], polygon[i + 1]);
    }

    void Rasterizer::PrepareTriangle(const CommandProcessor& gp, const Screen& a, const Screen& b, const Screen& c)
    {
        const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
        if (area == 0)
            return;
        // The scissor [GXSetScissor]: BP 0x20 top (bits 0-10) and left (12-22), BP 0x21 bottom and right, inclusive, all
        // + 342.
        const int32_t top = int32_t(gp.Bp(0x20) & 0x7FF) - 342, left = int32_t((gp.Bp(0x20) >> 12) & 0x7FF) - 342;
        const int32_t bottom = int32_t(gp.Bp(0x21) & 0x7FF) - 342, right = int32_t((gp.Bp(0x21) >> 12) & 0x7FF) - 342;
        const int32_t x0 = std::max({ int32_t(std::floor(std::min({ a.x, b.x, c.x }))), left, 0 });
        const int32_t x1 = std::min({ int32_t(std::ceil(std::max({ a.x, b.x, c.x }))), right, int32_t(EfbWidth) - 1 });
        const int32_t y0 = std::max({ int32_t(std::floor(std::min({ a.y, b.y, c.y }))), top, 0 });
        const int32_t y1 =
            std::min({ int32_t(std::ceil(std::max({ a.y, b.y, c.y }))), bottom, int32_t(EfbHeight) - 1 });
        if (x0 > x1 || y0 > y1)
            return;

        const float inverseArea = 1 / area;
        // A shared edge belongs to just one triangle: include top/left edges, for either winding.
        auto topLeft = [area](const Screen& from, const Screen& to) {
            const float dx = area > 0 ? to.x - from.x : from.x - to.x;
            const float dy = area > 0 ? to.y - from.y : from.y - to.y;
            return dy < 0 || (dy == 0 && dx > 0);
        };
        const bool edgeA = topLeft(b, c), edgeB = topLeft(c, a), edgeC = topLeft(a, b);
        m_triangles.push_back({ a, b, c, x0, x1, y0, y1, inverseArea, edgeA, edgeB, edgeC });
    }

    void Rasterizer::RasterBand(
        const CommandProcessor& gp, Efb& efb, int32_t firstY, int32_t lastY, RasterStats& counts) const
    {
        for (const auto& triangle : m_triangles)
            if (triangle.y0 < lastY && triangle.y1 >= firstY)
                RasterTriangle(gp, triangle, efb, firstY, lastY, counts);
    }

    int32_t Rasterizer::TevPart::Multiply(const int32_t values[32], int channel) const
    {
        const int32_t b = values[source[channel][1]] & 0xFF, c = values[source[channel][2]] & 0xFF;
        // Byte modulation stays inside both the signed and unsigned clamp ranges.
        return (b * (c + (c >> 7))) >> 8;
    }

    int32_t Rasterizer::TevPart::Evaluate(const int32_t values[32], int channel) const
    {
        const auto& inputs = source[channel];
        const int32_t d = values[inputs[3]];
        if (operation == Operation::Pass)
            return std::clamp(d, int32_t(minimum), int32_t(maximum));
        if (operation == Operation::Multiply)
            return Multiply(values, channel);
        const int32_t b = values[inputs[1]] & 0xFF, c = values[inputs[2]] & 0xFF;
        if (operation == Operation::Compare)
        {
            int32_t a = values[inputs[0]] & 255, compared = b;
            // Packed comparisons use R as the least significant byte; alpha compares only its own inputs.
            if (channel != 3 && scale < 3)
            {
                a = compared = 0;
                for (uint32_t component = 0; component <= scale; ++component)
                {
                    a |= (values[source[component][0]] & 255) << (8 * component);
                    compared |= (values[source[component][1]] & 255) << (8 * component);
                }
            }
            const bool passed = subtract ? a == compared : a > compared;
            return std::clamp(d + (passed ? c : 0), int32_t(minimum), int32_t(maximum));
        }
        const int32_t factor = c + (c >> 7);
        const int32_t a = values[inputs[0]] & 0xFF;
        const int32_t lerp = (a * (256 - factor) + b * factor) >> 8;
        int32_t value = (subtract ? d - lerp : d + lerp) + bias;
        value = scale == 1 ? value * 2 : scale == 2 ? value * 4 : scale == 3 ? value / 2 : value;
        return std::clamp(value, int32_t(minimum), int32_t(maximum));
    }

    void Rasterizer::RasterTriangle(const CommandProcessor& gp, const PreparedTriangle& triangle, Efb& efb,
        int32_t firstY, int32_t lastY, RasterStats& counts) const
    {
        const Screen &a = triangle.a, &b = triangle.b, &c = triangle.c;
        const int32_t x0 = triangle.x0, x1 = triangle.x1;
        const int32_t y0 = std::max(triangle.y0, firstY), y1 = std::min(triangle.y1, lastY - 1);
        const float inverseArea = triangle.inverseArea;
        const bool edgeA = triangle.edgeA, edgeB = triangle.edgeB, edgeC = triangle.edgeC;
        const uint32_t stages = m_stageCount;
        const uint32_t zMode = gp.Bp(0x40), blend = gp.Bp(0x41);
        const bool sourceAlphaBlend = (blend & (1 | 7 << 5 | 7 << 8 | 1 << 11)) == (1 | 5 << 5 | 4 << 8);
        for (int32_t y = y0; y <= y1; y++)
            for (int32_t x = x0; x <= x1; x++)
            {
                const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                const float wa = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) * inverseArea;
                const float wb = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) * inverseArea;
                const float wc = ((a.x - px) * (b.y - py) - (b.x - px) * (a.y - py)) * inverseArea;
                if (wa < 0 || wb < 0 || wc < 0 || (wa == 0 && !edgeA) || (wb == 0 && !edgeB) || (wc == 0 && !edgeC))
                    continue;
                const size_t at = size_t(y) * EfbWidth + size_t(x);
                const uint32_t depth = uint32_t(std::clamp(wa * a.z + wb * b.z + wc * c.z, 0.0f, 16777215.0f));
                const bool depthTest = (zMode & 1) != 0;
                if (depthTest && !Compare((zMode >> 1) & 7, int32_t(depth), int32_t(efb.depth[at])))
                    continue;

                // Perspective-correct attributes.
                const float w = wa * a.inverseW + wb * b.inverseW + wc * c.inverseW;
                const float pa = wa * a.inverseW / w, pb = wb * b.inverseW / w, pc = wc * c.inverseW / w;

                int32_t source[4];
                if (m_colourModulations != 0)
                {
                    const TevStage& stage = m_stages[0];
                    const uint32_t n = stage.coordinate, channel = stage.channel;
                    const float ts = pa * a.texture[n][0] + pb * b.texture[n][0] + pc * c.texture[n][0];
                    const float tt = pa * a.texture[n][1] + pb * b.texture[n][1] + pc * c.texture[n][1];
                    int32_t texel[4];
                    Sample(stage.texture->rgba, stage.texture->width, stage.texture->height, stage.texture->mode, ts,
                        tt, texel);
                    for (int ch = 0; ch < 4; ++ch)
                    {
                        int32_t value = int32_t(pa * a.colour[channel][ch] + pb * b.colour[channel][ch] +
                                                pc * c.colour[channel][ch]) &
                                        0xFF;
                        const int32_t factor = texel[ch] + (texel[ch] >> 7);
                        const uint32_t modulations = ch == 3 ? m_alphaModulations : m_colourModulations;
                        for (uint32_t i = 0; i < modulations; ++i)
                            value = (value * factor) >> 8;
                        source[ch] = value;
                    }
                }
                else
                {
                    int32_t values[32];
                    std::memcpy(values, tevRegisters, sizeof(tevRegisters));
                    values[OneInput] = 255;
                    values[HalfInput] = 128;
                    values[ZeroInput] = 0;
                    int32_t rasterised[2][4], sampled[16][4];
                    bool rasterReady[2] = {};
                    for (uint32_t s = 0; s < stages; ++s)
                    {
                        const TevStage& stage = m_stages[s];
                        const uint32_t channel = stage.channel;
                        if (channel < 2)
                        {
                            if (!rasterReady[channel])
                            {
                                for (int ch = 0; ch < 4; ++ch)
                                    rasterised[channel][ch] =
                                        int32_t(pa * a.colour[channel][ch] + pb * b.colour[channel][ch] +
                                                pc * c.colour[channel][ch]);
                                rasterReady[channel] = true;
                            }
                            std::copy_n(rasterised[channel], 4, values + RasterInput);
                        }
                        else
                            std::fill_n(values + RasterInput, 4, 0);
                        if (stage.texture)
                        {
                            if (stage.sample == s)
                            {
                                const uint32_t n = stage.coordinate;
                                const float ts = pa * a.texture[n][0] + pb * b.texture[n][0] + pc * c.texture[n][0];
                                const float tt = pa * a.texture[n][1] + pb * b.texture[n][1] + pc * c.texture[n][1];
                                Sample(stage.texture->rgba, stage.texture->width, stage.texture->height,
                                    stage.texture->mode, ts, tt, sampled[s]);
                            }
                            std::copy_n(sampled[stage.sample], 4, values + TextureInput);
                        }
                        else
                            std::fill_n(values + TextureInput, 4, 255);
                        std::copy_n(stage.konst, 4, values + KonstInput);
                        if (stage.multiply)
                        {
                            for (int ch = 0; ch < 3; ++ch)
                                values[stage.colour.destination * 4 + ch] = stage.colour.Multiply(values, ch);
                            values[stage.alpha.destination * 4 + 3] = stage.alpha.Multiply(values, 3);
                        }
                        else
                        {
                            // Packed compares must read the whole old register before any component is overwritten.
                            int32_t colour[3];
                            for (int ch = 0; ch < 3; ++ch)
                                colour[ch] = stage.colour.Evaluate(values, ch);
                            std::copy_n(colour, 3, values + stage.colour.destination * 4);
                            values[stage.alpha.destination * 4 + 3] = stage.alpha.Evaluate(values, 3);
                        }
                    }
                    const TevStage& last = m_stages[stages - 1];
                    for (int ch = 0; ch < 3; ++ch)
                        source[ch] = std::clamp(values[last.colour.destination * 4 + ch], 0, 255);
                    source[3] = std::clamp(values[last.alpha.destination * 4 + 3], 0, 255);
                }

                if (!m_alphaAlways && !m_alphaPass[source[3]])
                    continue;
                if (depthTest && ((zMode >> 4) & 1))
                    efb.depth[at] = depth;

                uint32_t& pixel = efb.colour[at];
                int32_t destination[4] = { int32_t(pixel & 0xFF), int32_t((pixel >> 8) & 0xFF),
                    int32_t((pixel >> 16) & 0xFF), int32_t(pixel >> 24) };
                int32_t out[4];
                if (sourceAlphaBlend)
                {
                    for (int ch = 0; ch < 4; ++ch)
                        out[ch] = Clamp8((source[ch] * source[3] + destination[ch] * (255 - source[3])) / 255);
                }
                else if (blend & 1)
                {
                    const uint32_t dstFactor = (blend >> 5) & 7, srcFactor = (blend >> 8) & 7;
                    for (int ch = 0; ch < 4; ch++)
                    {
                        const int32_t s = source[ch] * BlendFactor(srcFactor, true, source, destination, ch),
                                      d = destination[ch] * BlendFactor(dstFactor, false, source, destination, ch);
                        out[ch] = Clamp8(((blend >> 11) & 1) ? (d - s) / 255 : (s + d) / 255);
                    }
                }
                else
                    for (int ch = 0; ch < 4; ch++)
                    {
                        const uint32_t op = (blend >> 12) & 15;
                        const int32_t s = source[ch], d = destination[ch];
                        out[ch] = (blend & 2) == 0 ? s
                                                   : (((op & 1) != 0 ? s & d : 0) | ((op & 2) != 0 ? s & ~d : 0) |
                                                         ((op & 4) != 0 ? ~s & d : 0) | ((op & 8) != 0 ? ~s & ~d : 0)) &
                                                         255;
                    }
                const bool colourUpdate = (blend >> 3) & 1, alphaUpdate = (blend >> 4) & 1;
                if (colourUpdate)
                    for (int ch = 0; ch < 3; ch++)
                        destination[ch] = out[ch];
                if (alphaUpdate)
                    destination[3] = out[3];
                pixel = uint32_t(destination[0]) | uint32_t(destination[1]) << 8 | uint32_t(destination[2]) << 16 |
                        uint32_t(destination[3]) << 24;
                counts.pixels++;
            }
    }

    void Rasterizer::Bp(uint8_t index, uint32_t value)
    {
        // The TEV's colour registers and konst colours share BP 0xE0-0xE7 [GXSetTevColor, GXSetTevKColor]: bit 23 says
        // which; the low word holds R and A, the high one B and G, 11 bits each (signed for the colour registers).
        if (index < 0xE0 || index > 0xE7)
            return;
        const uint32_t reg = (index - 0xE0) / 2;
        const bool high = (index & 1) != 0, isKonst = ((value >> 23) & 1) != 0;
        auto field = [&](uint32_t shift) {
            const int32_t raw = int32_t((value >> shift) & 0x7FF);
            return isKonst ? raw & 0xFF : (raw >= 1024 ? raw - 2048 : raw);
        };
        int32_t (&target)[4][4] = isKonst ? konstRegisters : tevRegisters;
        if (!high)
        {
            target[reg][0] = field(0);
            target[reg][3] = field(12);
        }
        else
        {
            target[reg][2] = field(0);
            target[reg][1] = field(12);
        }
    }

    std::span<const Rasterizer::PreparedTriangle> Rasterizer::Prepare(
        const CommandProcessor& gp, const uint8_t* base, const DrawCall& draw)
    {
        draws++;
        m_triangles.clear();
        const uint32_t count = TriangleListSize(draw.primitive, draw.count);
        if (count == 0)
            return {};
        vertices.resize(draw.count);
        if (!DecodeVertices(gp, base, draw, vertices.data()))
            return {};
        screen.resize(draw.count);
        for (uint32_t i = 0; i < draw.count; i++)
            screen[i] = ToClip(gp, vertices[i]);
        indices.resize(count);
        TriangleList(draw.primitive, draw.count, 0, indices.data());
        for (uint32_t i = 0; i + 2 < count; i += 3)
            Triangle(gp, screen[indices[i]], screen[indices[i + 1]], screen[indices[i + 2]]);
        return m_triangles;
    }

    void Rasterizer::Draw(const CommandProcessor& gp, const uint8_t* base, const DrawCall& draw, Efb& efb)
    {
        if (Prepare(gp, base, draw).empty())
            return;

        const uint32_t alphaTest = gp.Bp(0xF3);
        if (alphaTest != m_alphaTest)
        {
            m_alphaTest = alphaTest;
            m_alphaAlways = true;
            for (int32_t alpha = 0; alpha < 256; ++alpha)
            {
                const bool first = Compare((alphaTest >> 16) & 7, alpha, int32_t(alphaTest & 0xFF));
                const bool second = Compare((alphaTest >> 19) & 7, alpha, int32_t((alphaTest >> 8) & 0xFF));
                const uint32_t logic = (alphaTest >> 22) & 3;
                const bool pass = logic == 0   ? first && second
                                  : logic == 1 ? first || second
                                  : logic == 2 ? first != second
                                               : first == second;
                m_alphaPass[alpha] = pass;
                m_alphaAlways &= pass;
            }
        }

        m_stageCount = ((gp.Bp(0x00) >> 10) & 0xF) + 1;
        auto prepare = [&](uint32_t env, uint32_t alphaEnv, bool alpha, TevPart& part) {
            const uint32_t shift = alpha ? 4 : 0, width = alpha ? 3 : 4, mask = (1u << width) - 1;
            uint32_t inputs[4];
            for (uint32_t i = 0; i < 4; ++i)
                inputs[i] = (env >> (shift + (3 - i) * width)) & mask;
            for (uint32_t ch = 0; ch < 4; ++ch)
            {
                const uint8_t colourSources[] = { uint8_t(ch), 3, uint8_t(4 + ch), 7, uint8_t(8 + ch), 11,
                    uint8_t(12 + ch), 15, uint8_t(TextureInput + ch), TextureInput + 3, uint8_t(RasterInput + ch),
                    RasterInput + 3, OneInput, HalfInput, uint8_t(KonstInput + ch), ZeroInput };
                constexpr uint8_t AlphaSources[] = { 3, 7, 11, 15, TextureInput + 3, RasterInput + 3, KonstInput + 3,
                    ZeroInput };
                for (uint32_t i = 0; i < 4; ++i)
                {
                    uint8_t input = alpha ? AlphaSources[inputs[i]] : colourSources[inputs[i]];
                    // Swaps belong to stage inputs, so sample reuse and every prepared fast path see the same channels.
                    if (input >= TextureInput && input < RasterInput + 4)
                    {
                        const bool raster = input >= RasterInput;
                        const uint32_t table = raster ? alphaEnv & 3 : (alphaEnv >> 2) & 3;
                        const uint32_t component = (input - TextureInput) % 4;
                        const uint32_t swap = gp.Bp(uint8_t(0xF6 + 2 * table + component / 2));
                        input = uint8_t((raster ? RasterInput : TextureInput) + ((swap >> ((component & 1) * 2)) & 3));
                    }
                    part.source[ch][i] = input;
                }
            }
            const uint32_t bias = (env >> 16) & 3;
            part.bias = bias == 1 ? 128 : bias == 2 ? -128 : 0;
            part.subtract = ((env >> 18) & 1) != 0;
            part.minimum = (env & (1 << 19)) ? 0 : -1024;
            part.maximum = (env & (1 << 19)) ? 255 : 1023;
            part.scale = uint8_t((env >> 20) & 3);
            part.destination = uint8_t((env >> 22) & 3);
            part.operation = TevPart::Operation::General;
            const uint32_t zero = alpha ? 7 : 15;
            if (bias == 3)
                part.operation = TevPart::Operation::Compare;
            else if (bias == 0 && part.scale == 0 && inputs[0] == zero && inputs[1] == zero)
                part.operation = TevPart::Operation::Pass;
            else if (bias == 0 && part.scale == 0 && !part.subtract && inputs[0] == zero && inputs[3] == zero)
                part.operation = TevPart::Operation::Multiply;
        };
        for (uint32_t s = 0; s < m_stageCount; ++s)
        {
            TevStage& stage = m_stages[s];
            const uint32_t order = gp.Bp(uint8_t(0x28 + s / 2)) >> ((s & 1) * 12);
            stage.coordinate = (order >> 3) & 7;
            stage.channel = (order >> 7) & 7;
            stage.texture = nullptr;
            stage.sample = s;
            if ((order >> 6) & 1)
            {
                const Texture& texture = Map(gp, base, order & 7);
                stage.texture = texture.valid ? &texture : nullptr;
                for (uint32_t previous = 0; previous < s; ++previous)
                    if (m_stages[previous].texture == stage.texture &&
                        m_stages[previous].coordinate == stage.coordinate)
                    {
                        stage.sample = m_stages[previous].sample;
                        break;
                    }
            }
            const uint32_t ksel = gp.Bp(uint8_t(0xF6 + s / 2)) >> ((s & 1) * 10);
            for (int ch = 0; ch < 3; ++ch)
                stage.konst[ch] = KonstValue(konstRegisters, (ksel >> 4) & 0x1F, ch, false);
            stage.konst[3] = KonstValue(konstRegisters, (ksel >> 9) & 0x1F, 3, true);
            const uint32_t alphaEnv = gp.Bp(uint8_t(0xC1 + 2 * s));
            prepare(gp.Bp(uint8_t(0xC0 + 2 * s)), alphaEnv, false, stage.colour);
            prepare(alphaEnv, alphaEnv, true, stage.alpha);
            stage.multiply = stage.colour.operation == TevPart::Operation::Multiply &&
                             stage.alpha.operation == TevPart::Operation::Multiply;
        }

        // Raster resets make earlier modulations dead; every surviving multiply retains its own byte truncation.
        m_colourModulations = m_alphaModulations = 0;
        const TevStage& firstStage = m_stages[0];
        if (m_stageCount <= 3 && firstStage.texture && firstStage.channel < 2)
        {
            bool modulate = true;
            for (uint32_t s = 0; s < m_stageCount; ++s)
            {
                const TevStage& stage = m_stages[s];
                const bool colourPrevious = stage.colour.source[0][1] == 0;
                const bool alphaPrevious = stage.alpha.source[3][1] == 3;
                modulate &= stage.multiply && stage.colour.destination == 0 && stage.alpha.destination == 0 &&
                            stage.texture == firstStage.texture && stage.coordinate == firstStage.coordinate &&
                            stage.channel == firstStage.channel && (s != 0 || (!colourPrevious && !alphaPrevious));
                for (uint32_t ch = 0; ch < 3; ++ch)
                    modulate &= stage.colour.source[ch][1] == (colourPrevious ? ch : RasterInput + ch) &&
                                stage.colour.source[ch][2] == TextureInput + ch;
                modulate &= stage.alpha.source[3][1] == (alphaPrevious ? 3 : RasterInput + 3) &&
                            stage.alpha.source[3][2] == TextureInput + 3;
                m_colourModulations = colourPrevious ? uint8_t(m_colourModulations + 1) : 1;
                m_alphaModulations = alphaPrevious ? uint8_t(m_alphaModulations + 1) : 1;
            }
            if (!modulate)
                m_colourModulations = m_alphaModulations = 0;
        }

        uint64_t pixels = 0;
        int32_t firstY = int32_t(EfbHeight), lastY = 0;
        for (const auto& triangle : m_triangles)
        {
            pixels += uint64_t(triangle.x1 - triangle.x0 + 1) * uint64_t(triangle.y1 - triangle.y0 + 1);
            firstY = std::min(firstY, triangle.y0);
            lastY = std::max(lastY, triangle.y1 + 1);
        }
        if (m_workers && pixels >= ParallelPixels && lastY - firstY >= int32_t(m_workers->m_count))
            m_workers->Run(gp, efb, firstY, lastY);
        else
            RasterBand(gp, efb, firstY, lastY, stats);
    }
}
