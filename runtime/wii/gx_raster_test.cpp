#include "wii/gx_raster.h"
#include "wii/memory_map.h"
#include "platform/platform.h"
#include <algorithm>
#include <chrono>
#include <thread>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace
{
    int checks = 0, failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    using namespace wii::gx;
    using Colour = std::array<uint8_t, 4>;
    uint8_t* g_base = nullptr;
    constexpr uint32_t ClearDepth = 0xFFFFFF;
    constexpr Colour Background{ 3, 5, 7, 11 }, Flat{ 32, 64, 96, 128 };
    constexpr uint32_t UpdateColourAlpha = 1 << 3 | 1 << 4;
    constexpr uint32_t AlphaAlways = 7 << 16 | 7 << 19;

    constexpr uint32_t Packed(Colour colour)
    {
        return uint32_t(colour[0]) | uint32_t(colour[1]) << 8 | uint32_t(colour[2]) << 16 | uint32_t(colour[3]) << 24;
    }

    struct Stream
    {
        std::vector<uint8_t> bytes;
        void Word(uint32_t value, uint32_t size)
        {
            for (uint32_t i = size; i > 0; --i)
                bytes.push_back(uint8_t(value >> (8 * (i - 1))));
        }
        void Float(float value) { Word(std::bit_cast<uint32_t>(value), 4); }
        void Feed(CommandProcessor& gp) const { gp.Feed(g_base, bytes.data(), bytes.size()); }
    };

    void Cp(CommandProcessor& gp, uint8_t index, uint32_t value)
    {
        Stream command;
        command.Word(LoadCp, 1);
        command.Word(index, 1);
        command.Word(value, 4);
        command.Feed(gp);
    }

    void Bp(CommandProcessor& gp, uint8_t index, uint32_t value)
    {
        Stream command;
        command.Word(LoadBp, 1);
        command.Word(uint32_t(index) << 24 | value, 4);
        command.Feed(gp);
    }

    void Xf(CommandProcessor& gp, uint16_t address, std::initializer_list<uint32_t> words)
    {
        Stream command;
        command.Word(LoadXf, 1);
        command.Word(uint32_t(words.size() - 1), 2);
        command.Word(address, 2);
        for (uint32_t word : words)
            command.Word(word, 4);
        command.Feed(gp);
    }

    void XfFloats(CommandProcessor& gp, uint16_t address, std::initializer_list<float> values)
    {
        Stream command;
        command.Word(LoadXf, 1);
        command.Word(uint32_t(values.size() - 1), 2);
        command.Word(address, 2);
        for (float value : values)
            command.Float(value);
        command.Feed(gp);
    }

    void Identity(CommandProcessor& gp) { XfFloats(gp, 0, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 }); }

    Vertex At(float x, float y, Colour colour = Flat, float z = -1)
    {
        Vertex vertex{};
        vertex.position[0] = x;
        vertex.position[1] = y;
        vertex.position[2] = z;
        for (uint32_t i = 0; i < 4; ++i)
            vertex.colour[0][i] = colour[i];
        return vertex;
    }

    constexpr uint32_t Rgba(Colour colour)
    {
        return uint32_t(colour[0]) << 24 | uint32_t(colour[1]) << 16 | uint32_t(colour[2]) << 8 | colour[3];
    }

    constexpr uint32_t Channel(uint32_t lights, uint32_t diffuse = 2, bool vertexMaterial = false)
    {
        return uint32_t(vertexMaterial) | 2 | (lights & 15) << 2 | (lights & 240) << 7 | diffuse << 7;
    }

    void Light(CommandProcessor& gp, uint32_t index, Colour colour = { 255, 255, 255, 255 },
        std::array<float, 3> position = { 0, 0, 1048576 }, std::array<float, 3> direction = { 0, 0, 1 })
    {
        const uint16_t address = uint16_t(0x600 + 0x10 * index);
        Xf(gp, address + 3, { Rgba(colour) });
        XfFloats(gp, address + 4, { 1, 0, 0, 1, 0, 0 });
        XfFloats(gp, address + 10, { position[0], position[1], position[2], direction[0], direction[1], direction[2] });
    }

    void LightingState(CommandProcessor& gp)
    {
        Identity(gp);
        XfFloats(gp, 0x400, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
        Xf(gp, 0x1009, { 1, 0, 0, 0xFFFFFFFF, 0xFFFFFFFF, Channel(1), 0, 1, 0 });
        Light(gp, 0);
    }

    void ExpectColour(const Rasterizer::Screen& vertex, std::array<float, 4> expected, uint32_t channel = 0)
    {
        for (uint32_t c = 0; c < 4; ++c)
            EXPECT(std::abs(vertex.colour[channel][c] - expected[c]) < 0.001f);
    }

    void DiffuseLighting()
    {
        CommandProcessor gp;
        LightingState(gp);
        Vertex vertex = At(0, 0);
        vertex.normal[2] = 1;
        ExpectColour(Transform(gp, vertex), { 255, 255, 255, 128 });

        Xf(gp, 0x100A, { Rgba({ 64, 96, 128, 160 }) });
        vertex.normal[2] = 0;
        vertex.normal[0] = 1;
        ExpectColour(Transform(gp, vertex), { 64, 96, 128, 128 });

        Light(gp, 0, { 32, 64, 96, 255 });
        vertex.normal[0] = 0;
        vertex.normal[2] = -1;
        ExpectColour(Transform(gp, vertex), { 64, 96, 128, 128 });
        Xf(gp, 0x100E, { Channel(1, 1) });
        ExpectColour(Transform(gp, vertex), { 32, 32, 32, 128 });
        Light(gp, 0);
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });
        Xf(gp, 0x100E, { Channel(1, 0) });
        ExpectColour(Transform(gp, vertex), { 255, 255, 255, 128 });

        Xf(gp, 0x100A, { 0 });
        Xf(gp, 0x100E, { Channel(1) });
        vertex.normal[2] = 1;
        for (uint32_t i = 0; i < 8; ++i)
        {
            Light(gp, i, { 17, 35, 53, 71 });
            Xf(gp, 0x100E, { Channel(1u << i) });
            ExpectColour(Transform(gp, vertex), { 17, 35, 53, 128 });
        }
        Light(gp, 0, { 128, 64, 192, 255 });
        Light(gp, 7, { 192, 64, 128, 255 });
        Xf(gp, 0x100C, { Rgba({ 128, 255, 64, 255 }) });
        Xf(gp, 0x100E, { Channel(0x81) });
        ExpectColour(Transform(gp, vertex), { 128, 128, 64, 128 });
    }

    void LightingSources()
    {
        CommandProcessor gp;
        LightingState(gp);
        Vertex vertex = At(0, 0);
        vertex.normal[2] = 1;
        Xf(gp, 0x100C, { Rgba({ 11, 22, 33, 44 }) });
        ExpectColour(Transform(gp, vertex), { 11, 22, 33, 128 });
        Xf(gp, 0x100E, { Channel(1, 2, true) });
        ExpectColour(Transform(gp, vertex), { 32, 64, 96, 128 });
        Xf(gp, 0x100E, { Channel(0) | 1 << 6 });
        Xf(gp, 0x100C, { 0xFFFFFFFF });
        ExpectColour(Transform(gp, vertex), { 32, 64, 96, 128 });

        Xf(gp, 0x100A, { Rgba({ 128, 128, 128, 128 }) });
        Xf(gp, 0x100E, { Channel(0, 0, true) });
        ExpectColour(Transform(gp, vertex), { 4096.0f / 255, 8192.0f / 255, 12288.0f / 255, 128 });
        Xf(gp, 0x100E, { 0 });
        Xf(gp, 0x1010, { 0 });
        Xf(gp, 0x100C, { Rgba({ 11, 22, 33, 44 }) });
        ExpectColour(Transform(gp, vertex), { 11, 22, 33, 44 });
        Xf(gp, 0x100E, { 1 });
        Xf(gp, 0x1010, { 1 });
        ExpectColour(Transform(gp, vertex), { 32, 64, 96, 128 });

        Xf(gp, 0x100E, { Channel(0) });
        Xf(gp, 0x1009, { 0 });
        ExpectColour(Transform(gp, vertex), { 11, 22, 33, 128 });
        Xf(gp, 0x1009, { 1 });
        ExpectColour(Transform(gp, vertex), { 1408.0f / 255, 2816.0f / 255, 4224.0f / 255, 128 });
    }

    void SpotLighting()
    {
        CommandProcessor gp;
        LightingState(gp);
        Vertex vertex = At(0, 0, Flat, 0);
        vertex.normal[2] = 1;
        Light(gp, 0, { 255, 255, 255, 255 }, { 0, 0, 5 });
        Xf(gp, 0x100E, { Channel(1) | 1 << 9 | 1 << 10 });
        XfFloats(gp, 0x604, { -1, 2, 0, 1, 0, 0 });
        ExpectColour(Transform(gp, vertex), { 255, 255, 255, 128 });
        XfFloats(gp, 0x60D, { 1, 0, 0 });
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });
        XfFloats(gp, 0x60D, { 0.9165151f, 0, 0.4f });
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });

        Light(gp, 0, { 255, 255, 255, 255 }, { 0, 3, 4 });
        XfFloats(gp, 0x604, { -1, 2, 0, 1, 0.2f, 0.04f });
        ExpectColour(Transform(gp, vertex), { 40.8f, 40.8f, 40.8f, 128 });
        XfFloats(gp, 0x604, { 0, 0, 1, 1, 0, 0 });
        ExpectColour(Transform(gp, vertex), { 130.56f, 130.56f, 130.56f, 128 });
        XfFloats(gp, 0x607, { 0, 0, 0 });
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });
        Xf(gp, 0x100E, { Channel(1) });
        ExpectColour(Transform(gp, vertex), { 204, 204, 204, 128 });
    }

    void SpecularLighting()
    {
        CommandProcessor gp;
        LightingState(gp);
        Vertex vertex = At(0, 0);
        vertex.normal[2] = 1;
        Xf(gp, 0x100E, { Channel(1, 0) | 1 << 9 });
        XfFloats(gp, 0x604, { 0, 0, 1, 2, 1, -1 });
        ExpectColour(Transform(gp, vertex), { 127.5f, 127.5f, 127.5f, 128 });
        vertex.normal[0] = 0.6f;
        vertex.normal[2] = 0.8f;
        ExpectColour(Transform(gp, vertex), { 75.55556f, 75.55556f, 75.55556f, 128 });
        vertex.normal[0] = 1;
        vertex.normal[2] = 0;
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });
        vertex.normal[0] = 0;
        vertex.normal[2] = -1;
        XfFloats(gp, 0x60D, { 0, 0, -1 });
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });
    }

    void NormalLighting()
    {
        CommandProcessor gp;
        LightingState(gp);
        Vertex vertex = At(0, 0);
        vertex.normal[0] = 4;
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });
        vertex.positionMatrix = 3;
        XfFloats(gp, 12, { 1, 0, 0, 5, 0, 1, 0, 0, 0, 0, 1, 0 });
        XfFloats(gp, 0x409, { 0, 0, -2, 0, 2, 0, 2, 0, 0 });
        Light(gp, 0, { 255, 255, 255, 255 }, { 5, 0, 10 });
        ExpectColour(Transform(gp, vertex), { 255, 255, 255, 128 });
        vertex.normal[0] = 0;
        ExpectColour(Transform(gp, vertex), { 0, 0, 0, 128 });
    }

    void AlphaLighting()
    {
        CommandProcessor gp;
        LightingState(gp);
        Vertex vertex = At(0, 0);
        vertex.normal[2] = 1;
        vertex.colour[1][0] = 80;
        vertex.colour[1][1] = 96;
        vertex.colour[1][2] = 112;
        vertex.colour[1][3] = 128;
        Light(gp, 0, { 255, 255, 255, 64 });
        Light(gp, 7, { 16, 32, 48, 96 });
        Xf(gp, 0x100A, { Rgba({ 0, 0, 0, 32 }), Rgba({ 0, 0, 0, 64 }) });
        Xf(gp, 0x1010, { Channel(0x80) });
        ExpectColour(Transform(gp, vertex), { 255, 255, 255, 128 });
        Xf(gp, 0x1010, { Channel(0x80, 2, true) });
        ExpectColour(Transform(gp, vertex), { 255, 255, 255, 16384.0f / 255 });
        Xf(gp, 0x1010, { Channel(0, 0) | 1 << 6 });
        ExpectColour(Transform(gp, vertex), { 255, 255, 255, 128 });

        Xf(gp, 0x100F, { Channel(0x80, 2, true) });
        Xf(gp, 0x1011, { Channel(1) });
        ExpectColour(Transform(gp, vertex), { 80, 96, 112, 255 }, 1);
        Xf(gp, 0x1009, { 2 });
        ExpectColour(Transform(gp, vertex), { 1280.0f / 255, 3072.0f / 255, 5376.0f / 255, 128 }, 1);
    }

    void Transforms()
    {
        CommandProcessor gp;
        Identity(gp);
        // XF 0x101A-0x101F: half width, negative half height, depth range, biased x/y origin, far depth.
        // The viewport's 342 bias is removed after projection; z = far + clipZ / w * range.
        XfFloats(gp, 0x101A, { 80, -40, 4096, 442, 402, 8192 });
        XfFloats(gp, 0x1020, { 0.5f, 0.25f, 2, -0.5f, 0.5f, -0.25f });
        Xf(gp, 0x1026, { 1 });
        const auto ortho = Transform(gp, At(0.5f, 0.25f, Flat, -0.5f));
        EXPECT(ortho.x == 140);
        EXPECT(ortho.y == 60);
        EXPECT(ortho.z == 6144);
        EXPECT(ortho.inverseW == 1);

        // XF 0x1026 = 0 selects perspective: w = -viewZ; p1/p3 multiply viewZ instead of adding a translation.
        XfFloats(gp, 0x1020, { 2, 0.25f, 4, -0.5f, 1, 0.5f });
        Xf(gp, 0x1026, { 0 });
        const auto perspective = Transform(gp, At(0.5f, 0.25f, Flat, -2));
        EXPECT(perspective.x == 120);
        EXPECT(perspective.y == 20);
        EXPECT(perspective.z == 5120);
        EXPECT(perspective.inverseW == 0.5f);
        EXPECT(perspective.clip[0] == 0.5f);
        EXPECT(perspective.clip[1] == 2);
        EXPECT(perspective.clip[2] == -1.5f);
        EXPECT(perspective.clip[3] == 2);
        EXPECT(gp.Counters().unknown == 0);
    }

    void Scissor(CommandProcessor& gp, uint32_t left, uint32_t top, uint32_t right, uint32_t bottom)
    {
        // BP 0x20/0x21 have y in bits 0-10 and x in 12-22, biased by 342; the maximum is inclusive.
        Bp(gp, 0x20, (top + 342) | (left + 342) << 12);
        Bp(gp, 0x21, (bottom + 342) | (right + 342) << 12);
    }

    struct Harness
    {
        CommandProcessor gp;
        Rasterizer rasterizer{ 1 }, parallel{ 4 };
        std::unique_ptr<Efb> efb = std::make_unique<Efb>(), parallelEfb = std::make_unique<Efb>();

        Harness()
        {
            gp.onBp = [this](uint8_t index, uint32_t value) {
                rasterizer.Bp(index, value);
                parallel.Bp(index, value);
            };
            gp.onDraw = [this](const DrawCall& draw) {
                rasterizer.Draw(gp, g_base, draw, *efb);
                parallel.Draw(gp, g_base, draw, *parallelEfb);
                EXPECT(memcmp(efb->colour, parallelEfb->colour, sizeof(efb->colour)) == 0);
                EXPECT(memcmp(efb->depth, parallelEfb->depth, sizeof(efb->depth)) == 0);
                const RasterStats &serial = rasterizer.stats, &threaded = parallel.stats;
                EXPECT(serial.triangles == threaded.triangles);
                EXPECT(serial.culled == threaded.culled);
                EXPECT(serial.pixels == threaded.pixels);
                EXPECT(serial.textured == threaded.textured);
                EXPECT(serial.badTextures == threaded.badTextures);
            };
            Identity(gp);
            Xf(gp, 0x1009, { 1 });
            XfFloats(gp, 0x101A, { 16, -16, 4096, 358, 358, 8192 });
            XfFloats(gp, 0x1020, { 1.0f / 16, -1, -1.0f / 16, 1, 1, 0 });
            Xf(gp, 0x1026, { 1 });
            // XF colour/alpha channel 0 bit 0 selects vertex material, with lighting disabled.
            Xf(gp, 0x100E, { 1, 0, 1, 0 });
            Cp(gp, 0x50, 1 << 9 | 1 << 13);
            Cp(gp, 0x60, 0);
            // VAT A: XYZ f32 and RGBA8888 direct; no normals or texture coordinates.
            Cp(gp, 0x70, 1 | 4 << 1 | 1 << 13 | 5 << 14);
            Bp(gp, 0x00, 0);
            Bp(gp, 0x28, 0);
            // TEV stage 0: D = RASC/RASA, A = B = C = zero, add, clamp, destination PREV.
            Bp(gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 10 | 1 << 19);
            Bp(gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 5 << 4 | 1 << 19);
            Scissor(gp, 0, 0, EfbWidth - 1, EfbHeight - 1);
            Bp(gp, 0x40, 0);
            Bp(gp, 0x41, UpdateColourAlpha);
            Bp(gp, 0xF3, AlphaAlways);
            Bp(gp, 0xF6, 4);
            Bp(gp, 0xF7, 14);
            Clear();
        }

        void Clear(Colour colour = Background, uint32_t depth = ClearDepth)
        {
            efb->Clear(Packed(colour), depth, 0, 0, EfbWidth, EfbHeight);
            parallelEfb->Clear(Packed(colour), depth, 0, 0, EfbWidth, EfbHeight);
            rasterizer.stats = {};
            parallel.stats = {};
            gp.ResetCounters();
        }

        void Draw(Primitive primitive, std::initializer_list<Vertex> vertices)
        {
            Draw(primitive, std::span<const Vertex>(vertices));
        }

        void Draw(Primitive primitive, std::span<const Vertex> vertices)
        {
            Stream command;
            command.Word(wii::gx::Draw | uint32_t(primitive) << 3, 1);
            command.Word(uint32_t(vertices.size()), 2);
            for (const Vertex& vertex : vertices)
            {
                if ((gp.Cp(0x50) & 1) != 0)
                    command.Word(vertex.positionMatrix, 1);
                for (float component : vertex.position)
                    command.Float(component);
                if (((gp.Cp(0x50) >> 11) & 3) == 1)
                    for (float component : vertex.normal)
                        command.Float(component);
                for (uint8_t component : vertex.colour[0])
                    command.Word(component, 1);
            }
            constexpr uint32_t Address = wii::Mem1Cached + 0x10000;
            EXPECT(gp.VertexSize(0) ==
                   16 + ((gp.Cp(0x50) & 1) != 0 ? 1u : 0u) + (((gp.Cp(0x50) >> 11) & 3) == 1 ? 12u : 0u));
            EXPECT(wii::InMemory(Address, uint32_t(command.bytes.size())));
            memcpy(g_base + Address, command.bytes.data(), command.bytes.size());
            const uint32_t draws = gp.Counters().draws;
            gp.Feed(g_base, g_base + Address, command.bytes.size());
            EXPECT(gp.Counters().draws == draws + 1);
        }

        void Triangle(Colour colour = Flat, float z = -1, bool reverse = false)
        {
            const Vertex a = At(8, 8, colour, z), b = At(24, 8, colour, z), c = At(8, 24, colour, z);
            if (reverse)
                Draw(Primitive::Triangles, { a, c, b });
            else
                Draw(Primitive::Triangles, { a, b, c });
        }

        void Quad(Colour colour = Flat, bool reverse = false, Primitive primitive = Primitive::Quads, float offset = 0)
        {
            const Vertex a = At(8 + offset, 8 + offset, colour), b = At(24 + offset, 8 + offset, colour),
                         c = At(24 + offset, 24 + offset, colour), d = At(8 + offset, 24 + offset, colour);
            if (reverse)
                Draw(primitive, { a, d, c, b });
            else
                Draw(primitive, { a, b, c, d });
        }
    };

    struct Pixel
    {
        uint32_t colour, depth;
    };

    template <typename Expected>
    void CheckEfb(const Harness& test, Expected expected)
    {
        uint32_t mismatches = 0;
        for (uint32_t y = 0; y < EfbHeight; ++y)
            for (uint32_t x = 0; x < EfbWidth; ++x)
            {
                const Pixel want = expected(x, y);
                const size_t at = size_t(y) * EfbWidth + x;
                if (test.efb->colour[at] != want.colour || test.efb->depth[at] != want.depth)
                {
                    if (mismatches == 0)
                        fprintf(stderr, "pixel (%u,%u): colour %08X expected %08X, depth %06X expected %06X\n", x, y,
                            test.efb->colour[at], want.colour, test.efb->depth[at], want.depth);
                    ++mismatches;
                }
            }
        EXPECT(mismatches == 0);
    }

    bool InTriangle(uint32_t x, uint32_t y)
    {
        // Pixel centres are (x + 0.5, y + 0.5); top/left edges belong to the triangle, bottom/right edges do not.
        // For (8,8), (24,8), (8,24), x + y = 31 lies exactly on the excluded diagonal: 15 + ... + 1 = 120 pixels.
        return x >= 8 && y >= 8 && x + y < 31;
    }

    void CheckTriangle(
        const Harness& test, Colour colour, uint32_t depth = ClearDepth, uint32_t outsideDepth = ClearDepth)
    {
        CheckEfb(test, [=](uint32_t x, uint32_t y) {
            return InTriangle(x, y) ? Pixel{ Packed(colour), depth } : Pixel{ Packed(Background), outsideDepth };
        });
    }

    void CheckStats(const Harness& test, uint32_t triangles, uint32_t culled, uint32_t pixels)
    {
        const auto& stats = test.rasterizer.stats;
        EXPECT(stats.triangles == triangles);
        EXPECT(stats.culled == culled);
        EXPECT(stats.pixels == pixels);
        EXPECT(stats.textured == 0);
        EXPECT(stats.badTextures == 0);
        EXPECT(test.gp.Counters().unknown == 0);
        EXPECT(test.gp.Counters().badLists == 0);
    }

    void LightingTriangles()
    {
        Harness test;
        LightingState(test.gp);
        Light(test.gp, 0, { 255, 255, 255, 255 }, { 0, 0, 1.0e18f });
        Xf(test.gp, 0x100E, { Channel(1, 2, true) });
        Cp(test.gp, 0x70, 1 | 4 << 1 | 4 << 10 | 1 << 13 | 5 << 14);
        auto triangle = [&](std::array<float, 3> normal, uint8_t matrix, Colour expected) {
            test.Clear();
            std::array<Vertex, 3> vertices{ At(8, 8), At(24, 8), At(8, 24) };
            for (auto& vertex : vertices)
            {
                vertex.positionMatrix = matrix;
                for (uint32_t i = 0; i < 3; ++i)
                    vertex.normal[i] = normal[i];
            }
            test.Draw(Primitive::Triangles, vertices);
            CheckTriangle(test, expected);
            CheckStats(test, 1, 0, 120);
        };
        Cp(test.gp, 0x50, 1 << 9 | 1 << 11 | 1 << 13);
        triangle({ 0, 0, 1 }, 0, Flat);
        Xf(test.gp, 0x100E, { Channel(1) });
        Xf(test.gp, 0x100A, { Rgba({ 17, 35, 53, 71 }) });
        triangle({ 1, 0, 0 }, 0, { 17, 35, 53, 128 });

        XfFloats(test.gp, 12, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 });
        XfFloats(test.gp, 0x409, { 0, 0, -2, 0, 2, 0, 2, 0, 0 });
        Cp(test.gp, 0x30, 3);
        triangle({ 4, 0, 0 }, 0, { 255, 255, 255, 128 });
        Cp(test.gp, 0x50, 1 | 1 << 9 | 1 << 11 | 1 << 13);
        triangle({ 4, 0, 0 }, 3, { 255, 255, 255, 128 });
        triangle({ 4, 0, 0 }, 0, { 17, 35, 53, 128 });

        Light(test.gp, 7, { 0, 0, 0, 96 });
        Xf(test.gp, 0x1010, { Channel(0x80) });
        triangle({ 4, 0, 0 }, 3, { 255, 255, 255, 167 });
    }

    void Coverage()
    {
        Harness test;
        for (bool reverse : { false, true })
        {
            test.Clear();
            test.Triangle(Flat, -1, reverse);
            CheckTriangle(test, Flat);
            CheckStats(test, 1, 0, 120);
        }

        // ONE + ONE makes every shared-edge overdraw visible without saturation; a 16 by 16 quad covers 256 pixels.
        constexpr Colour Source{ 16, 24, 32, 8 }, Destination{ 1, 2, 3, 4 }, Sum{ 17, 26, 35, 12 };
        Bp(test.gp, 0x41, UpdateColourAlpha | 1 | 1 << 8 | 1 << 5);
        for (Primitive primitive : { Primitive::Quads, Primitive::Quads2 })
            for (bool reverse : { false, true })
                // At half-pixel coordinates, horizontal/vertical edges also pass through pixel centres.
                for (float offset : { 0.0f, 0.5f })
                {
                    test.Clear(Destination);
                    test.Quad(Source, reverse, primitive, offset);
                    CheckEfb(test, [=](uint32_t x, uint32_t y) {
                        const bool inside = x >= 8 && x < 24 && y >= 8 && y < 24;
                        return Pixel{ Packed(inside ? Sum : Destination), ClearDepth };
                    });
                    CheckStats(test, 2, 0, 256);
                }
    }

    void Interpolation()
    {
        Harness test;
        test.Draw(Primitive::Triangles,
            { At(8, 8, { 255, 0, 0, 255 }), At(24, 8, { 0, 255, 0, 255 }), At(8, 24, { 0, 0, 255, 255 }) });
        EXPECT(test.efb->colour[8 * EfbWidth + 8] == Packed({ 239, 7, 7, 255 }));
        EXPECT(test.efb->colour[8 * EfbWidth + 22] == Packed({ 15, 231, 7, 255 }));
        EXPECT(test.efb->colour[22 * EfbWidth + 8] == Packed({ 15, 7, 231, 255 }));
        // At (13.5,13.5) the barycentric weights are 10/32, 11/32, 11/32, close to the centroid's thirds.
        const uint32_t centre = test.efb->colour[13 * EfbWidth + 13];
        EXPECT(centre == Packed({ 79, 87, 87, 255 }));
        for (uint32_t channel = 0; channel < 3; ++channel)
            EXPECT(std::abs(int((centre >> (8 * channel)) & 0xFF) - 85) <= 7);
        EXPECT(test.efb->colour[24 * EfbWidth + 24] == Packed(Background));
        CheckStats(test, 1, 0, 120);
    }

    void Culling()
    {
        Harness test;
        // BP GEN_MODE bits 14-15: 0 none, 1 back, 2 front, 3 both. Front is clockwise with screen y down.
        constexpr bool Visible[4][2] = { { true, true }, { true, false }, { false, true }, { false, false } };
        for (uint32_t mode = 0; mode < 4; ++mode)
            for (bool reverse : { false, true })
            {
                test.Clear();
                Bp(test.gp, 0x00, mode << 14);
                test.Triangle(Flat, -1, reverse);
                const bool visible = Visible[mode][reverse];
                CheckTriangle(test, visible ? Flat : Background);
                CheckStats(test, 1, visible ? 0 : 1, visible ? 120 : 0);
            }
    }

    void Scissoring()
    {
        Harness test;
        Scissor(test.gp, 10, 11, 13, 15);
        test.Quad();
        CheckEfb(test, [](uint32_t x, uint32_t y) {
            const bool inside = x >= 10 && x <= 13 && y >= 11 && y <= 15;
            return Pixel{ Packed(inside ? Flat : Background), ClearDepth };
        });
        CheckStats(test, 2, 0, 20);
        test.Clear();
        Scissor(test.gp, 40, 50, 43, 54);
        test.Triangle();
        CheckTriangle(test, Background);
        CheckStats(test, 1, 0, 0);
    }

    void Depth()
    {
        Harness test;
        constexpr Colour Near{ 192, 32, 16, 255 }, Far{ 16, 32, 192, 255 };
        // BP ZMODE: bit 0 compare enable, bits 1-3 function (1 LESS), bit 4 depth update.
        Bp(test.gp, 0x40, 1 | 1 << 1 | 1 << 4);
        test.Triangle(Near, -1);
        test.Triangle(Far, -0.5f);
        CheckTriangle(test, Near, 4096);
        CheckStats(test, 2, 0, 120);

        test.Clear();
        test.Triangle(Far, -0.5f);
        test.Triangle(Near, -1);
        CheckTriangle(test, Near, 4096);
        CheckStats(test, 2, 0, 240);

        test.Clear(Background, 6144);
        Bp(test.gp, 0x40, 1 | 1 << 1);
        test.Triangle(Near, -1);
        test.Triangle(Far, 0);
        CheckTriangle(test, Near, 6144, 6144);
        CheckStats(test, 2, 0, 120);

        test.Clear();
        Bp(test.gp, 0x40, 0);
        test.Triangle(Near, -1);
        test.Triangle(Far, -0.5f);
        CheckTriangle(test, Far);
        CheckStats(test, 2, 0, 240);
    }

    void NearClipping()
    {
        Harness test;
        // clipZ = -1 puts the near plane at viewZ = -1; the viewport maps the visible part to a trapezoid.
        XfFloats(test.gp, 0x1020, { 1, 0, 1, 0, 0, -1 });
        Xf(test.gp, 0x1026, { 0 });
        constexpr Colour Black{ 0, 0, 0, 0 };
        const Vertex a = At(-1, 0, Black, -2), b = At(1, 0, Black, -2), c = At(0, 1, Black, 1);
        for (uint32_t mode = 0; mode < 4; ++mode)
            for (bool reverse : { false, true })
            {
                test.Clear();
                Bp(test.gp, 0x00, mode << 14);
                test.Draw(Primitive::Triangles,
                    reverse ? std::initializer_list<Vertex>{ a, c, b } : std::initializer_list<Vertex>{ a, b, c });
                const bool visible = mode == 0 || (mode == 1 && reverse) || (mode == 2 && !reverse);
                CheckEfb(test, [=](uint32_t x, uint32_t y) {
                    const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                    const bool inside = visible && py >= 32.0f / 3 && py < 16 && px >= py / 2 && px < 32 - py / 2;
                    return Pixel{ Packed(inside ? Black : Background), ClearDepth };
                });
                CheckStats(test, 1, visible ? 0 : 1, visible ? 92 : 0);
            }

        Bp(test.gp, 0x00, 0);
        // A vertex on the eye plane must also be clipped before any divide.
        test.Clear();
        test.Draw(Primitive::Triangles, { a, b, At(0, 1, Black, 0) });
        CheckEfb(test, [=](uint32_t x, uint32_t y) {
            const bool inside = x >= 8 && x < 24 && y >= 8 && y < 16;
            return Pixel{ Packed(inside ? Black : Background), ClearDepth };
        });
        CheckStats(test, 1, 0, 128);

        test.Clear();
        test.Draw(Primitive::Triangles, { At(-1, 0, Black, 1), At(1, 0, Black, 1), c });
        CheckTriangle(test, Background);
        CheckStats(test, 1, 0, 0);

        // Positive w alone is insufficient: all three vertices are in front of the eye but outside the near plane.
        test.Clear();
        test.Draw(Primitive::Triangles,
            { At(-0.25f, 0, Black, -0.5f), At(0.25f, 0, Black, -0.5f), At(0, 0.25f, Black, -0.5f) });
        CheckTriangle(test, Background);
        CheckStats(test, 1, 0, 0);

        test.Clear();
        test.Draw(Primitive::Triangles,
            { At(-1, 0, { 255, 0, 0, 255 }, -2), At(1, 0, { 0, 255, 0, 255 }, -2), At(0, 1, { 0, 0, 255, 255 }, 1) });
        // The original triangle's weights at (16.5,12.5) are 37/106, 41/106, 28/106 in clip space.
        const uint32_t colour = test.efb->colour[12 * EfbWidth + 16];
        constexpr Colour Expected{ 89, 98, 67, 255 };
        for (uint32_t channel = 0; channel < 4; ++channel)
            EXPECT(std::abs(int((colour >> (8 * channel)) & 0xFF) - Expected[channel]) <= 1);
        CheckStats(test, 1, 0, 92);

        // Generate (s,t) from position (x,y) so the original triangle's weights also locate the texel.
        constexpr uint32_t TextureAddress = wii::Mem1Cached + 0x20000;
        for (uint32_t y = 0; y < 4; ++y)
            for (uint32_t x = 0; x < 8; ++x)
                g_base[TextureAddress + y * 8 + x] = uint8_t(16 + 24 * x + 3 * y);
        Cp(test.gp, 0x30, 60 << 6);
        Xf(test.gp, 0x103F, { 1 });
        Xf(test.gp, 0x1040, { 0 });
        Bp(test.gp, 0x80, 0);
        Bp(test.gp, 0x88, 7 | 3 << 10 | 1 << 20); // one 8 by 4 I8 tile
        Bp(test.gp, 0x94, (TextureAddress & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 1 << 6);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        test.Clear();
        test.Draw(Primitive::Triangles, { a, b, c });
        EXPECT(test.efb->colour[12 * EfbWidth + 16] == Packed({ 19, 19, 19, 19 }));
        EXPECT(test.efb->colour[12 * EfbWidth + 20] == Packed({ 67, 67, 67, 67 }));
        CheckStats(test, 1, 0, 92);

        Bp(test.gp, 0x28, 0);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 10 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 5 << 4 | 1 << 19);
        // A near plane through the eye leaves w = 0 inside; the positive-w guard must still clip it.
        XfFloats(test.gp, 0x1020, { 1, 0, 1, 0, 0, 0 });
        test.Clear();
        test.Draw(Primitive::Triangles, { a, b, At(0, 1, Black, 0) });
        CheckEfb(test, [=](uint32_t x, uint32_t y) {
            const bool inside = x >= 8 && x < 24 && y < 16;
            return Pixel{ Packed(inside ? Black : Background), ClearDepth };
        });
        CheckStats(test, 1, 0, 256);

        for (float w : { 1e-7f, 1e-6f })
        {
            test.Clear();
            test.Draw(
                Primitive::Triangles, { At(-w / 4, 0, Black, -w), At(w / 4, 0, Black, -w), At(0, w / 4, Black, -w) });
            CheckTriangle(test, Background);
            CheckStats(test, 1, 0, 0);
        }
    }

    void FarDepth()
    {
        Harness test;
        constexpr Colour Black{ 0, 0, 0, 0 };
        XfFloats(test.gp, 0x101A, { 16, -16, float(ClearDepth), 358, 358, float(ClearDepth) });
        // A non-power-of-two area exposes roundoff in barycentric sums at the maximum depth.
        const auto inside = [](uint32_t x, uint32_t y) { return x >= 8 && y >= 8 && x + y < 32; };
        // LEQUAL against a cleared depth buffer must accept every covered pixel, with updates disabled or enabled.
        for (bool update : { false, true })
        {
            test.Clear();
            Bp(test.gp, 0x40, 1 | 3 << 1 | uint32_t(update) << 4);
            test.Draw(Primitive::Triangles, { At(8, 8, Black, 0), At(25, 8, Black, 0), At(8, 25, Black, 0) });
            uint32_t badColours = 0, badDepths = 0;
            for (uint32_t y = 0; y < EfbHeight; ++y)
                for (uint32_t x = 0; x < EfbWidth; ++x)
                {
                    const size_t at = size_t(y) * EfbWidth + x;
                    if (test.efb->colour[at] != Packed(inside(x, y) ? Black : Background))
                        ++badColours;
                    const uint32_t depth = test.efb->depth[at];
                    if (depth > ClearDepth || ((!update || !inside(x, y)) && depth != ClearDepth))
                        ++badDepths;
                }
            EXPECT(badColours == 0);
            EXPECT(badDepths == 0);
            CheckStats(test, 1, 0, 136);
        }
    }

    void AlphaAndBlend()
    {
        Harness test;
        // BP ALPHACOMPARE: refs in 0-7/8-15, functions in 16-18/19-21, logic in 22-23 (0 AND).
        // GREATER 128 AND ALWAYS rejects alpha 128, including its depth write, but accepts alpha 129.
        Bp(test.gp, 0xF3, 128 | 4 << 16 | 7 << 19);
        Bp(test.gp, 0x40, 1 | 1 << 1 | 1 << 4);
        test.Triangle();
        CheckTriangle(test, Background);
        CheckStats(test, 1, 0, 0);
        constexpr Colour Accepted{ 32, 64, 96, 129 };
        test.Triangle(Accepted);
        CheckTriangle(test, Accepted, 4096);
        CheckStats(test, 2, 0, 120);

        // BP BLENDMODE: enable bit 0, destination factor bits 5-7, source bits 8-10; factors 4/5 are SRCALPHA/INVSRCALPHA.
        // (source * 128 + destination * 127) / 255, including alpha, truncates to (110,70,74,191).
        constexpr Colour Source{ 200, 100, 50, 128 }, Destination{ 20, 40, 100, 255 }, Mixed{ 110, 70, 74, 191 };
        test.Clear(Destination);
        Bp(test.gp, 0x40, 0);
        Bp(test.gp, 0xF3, AlphaAlways);
        Bp(test.gp, 0x41, UpdateColourAlpha | 1 | 4 << 8 | 5 << 5);
        test.Triangle(Source);
        CheckEfb(test, [=](uint32_t x, uint32_t y) {
            return Pixel{ Packed(InTriangle(x, y) ? Mixed : Destination), ClearDepth };
        });
        CheckStats(test, 1, 0, 120);
    }

    void LogicOperations()
    {
        Harness test;
        constexpr uint32_t S = 0x3CA59669, D = Packed(Background);
        constexpr uint32_t Results[] = { 0, S & D, S & ~D, S, ~S & D, D, S ^ D, S | D, ~(S | D), ~(S ^ D), ~D, S | ~D,
            ~S, ~S | D, ~(S & D), 0xFFFFFFFF };
        for (uint32_t op = 0; op < 16; ++op)
            for (uint32_t mask = 0; mask < 4; ++mask)
            {
                test.Clear();
                Bp(test.gp, 0x41, mask << 3 | 2 | op << 12);
                test.Triangle({ 0x69, 0x96, 0xA5, 0x3C });
                const uint32_t write = ((mask & 1) != 0 ? 0xFFFFFF : 0) | ((mask & 2) != 0 ? 0xFF000000u : 0);
                const uint32_t expected = (Results[op] & write) | (D & ~write);
                CheckEfb(
                    test, [=](uint32_t x, uint32_t y) { return Pixel{ InTriangle(x, y) ? expected : D, ClearDepth }; });
            }
        test.Clear();
        Bp(test.gp, 0x41, UpdateColourAlpha | 3 | 1 << 8);
        test.Triangle();
        CheckTriangle(test, Flat);
    }

    void TevComparisons()
    {
        Harness test;
        constexpr Colour Partial[] = { { 0, 0, 0, 0 }, { 255, 255, 255, 0 }, { 0, 0, 0, 0 }, { 0, 0, 0, 0 },
            { 255, 255, 255, 0 }, { 0, 0, 0, 0 }, { 0, 0, 255, 0 }, { 255, 0, 0, 0 } };
        for (uint32_t equal = 0; equal < 2; ++equal)
            for (uint32_t mode = 0; mode < 8; ++mode)
            {
                test.Clear();
                Bp(test.gp, 0xE0, 32 | 128 << 12);
                Bp(test.gp, 0xE1, 96 | 64 << 12);
                Bp(test.gp, 0xE2, 32 | (equal ? 128 : 129) << 12);
                Bp(test.gp, 0xE3, (equal ? 96 : 64) | (equal ? 64 : 80) << 12);
                Bp(test.gp, 0xC0,
                    0 << 12 | 2 << 8 | 12 << 4 | 15 | 3 << 16 | (mode & 1) << 18 | 1 << 19 | (mode >> 1) << 20);
                Bp(test.gp, 0xC1,
                    0 << 13 | 1 << 10 | 5 << 7 | 7 << 4 | 3 << 16 | (mode & 1) << 18 | 1 << 19 | (mode >> 1) << 20);
                test.Triangle();
                const Colour expected =
                    equal ? ((mode & 1) != 0 ? Colour{ 255, 255, 255, 128 } : Colour{}) : Partial[mode];
                CheckTriangle(test, expected);
            }
        // An unclamped compare result stays signed until a later stage consumes it as D.
        test.Clear();
        Bp(test.gp, 0x00, 1 << 10);
        Bp(test.gp, 0xE4, 2048 - 50 | 100 << 12);
        Bp(test.gp, 0xE5, 1000 | 250 << 12);
        Bp(test.gp, 0xC0, 12 << 12 | 15 << 8 | 12 << 4 | 4 | 3 << 16);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 5 << 4 | 1 << 19);
        Bp(test.gp, 0xC2, 15 << 12 | 15 << 8 | 15 << 4 | 0 | 2 << 16 | 1 << 19);
        Bp(test.gp, 0xC3, test.gp.Bp(0xC1));
        test.Triangle();
        CheckTriangle(test, { 77, 255, 255, 128 });
    }

    void SwapTables()
    {
        Harness test;
        constexpr uint32_t Address = wii::Mem1Cached + 0x20000;
        constexpr Colour Texel{ 40, 80, 120, 160 };
        constexpr uint32_t Swaps[4][4] = { { 0, 1, 2, 3 }, { 2, 3, 0, 1 }, { 3, 2, 1, 0 }, { 1, 0, 3, 2 } };
        for (uint32_t table = 0; table < 4; ++table)
        {
            Bp(test.gp, uint8_t(0xF6 + 2 * table), Swaps[table][0] | Swaps[table][1] << 2);
            Bp(test.gp, uint8_t(0xF7 + 2 * table), Swaps[table][2] | Swaps[table][3] << 2);
        }
        for (uint32_t pixel = 0; pixel < 16; ++pixel)
        {
            g_base[Address + pixel * 2] = Texel[3];
            g_base[Address + pixel * 2 + 1] = Texel[0];
            g_base[Address + 32 + pixel * 2] = Texel[1];
            g_base[Address + 33 + pixel * 2] = Texel[2];
        }
        Bp(test.gp, 0x88, 3 | 3 << 10 | 6 << 20);
        Bp(test.gp, 0x94, (Address & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 64 | 64 << 12);
        Bp(test.gp, 0x29, 64);
        for (uint32_t ras = 0; ras < 4; ++ras)
            for (uint32_t tex = 0; tex < 4; ++tex)
                for (uint32_t stages = 1; stages <= 3; ++stages)
                {
                    test.Clear();
                    Bp(test.gp, 0x00, (stages - 1) << 10);
                    for (uint32_t stage = 0; stage < stages; ++stage)
                    {
                        Bp(test.gp, uint8_t(0xC0 + 2 * stage),
                            15 << 12 | (stage == 0 ? 10 : 0) << 8 | 8 << 4 | 15 | 1 << 19);
                        Bp(test.gp, uint8_t(0xC1 + 2 * stage),
                            ras | tex << 2 | 7 << 13 | (stage == 0 ? 5 : 0) << 10 | 4 << 7 | 7 << 4 | 1 << 19);
                    }
                    test.Triangle();
                    Colour expected{};
                    for (uint32_t ch = 0; ch < 4; ++ch)
                    {
                        uint32_t value = Flat[Swaps[ras][ch]], factor = Texel[Swaps[tex][ch]];
                        for (uint32_t stage = 0; stage < stages; ++stage)
                            value = value * (factor + (factor >> 7)) / 256;
                        expected[ch] = uint8_t(value);
                    }
                    CheckTriangle(test, expected);
                }
        // A shared texture sample must retain its raw channels for stages with different swap selections.
        test.Clear();
        Bp(test.gp, 0x00, 1 << 10);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 9 | 1 << 19 | 1 << 22);
        Bp(test.gp, 0xC1, 1 << 2 | 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19 | 1 << 22);
        Bp(test.gp, 0xC2, 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
        Bp(test.gp, 0xC3, 3 << 2 | 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        test.Triangle();
        CheckTriangle(test, { 80, 40, 160, 120 });
    }

    void PaletteCaching()
    {
        Harness test;
        constexpr uint32_t Address = wii::Mem1Cached + 0x20000, PaletteAddress = wii::Mem1Cached + 0x30000;
        constexpr Colour Initial[] = { { 33, 33, 33, 132 }, { 132, 134, 8, 255 }, { 8, 8, 8, 255 } };
        constexpr Colour Reloaded[] = { { 224, 224, 224, 7 }, { 0, 255, 0, 255 }, { 119, 238, 0, 0 } };
        Bp(test.gp, 0x94, (Address & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x64, (PaletteAddress & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 64);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        auto draw = [&](Colour expected) {
            test.Clear();
            test.Triangle();
            CheckTriangle(test, expected);
            EXPECT(test.rasterizer.stats.badTextures == 0);
        };
        for (uint32_t format = 8; format <= 10; ++format)
        {
            const uint32_t index = format == 10 ? 17 : 1;
            std::fill_n(g_base + Address, 32, uint8_t(format == 8 ? 0x11 : format == 9 ? 1 : 0));
            if (format == 10)
                for (uint32_t i = 1; i < 32; i += 2)
                    g_base[Address + i] = uint8_t(index);
            Bp(test.gp, 0x88, 3 | 3 << 10 | format << 20);
            for (uint32_t paletteFormat = 0; paletteFormat < 3; ++paletteFormat)
            {
                g_base[PaletteAddress + 2 * index] = 0x84;
                g_base[PaletteAddress + 2 * index + 1] = 0x21;
                Bp(test.gp, 0x65, 2 << 10);
                Bp(test.gp, 0x98, paletteFormat << 10);
                draw(Initial[paletteFormat]);
                draw(Initial[paletteFormat]);
                g_base[PaletteAddress + 2 * index] = 0x07;
                g_base[PaletteAddress + 2 * index + 1] = 0xE0;
                draw(Initial[paletteFormat]);
                Bp(test.gp, 0x65, 2 << 10);
                draw(Reloaded[paletteFormat]);
                Bp(test.gp, 0x65, 2 << 10 | 4);
                Bp(test.gp, 0x98, paletteFormat << 10 | 4);
                draw(Reloaded[paletteFormat]);
                g_base[PaletteAddress + 2 * index] = 0x84;
                g_base[PaletteAddress + 2 * index + 1] = 0x21;
                Bp(test.gp, 0x65, 2 << 10 | 4);
                draw(Initial[paletteFormat]);
                Bp(test.gp, 0x98, paletteFormat << 10);
                draw(Reloaded[paletteFormat]);
            }
        }
        // A C14X2 palette bound to the final TMEM block contains only sixteen entries.
        Bp(test.gp, 0x98, 1023);
        Bp(test.gp, 0x65, 2 << 10 | 1023);
        draw({ 0, 0, 0, 0 });
    }

    void OverlappingBands()
    {
        Harness test;
        Bp(test.gp, 0x41, UpdateColourAlpha | 1 | 4 << 8 | 5 << 5);
        Bp(test.gp, 0x40, 1 | 3 << 1 | 1 << 4);
        std::vector<Vertex> vertices;
        constexpr uint32_t Triangles = 48;
        for (uint32_t i = 0; i < Triangles; ++i)
        {
            const float offset = float(i % 7);
            const float z = -0.25f - float(i) / 128;
            const Colour colour{ uint8_t(17 + 3 * i), uint8_t(220 - 2 * i), uint8_t(40 + i), uint8_t(65 + i) };
            vertices.push_back(At(12 + offset, 4, colour, z));
            vertices.push_back(At(620 - offset, 8 + offset, colour, z));
            vertices.push_back(At(320 + offset, 524, colour, z));
        }
        for (uint32_t pass = 0; pass < 3; ++pass)
        {
            test.Clear();
            if (pass == 1)
                Scissor(test.gp, 50, 73, 580, 451);
            else
                Scissor(test.gp, 0, 0, EfbWidth - 1, EfbHeight - 1);
            test.Draw(Primitive::Triangles, vertices);
            EXPECT(test.rasterizer.stats.triangles == Triangles);
            EXPECT(test.rasterizer.stats.culled == 0);
            EXPECT(test.rasterizer.stats.pixels > 1000000);
            for (uint32_t y : { 132u, 264u, 396u })
            {
                EXPECT(test.efb->colour[y * EfbWidth + 320] != Packed(Background));
                EXPECT(test.efb->depth[y * EfbWidth + 320] != ClearDepth);
            }
            test.Quad();
        }

        // Repeated draws must decode changed texels before any worker can sample them.
        constexpr uint32_t TextureAddress = wii::Mem1Cached + 0x20000;
        Cp(test.gp, 0x30, 60 << 6);
        Xf(test.gp, 0x103F, { 1 });
        Xf(test.gp, 0x1040, { 0 });
        Bp(test.gp, 0x80, 1 << 4);
        Bp(test.gp, 0x88, 7 | 3 << 10 | 1 << 20);
        Bp(test.gp, 0x94, (TextureAddress & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 1 << 6 | (1 << 6) << 12);
        Bp(test.gp, 0x00, 1 << 10);
        for (uint8_t stage : { 0u, 1u })
        {
            Bp(test.gp, uint8_t(0xC0 + 2 * stage), 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
            Bp(test.gp, uint8_t(0xC1 + 2 * stage), 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        }
        for (uint32_t pass = 0; pass < 3; ++pass)
        {
            for (uint32_t i = 0; i < 32; ++i)
                g_base[TextureAddress + i] = uint8_t(40 + 30 * pass + i);
            test.Clear();
            test.Draw(Primitive::Triangles, vertices);
            EXPECT(test.rasterizer.stats.badTextures == 0);
            EXPECT(test.rasterizer.stats.pixels > 1000000);
        }
        test.Clear();
        Bp(test.gp, 0x88, 7 | 3 << 10 | 15 << 20);
        test.Draw(Primitive::Triangles, vertices);
        EXPECT(test.rasterizer.stats.badTextures == 1);

        // A clipped fan must retain its triangle order across all bands too.
        test.Clear();
        Bp(test.gp, 0x00, 0);
        Bp(test.gp, 0x28, 0);
        XfFloats(test.gp, 0x101A, { 320, -264, 4096, 662, 606, 8192 });
        XfFloats(test.gp, 0x1020, { 1, 0, 1, 0, 0, -1 });
        Xf(test.gp, 0x1026, { 0 });
        test.Draw(Primitive::Triangles, { At(-2, -2, Flat, -2), At(2, -2, Flat, -2), At(0, 2, Flat, 1),
                                            At(-1, -1, Flat, -2), At(1, -1, Flat, -2), At(0, 1, Flat, 0) });
        EXPECT(test.rasterizer.stats.triangles == 2);
        EXPECT(test.rasterizer.stats.pixels > 4096);
    }

    void SamplingModes()
    {
        Harness test;
        constexpr uint32_t Address = wii::Mem1Cached + 0x20000;
        for (uint32_t y = 0; y < 4; ++y)
            for (uint32_t x = 0; x < 8; ++x)
                g_base[Address + y * 8 + x] = uint8_t(16 + 3 * x + 7 * y);
        Cp(test.gp, 0x30, 12 << 6);
        Xf(test.gp, 0x103F, { 1 });
        Xf(test.gp, 0x1040, { 0 });
        XfFloats(test.gp, 48, { 0, 0, 0, -0.3125f, 0, 0, 0, -0.375f, 0, 0, 0, 1 });
        Bp(test.gp, 0x94, (Address & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 1 << 6);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        constexpr uint32_t Widths[] = { 8, 7 }, Heights[] = { 4, 3 };
        constexpr uint32_t Columns[2][4] = { { 0, 5, 2, 0 }, { 0, 4, 2, 0 } };
        constexpr uint32_t Rows[2][4] = { { 0, 2, 1, 0 }, { 0, 1, 1, 0 } };
        for (uint32_t size = 0; size < 2; ++size)
        {
            Bp(test.gp, 0x88, (Widths[size] - 1) | (Heights[size] - 1) << 10 | 1 << 20);
            for (uint32_t s = 0; s < 4; ++s)
                for (uint32_t t = 0; t < 4; ++t)
                {
                    Bp(test.gp, 0x80, s | t << 2);
                    test.Clear();
                    test.Triangle();
                    const uint8_t value = uint8_t(16 + 3 * Columns[size][s] + 7 * Rows[size][t]);
                    CheckTriangle(test, { value, value, value, value });
                }
        }
    }

    void TextureCaching()
    {
        Harness test;
        constexpr uint32_t Address = wii::Mem1Cached + 0x20000;
        std::fill_n(g_base + Address, 128, uint8_t(64));
        Bp(test.gp, 0x88, 7 | 3 << 10 | 1 << 20);
        Bp(test.gp, 0x94, (Address & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 1 << 6);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        auto draw = [&](Colour colour) {
            test.Clear();
            test.Triangle();
            CheckTriangle(test, colour);
        };
        draw({ 64, 64, 64, 64 });
        draw({ 64, 64, 64, 64 });
        g_base[Address] = 176;
        draw({ 176, 176, 176, 176 });
        Bp(test.gp, 0x88, 7 | 3 << 10 | 2 << 20);
        draw({ 0, 0, 0, 187 });
        Bp(test.gp, 0x88, 15 | 3 << 10 | 1 << 20);
        draw({ 176, 176, 176, 176 });
        Bp(test.gp, 0x94, ((Address + 32) & 0x1FFFFFFF) >> 5);
        draw({ 64, 64, 64, 64 });
        Bp(test.gp, 0x88, 7 | 3 << 10 | 15 << 20);
        draw({ 255, 255, 255, 255 });
        EXPECT(test.rasterizer.stats.badTextures == 1);
        Bp(test.gp, 0x88, 7 | 3 << 10 | 1 << 20);
        draw({ 64, 64, 64, 64 });
        Bp(test.gp, 0x94, 0x1FFFFF);
        draw({ 255, 255, 255, 255 });
        EXPECT(test.rasterizer.stats.badTextures == 1);
        Bp(test.gp, 0x94, (Address & 0x1FFFFFFF) >> 5);
        draw({ 176, 176, 176, 176 });
    }

    void TevStates()
    {
        Harness test;
        for (uint32_t table = 0; table < 4; ++table)
        {
            Bp(test.gp, uint8_t(0xF6 + 2 * table), 4);
            Bp(test.gp, uint8_t(0xF7 + 2 * table), 14);
        }
        uint32_t random = 0x67B941A3;
        auto next = [&] {
            random = random * 1664525 + 1013904223;
            return random;
        };
        uint64_t hash = 14695981039346656037ull;
        for (uint32_t iteration = 0; iteration < 128; ++iteration)
        {
            test.Clear();
            const uint32_t stages = 1 + iteration % 16;
            Bp(test.gp, 0x00, (stages - 1) << 10);
            for (uint32_t r = 0; r < 8; ++r)
            {
                Bp(test.gp, uint8_t(0xE0 + r), next() & 0x7FFFFF);
                Bp(test.gp, uint8_t(0xE0 + r), (next() & 0x7FFFFF) | 1 << 23);
            }
            for (uint32_t stage = 0; stage < stages; ++stage)
            {
                if ((stage & 1) == 0)
                {
                    Bp(test.gp, uint8_t(0x28 + stage / 2), next() & 0xFFFFBF);
                    const uint32_t selection = next() & 0xFFFFF0;
                    Bp(test.gp, uint8_t(0xF6 + stage / 2), selection | ((stage / 2) % 2 == 0 ? 4 : 14));
                }
                uint32_t colour = next() & 0xFFFFFF, alpha = next() & 0xFFFFFF;
                if (iteration % 4 == 0)
                {
                    colour = (colour & 0xFF000F) | 0xFFF0;
                    alpha = (alpha & 0xFF007F) | 7 << 13 | 7 << 10 | 7 << 7;
                }
                // Preserve the arithmetic regression's bytes; comparison modes previously acted as D-only stages.
                if (((colour >> 16) & 3) == 3)
                    colour = (colour & ~(3u << 16 | 3u << 20 | 0xFFF0u)) | 0xFFF0;
                if (((alpha >> 16) & 3) == 3)
                    alpha = (alpha & ~(3u << 16 | 3u << 20 | 0xFF80u)) | 0xFF80;
                Bp(test.gp, uint8_t(0xC0 + 2 * stage), colour);
                Bp(test.gp, uint8_t(0xC1 + 2 * stage), alpha);
            }
            Bp(test.gp, 0x41, UpdateColourAlpha | (iteration % 2 ? (next() & 0xFE1) : 0));
            Bp(test.gp, 0x40, iteration % 3 ? 1 | 3 << 1 | 1 << 4 : 0);
            Bp(test.gp, 0xF3, iteration % 5 ? AlphaAlways : next() & 0xFFFFFF);
            test.Draw(
                Primitive::Triangles, { At(0.125f, 0.25f, { 13, 57, 193, 211 }), At(31.75f, 1.5f, { 239, 111, 73, 19 }),
                                          At(2.25f, 31.875f, { 87, 241, 29, 137 }) });
            for (uint32_t y = 0; y < 32; ++y)
                for (uint32_t x = 0; x < 32; ++x)
                    for (uint32_t value : { test.efb->colour[y * EfbWidth + x], test.efb->depth[y * EfbWidth + x] })
                    {
                        hash ^= value;
                        hash *= 1099511628211ull;
                    }
        }
        EXPECT(hash == 0x69dc9ac7c1359d94ull);
    }

    void ModulationChains()
    {
        Harness test;
        auto expected = std::make_unique<Efb>();
        constexpr uint32_t Address = wii::Mem1Cached + 0x20000;
        for (uint32_t i = 0; i < 32; ++i)
            g_base[Address + i] = uint8_t(i * 73);
        Cp(test.gp, 0x30, 60 << 6);
        Xf(test.gp, 0x103F, { 1 });
        Xf(test.gp, 0x1040, { 0 });
        Bp(test.gp, 0x88, 7 | 3 << 10 | 1 << 20);
        Bp(test.gp, 0x94, (Address & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 1 << 6 | (1 << 6) << 12);
        Bp(test.gp, 0x29, 1 << 6);
        Bp(test.gp, 0x40, 1 | 3 << 1 | 1 << 4);
        Bp(test.gp, 0x41, UpdateColourAlpha | 1 | 5 << 5 | 4 << 8);
        bool perspective = false;
        auto triangle = [&] {
            std::array<Vertex, 3> vertices{ At(0.125f, 0.25f, { 0, 127, 128, 255 }),
                At(127.75f, 2.125f, { 255, 128, 127, 0 }), At(3.25f, 127.875f, { 73, 149, 211, 193 }) };
            if (perspective)
                for (uint32_t i = 0; i < vertices.size(); ++i)
                {
                    const float w = 0.75f + float(i) * 0.5f;
                    vertices[i].position[0] *= w;
                    vertices[i].position[1] *= w;
                    vertices[i].position[2] = -w;
                }
            test.Draw(Primitive::Triangles, std::span<const Vertex>(vertices));
        };
        for (uint32_t settings = 0; settings < 4; ++settings)
        {
            perspective = settings >= 2;
            XfFloats(test.gp, 0x1020,
                { 1.0f / 16, perspective ? 1.0f : -1.0f, -1.0f / 16, perspective ? -1.0f : 1.0f,
                    perspective ? 0.0f : 1.0f, perspective ? -0.5f : 0.0f });
            Xf(test.gp, 0x1026, { perspective ? 0u : 1u });
            Bp(test.gp, 0x80, settings % 2 ? 1 | 2 << 2 | 1 << 4 : 1 | 1 << 2);
            for (uint32_t stages = 1; stages <= 3; ++stages)
                for (uint32_t inputs = 0; inputs < (1u << (2 * (stages - 1))); ++inputs)
                {
                    test.Clear();
                    Bp(test.gp, 0x00, (stages - 1) << 10);
                    for (uint32_t stage = 0; stage < stages; ++stage)
                    {
                        const uint32_t choice = stage == 0 ? 0 : inputs >> (2 * (stage - 1));
                        Bp(test.gp, uint8_t(0xC0 + 2 * stage),
                            15 << 12 | ((choice & 1) ? 0 : 10) << 8 | 8 << 4 | 15 | 1 << 19);
                        Bp(test.gp, uint8_t(0xC1 + 2 * stage),
                            7 << 13 | ((choice & 2) ? 0 : 5) << 10 | 4 << 7 | 7 << 4 | 1 << 19);
                    }
                    triangle();
                    *expected = *test.efb;
                    test.Clear();
                    Bp(test.gp, 0x00, stages << 10);
                    Bp(test.gp, uint8_t(0xC0 + 2 * stages), 15 << 12 | 15 << 8 | 15 << 4 | 1 << 19);
                    Bp(test.gp, uint8_t(0xC1 + 2 * stages), 7 << 13 | 7 << 10 | 7 << 7 | 1 << 19);
                    triangle();
                    EXPECT(memcmp(expected.get(), test.efb.get(), sizeof(Efb)) == 0);
                }
        }
    }

    int Benchmark(const char* referencePath, bool record, bool textureDraws)
    {
        constexpr uint32_t Frames = 3;
        const uint32_t triangles = textureDraws ? 24 : 2400, passes = textureDraws ? 256 : 4;
        const uint32_t textureSize = textureDraws ? 512 : 128;
        constexpr uint32_t TextureAddress = wii::Mem1Cached + 0x20000;
        for (uint32_t i = 0; i < textureSize * textureSize; ++i)
            g_base[TextureAddress + i] = uint8_t(32 + (i * 73 + i / 17) % 224);
        auto reference = std::make_unique<Efb>();
        FILE* file = referencePath ? fopen(referencePath, record ? "wb" : "rb") : nullptr;
        if (referencePath && !file)
        {
            perror("raster reference");
            return 1;
        }
        for (uint32_t stages : { 2u, 3u })
        {
            CommandProcessor gp;
            Identity(gp);
            XfFloats(gp, 0x400, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
            Xf(gp, 0x1009, { 1, 0x20202020, 0, 0xFFFFFFFF, 0, Channel(1, 2, true), 0, 1, 0 });
            Light(gp, 0, { 180, 200, 220, 255 });
            XfFloats(gp, 0x101A, { 320, -264, 8388607, 662, 606, 16777215 });
            XfFloats(gp, 0x1020, { 1, 0, 1, 0, 1, 0 });
            Xf(gp, 0x1026, { 0 });
            Xf(gp, 0x103F, { 1 });
            Xf(gp, 0x1040, { 0 });
            Cp(gp, 0x30, 60 << 6);
            Cp(gp, 0x50, 1 << 9 | 1 << 11 | 1 << 13);
            Cp(gp, 0x70, 1 | 4 << 1 | 4 << 10 | 1 << 13 | 5 << 14);
            Scissor(gp, 0, 0, EfbWidth - 1, EfbHeight - 1);
            Bp(gp, 0x00, (stages - 1) << 10);
            Bp(gp, 0x40, 1 | 3 << 1 | 1 << 4);
            Bp(gp, 0x41, UpdateColourAlpha | 1 | 5 << 5 | 4 << 8);
            Bp(gp, 0xF3, AlphaAlways);
            Bp(gp, 0xF6, 4);
            Bp(gp, 0xF7, 14);
            Bp(gp, 0x80, 1 | 1 << 2 | (stages == 3 ? 1 << 4 : 0));
            Bp(gp, 0x88, (textureSize - 1) | (textureSize - 1) << 10 | 1 << 20);
            Bp(gp, 0x94, (TextureAddress & 0x1FFFFFFF) >> 5);
            Bp(gp, 0x28, 1 << 6 | (1 << 6) << 12);
            Bp(gp, 0x29, 1 << 6);
            for (uint32_t stage = 0; stage < stages; ++stage)
            {
                const uint32_t input = stage == 0 ? 10 : 0;
                Bp(gp, uint8_t(0xC0 + 2 * stage), 15 << 12 | input << 8 | 8 << 4 | 15 | 1 << 19);
                Bp(gp, uint8_t(0xC1 + 2 * stage), 7 << 13 | 5 << 10 | 4 << 7 | 7 << 4 | 1 << 19);
            }
            Stream vertices;
            uint32_t random = 0x12345678;
            auto next = [&] {
                random = random * 1664525 + 1013904223;
                return random;
            };
            for (uint32_t i = 0; i < triangles; ++i)
            {
                const float x = float(next() % 2048) / 1024 - 1;
                const float y = float(next() % 2048) / 1024 - 1;
                const float size = textureDraws ? 0.0125f : i % 8 == 0 ? 0.65f : 0.02f + float(next() % 200) / 1024;
                const float z = -0.6f - float(next() % 1400) / 1024;
                for (uint32_t v = 0; v < 3; ++v)
                {
                    vertices.Float((x + (v == 1 ? size : 0)) * -z);
                    vertices.Float((y + (v == 2 ? size : 0)) * -z);
                    vertices.Float(z);
                    vertices.Float(0);
                    vertices.Float(0);
                    vertices.Float(1);
                    for (uint32_t c = 0; c < 4; ++c)
                        vertices.Word(64 + next() % 192, 1);
                }
            }
            const DrawCall draw{ Primitive::Triangles, 0, uint16_t(triangles * 3), vertices.bytes.data(), 28 };
            const uint32_t threads = std::clamp(std::thread::hardware_concurrency(), 2u, 8u);
            for (uint32_t count : { 1u, threads })
            {
                Rasterizer rasterizer(count);
                auto efb = std::make_unique<Efb>();
                auto frame = [&] {
                    efb->Clear(Packed(Background), ClearDepth, 0, 0, EfbWidth, EfbHeight);
                    rasterizer.stats = {};
                    for (uint32_t pass = 0; pass < passes; ++pass)
                        rasterizer.Draw(gp, g_base, draw, *efb);
                };
                frame();
                const auto start = std::chrono::steady_clock::now();
                for (uint32_t i = 0; i < Frames; ++i)
                    frame();
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() /
                    Frames;
                EXPECT(rasterizer.stats.triangles == triangles * passes);
                EXPECT(rasterizer.stats.pixels > (textureDraws ? 100u : 1000000u));
                EXPECT(rasterizer.stats.badTextures == 0);
                if (count == 1)
                {
                    *reference = *efb;
                    if (file)
                    {
                        if (record)
                            EXPECT(fwrite(efb.get(), sizeof(Efb), 1, file) == 1);
                        else
                        {
                            auto expected = std::make_unique<Efb>();
                            EXPECT(fread(expected.get(), sizeof(Efb), 1, file) == 1);
                            EXPECT(memcmp(expected.get(), efb.get(), sizeof(Efb)) == 0);
                        }
                    }
                }
                else
                    EXPECT(memcmp(reference.get(), efb.get(), sizeof(Efb)) == 0);
                printf("gx raster%s bench: %u stages, %u threads, %u triangles, %.3f ms/frame, %u pixels\n",
                    textureDraws ? " texture draws" : "", stages, count, triangles * passes, ms,
                    rasterizer.stats.pixels);
            }
        }
        if (file)
            EXPECT(fclose(file) == 0);
        return failures == 0 ? 0 : 1;
    }

    void Konst()
    {
        Harness test;
        // TEV D = KONST; KSEL0 colour bits 4-8 select K0-K3 as 12-15, alpha bits 9-13 select their A as 28-31.
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 14 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 6 << 4 | 1 << 19);
        constexpr Colour Colours[] = { { 17, 35, 53, 71 }, { 78, 92, 106, 120 }, { 139, 149, 159, 169 },
            { 200, 180, 160, 140 } };
        for (uint32_t reg = 0; reg < 4; ++reg)
        {
            test.Clear();
            const Colour colour = Colours[reg];
            const uint8_t low = uint8_t(0xE0 + 2 * reg), high = uint8_t(low + 1);
            // Bit 23 chooses the konst bank; low holds R/A and high B/G in fields 0-10 and 12-22.
            Bp(test.gp, low, 1 << 23 | uint32_t(colour[0]) | uint32_t(colour[3]) << 12);
            Bp(test.gp, high, 1 << 23 | uint32_t(colour[2]) | uint32_t(colour[1]) << 12);
            // Normal TEV writes at the same addresses must leave the konst bank intact: onBp retains both banks.
            Bp(test.gp, low, 0);
            Bp(test.gp, high, 0);
            Bp(test.gp, 0xF6, (12 + reg) << 4 | (28 + reg) << 9);
            test.Triangle();
            CheckTriangle(test, colour);
            CheckStats(test, 1, 0, 120);
        }
    }

    void TextureCopies()
    {
        Harness test;
        constexpr uint32_t TextureAddress = wii::Mem1Cached + 0x20000;
        test.gp.onCopy = [&](uint32_t bp52) {
            EXPECT((bp52 & copy::ToXfb) == 0);
            EXPECT(CopyToTexture(*test.efb, g_base, test.gp.BpRegisters()));
        };
        Cp(test.gp, 0x30, 60 << 6);
        Xf(test.gp, 0x103F, { 1 });
        Xf(test.gp, 0x1040, { 0 });
        Bp(test.gp, 0x88, 7 | 3 << 10 | 1 << 20);
        Bp(test.gp, 0x94, (TextureAddress & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 1 << 6);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        Bp(test.gp, 0x49, 100 | 100 << 10);
        Bp(test.gp, 0x4A, 7 | 3 << 10);
        Bp(test.gp, 0x4B, (TextureAddress & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x4D, 1);
        for (uint8_t value : { 53, 197 })
        {
            test.Clear();
            test.efb->Clear(Packed({ value, 17, 29, 255 }), ClearDepth, 100, 100, 8, 4);
            Bp(test.gp, 0x52, 1 << 3);
            test.efb->Clear(Packed(Background), ClearDepth, 100, 100, 8, 4);
            test.Triangle();
            CheckTriangle(test, { value, value, value, value });
            EXPECT(test.rasterizer.stats.badTextures == 0);
        }
        EXPECT(test.gp.Counters().unknown == 0);
    }

    void RgbaCopyBackground()
    {
        Harness test;
        constexpr uint32_t Address = wii::Mem1Cached + 0x20000;
        test.Draw(Primitive::Triangles, { At(4, 4), At(28, 4), At(4, 28) });
        std::array<uint32_t, 32 * 32> source;
        for (uint32_t y = 0; y < 32; ++y)
            std::copy_n(test.efb->colour + y * EfbWidth, 32, source.data() + y * 32);
        test.gp.onCopy = [&](uint32_t) {
            EXPECT(CopyToTexture(*test.efb, g_base, test.gp.BpRegisters()));
            EXPECT(CopyToTexture(*test.parallelEfb, g_base, test.gp.BpRegisters()));
        };
        Bp(test.gp, 0x49, 0);
        Bp(test.gp, 0x4A, 31 | 31 << 10);
        Bp(test.gp, 0x4B, (Address & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x4D, 16);
        Bp(test.gp, 0x4F, 0);
        Bp(test.gp, 0x50, 0);
        Bp(test.gp, 0x51, ClearDepth);
        Bp(test.gp, 0x52, 6 << 4 | copy::ClearAfter);
        const auto copied = SampledCopyOf(test.gp.BpRegisters());
        EXPECT(copied.width == 32 && copied.height == 32 && copied.format == 6 && copied.size == 4096);
        for (uint32_t y = 0; y < 32; ++y)
            for (uint32_t x = 0; x < 32; ++x)
            {
                const uint32_t tile = ((y / 4) * 8 + x / 4) * 64, pixel = ((y % 4) * 4 + x % 4) * 2;
                const uint8_t* bytes = g_base + Address + tile + pixel;
                const uint32_t colour = uint32_t(bytes[1]) | uint32_t(bytes[32]) << 8 | uint32_t(bytes[33]) << 16 |
                                        uint32_t(bytes[0]) << 24;
                EXPECT(colour == source[y * 32 + x]);
            }
        CheckEfb(test,
            [](uint32_t x, uint32_t y) { return Pixel{ x < 32 && y < 32 ? 0 : Packed(Background), ClearDepth }; });
        Cp(test.gp, 0x30, 12 << 6);
        Xf(test.gp, 0x103F, { 1 });
        Xf(test.gp, 0x1040, { 0 });
        // Keep samples away from texel boundaries so this check isolates the copy's bytes and alpha.
        XfFloats(test.gp, 48, { 1.0f / 24, 0, 0, -0.171875f, 0, 1.0f / 24, 0, -0.171875f, 0, 0, 0, 1 });
        Bp(test.gp, 0x80, 0);
        Bp(test.gp, 0x88, 31 | 31 << 10 | 6 << 20);
        Bp(test.gp, 0x94, (Address & 0x1FFFFFFF) >> 5);
        Bp(test.gp, 0x28, 1 << 6);
        Bp(test.gp, 0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 8 | 1 << 19);
        Bp(test.gp, 0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 4 << 4 | 1 << 19);
        test.Draw(Primitive::Triangles, { At(4, 4), At(28, 4), At(4, 28) });
        CheckEfb(test, [&](uint32_t x, uint32_t y) {
            if (x >= 4 && y >= 4 && x + y < 31)
            {
                const uint32_t s = (8 * (x - 4) + 3) / 6, t = (8 * (y - 4) + 3) / 6;
                return Pixel{ source[t * 32 + s], ClearDepth };
            }
            return Pixel{ x < 32 && y < 32 ? 0 : Packed(Background), ClearDepth };
        });
        for (uint32_t x = 4; x < 27; ++x)
            EXPECT(test.efb->colour[4 * EfbWidth + x] == Packed(Background));
    }
}

int main(int argc, char** argv)
{
    const bool textureDraws = argc >= 2 && strcmp(argv[1], "--bench-textures") == 0;
    if (argc > 1 && (strcmp(argv[1], "--bench") == 0 || textureDraws) &&
        !(argc == 2 || (argc == 4 && (strcmp(argv[2], "--record") == 0 || strcmp(argv[2], "--verify") == 0))))
    {
        fprintf(stderr, "usage: --bench or --bench-textures [--record|--verify file]\n");
        return 1;
    }
    const bool bench = textureDraws || (argc >= 2 && strcmp(argv[1], "--bench") == 0);
    const bool standalone = bench || (argc == 2 && strcmp(argv[1], "--standalone") == 0);
    if (standalone)
    {
        g_base = PlatformReserveMemory(size_t(1) << 32);
        if (!g_base)
            return 1;
    }
    if (bench)
        return Benchmark(argc == 4 ? argv[3] : nullptr, argc == 4 && strcmp(argv[2], "--record") == 0, textureDraws);
    Transforms();
    DiffuseLighting();
    LightingSources();
    SpotLighting();
    SpecularLighting();
    NormalLighting();
    AlphaLighting();
    if (argc != 2 || strcmp(argv[1], "--transform-only") != 0)
    {
        std::string error;
        if (!standalone && !wii::MapAddressSpace(g_base, {}, error))
        {
            fprintf(stderr, "cannot map the address space: %s\n", error.c_str());
            ++failures;
        }
        else
        {
            LightingTriangles();
            Coverage();
            Interpolation();
            Culling();
            Scissoring();
            Depth();
            NearClipping();
            FarDepth();
            AlphaAndBlend();
            LogicOperations();
            TevComparisons();
            SwapTables();
            PaletteCaching();
            Konst();
            TevStates();
            TextureCaching();
            SamplingModes();
            ModulationChains();
            OverlappingBands();
            TextureCopies();
            RgbaCopyBackground();
        }
    }
    printf("gx raster test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
