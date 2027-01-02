#include "wii/gx_gpu.h"
#include "wii/memory_map.h"
#include "platform/platform.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace
{
    using namespace wii::gx;
    uint8_t* g_base = nullptr;
    int g_failures = 0, g_checks = 0;
#define EXPECT(value)                                                                                                  \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(value))                                                                                                  \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #value);                                                   \
        }                                                                                                              \
    } while (0)
    struct Stream
    {
        std::vector<uint8_t> bytes;
        void Word(uint32_t word, uint32_t size)
        {
            for (uint32_t i = size; i != 0; --i)
                bytes.push_back(uint8_t(word >> (8 * (i - 1))));
        }
        void Float(float value) { Word(std::bit_cast<uint32_t>(value), 4); }
        void Bp(uint32_t address, uint32_t value)
        {
            Word(LoadBp, 1);
            Word(address << 24 | value, 4);
        }
        void Cp(uint32_t address, uint32_t value)
        {
            Word(LoadCp, 1);
            Word(address, 1);
            Word(value, 4);
        }
        void Xf(uint32_t address, std::initializer_list<float> values)
        {
            Word(LoadXf, 1);
            Word(uint32_t(values.size() - 1), 2);
            Word(address, 2);
            for (auto value : values)
                Float(value);
        }
        void XfWord(uint32_t address, uint32_t value)
        {
            Word(LoadXf, 1);
            Word(0, 2);
            Word(address, 2);
            Word(value, 4);
        }
        void Triangle(bool gouraud = false, bool texture = false, float z = -1, float uvScale = 1, float uvBias = 0)
        {
            Word(0x90, 1);
            Word(3, 2);
            const float xy[3][2] = { { 4, 4 }, { 28, 4 }, { 4, 28 } };
            for (uint32_t i = 0; i < 3; ++i)
            {
                Float(xy[i][0]);
                Float(xy[i][1]);
                Float(z);
                Word(gouraud ? (0xFF0000FFu >> (i * 8)) | 0xFF : 0x20406080, 4);
                if (texture)
                {
                    Float(float(i == 1) * uvScale + uvBias);
                    Float(float(i == 2) * uvScale + uvBias);
                }
            }
        }
    };
    Stream State(bool texture = false)
    {
        Stream s;
        s.Xf(0, { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 });
        s.Xf(0x101A, { 16, -16, 4096, 358, 358, 8192 });
        s.Xf(0x1020, { 1.0f / 16, -1, -1.0f / 16, 1, 1, 0 });
        s.XfWord(0x1026, 1);
        s.XfWord(0x1009, 1);
        s.XfWord(0x100E, 1);
        s.XfWord(0x1010, 1);
        s.Cp(0x50, 1 << 9 | 1 << 13);
        s.Cp(0x60, texture ? 1 : 0);
        s.Cp(0x70, 1 | 4 << 1 | 1 << 13 | 5 << 14 | (texture ? 1u << 21 | 4u << 22 : 0));
        s.XfWord(0x103F, texture ? 1 : 0);
        s.XfWord(0x1040, 5 << 7 | 1 << 2);
        s.Xf(120, { 1, 0, 0, 0, 0, 1, 0, 0 });
        s.Cp(0x30, 60 << 6);
        s.Bp(0x20, 342 | 342 << 12);
        s.Bp(0x21, (342 + 527) | (342 + 639) << 12);
        s.Bp(0, 0);
        s.Bp(0x28, texture ? 64 : 0);
        s.Bp(0x40, 0);
        s.Bp(0x41, 24);
        s.Bp(0xF3, 7 << 16 | 7 << 19);
        s.Bp(0xF6, 4);
        s.Bp(0xF7, 14);
        s.Bp(0xC0, 15 << 12 | 15 << 8 | 15 << 4 | (texture ? 8 : 10) | 1 << 19);
        s.Bp(0xC1, 7 << 13 | 7 << 10 | 7 << 7 | (texture ? 4 : 5) << 4 | 1 << 19);
        if (texture)
        {
            s.Bp(0x80, 0);
            s.Bp(0x88, 3 | 3 << 10 | 6 << 20);
            s.Bp(0x94, 0x4000 >> 5);
        }
        return s;
    }
    struct Harness
    {
        CommandProcessor gp;
        Rasterizer cpu{ 1 };
        GpuRenderer renderer;
        std::unique_ptr<Efb> reference = std::make_unique<Efb>(), actual = std::make_unique<Efb>();
        bool ready = false;
        Harness()
        {
            ready = renderer.Start();
            gp.onBp = [this](uint8_t i, uint32_t v) {
                cpu.Bp(i, v);
                renderer.Bp(i, v);
            };
            gp.onDraw = [this](const DrawCall& call) {
                cpu.Draw(gp, g_base, call, *reference);
                renderer.Draw(gp, g_base, call);
            };
        }
        void Clear()
        {
            reference->Clear(0x0B070503, 0xFFFFFF, 0, 0, EfbWidth, EfbHeight);
            renderer.Clear(0x0B070503, 0xFFFFFF);
        }
        void Feed(const Stream& stream)
        {
            gp.Feed(g_base, stream.bytes.data(), stream.bytes.size());
            EXPECT(gp.Counters().unknown == 0);
        }
        void Check(const char* name, int tolerance = 2)
        {
            EXPECT(renderer.Readback(*actual));
            uint32_t bad = 0, depthBad = 0;
            for (size_t i = 0; i < EfbWidth * EfbHeight; ++i)
            {
                for (uint32_t ch = 0; ch < 4; ++ch)
                    if (std::abs(int((reference->colour[i] >> (8 * ch)) & 255) -
                                 int((actual->colour[i] >> (8 * ch)) & 255)) > tolerance)
                    {
                        ++bad;
                        break;
                    }
                if (std::abs(int(reference->depth[i]) - int(actual->depth[i])) > 2)
                    ++depthBad;
            }
            fprintf(stderr, "[gx-test] %s: colour %u, depth %u differing pixels\n", name, bad, depthBad);
            EXPECT(bad == 0);
            EXPECT(depthBad == 0);
        }
    };
}
int main(int argc, char** argv)
{
    EXPECT(!UseGpuRenderer(false, nullptr));
    EXPECT(!UseGpuRenderer(false, "gpu"));
    EXPECT(!UseGpuRenderer(true, "cpu"));
    EXPECT(UseGpuRenderer(true, "gpu"));
    EXPECT(UseGpuRenderer(true, nullptr));
    fprintf(stderr, "[gx-test] starting offscreen backend\n");
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO) || !gpu::Init(nullptr, 64, 64))
    {
        fprintf(stderr, "[gx-test] SKIP: GPU backend unavailable\n");
        return 77;
    }
    std::string error;
    const bool standalone = argc == 2 && strcmp(argv[1], "--standalone") == 0;
    if (standalone)
        g_base = PlatformReserveMemory(size_t(1) << 32);
    const bool mapped = standalone ? g_base != nullptr : wii::MapAddressSpace(g_base, {}, error);
    if (!mapped)
    {
        fprintf(stderr, "[gx-test] SKIP: guest address space unavailable: %s\n", error.c_str());
    }
    {
        Harness h;
        if (!h.ready)
        {
            fprintf(stderr, "[gx-test] SKIP: GX GPU renderer unavailable\n");
            return 77;
        }
        for (uint32_t mode = 0; mode < 5; ++mode)
        {
            h.Clear();
            auto s = State();
            if (mode == 2)
                s.Bp(0xF3, 200 | 4 << 16 | 7 << 19);
            if (mode == 3)
                s.Bp(0x40, 1 | 3 << 1 | 1 << 4);
            if (mode == 4)
                s.Bp(0x41, 24 | 1 | 4 << 8 | 5 << 5);
            s.Triangle(mode == 1);
            h.Feed(s);
            h.Check(mode == 0 ? "flat" : mode == 1 ? "gouraud" : mode == 2 ? "alpha" : mode == 3 ? "depth" : "blend");
        }
        // A refused pipeline falls back to the reference rasteriser, whose picture matches: these draws must be the GPU's.
        EXPECT(h.renderer.fallbackDraws == 0);
        for (uint32_t logic = 0; logic < 4; ++logic)
            for (uint32_t compare = 0; compare < 8; ++compare)
            {
                h.Clear();
                auto s = State();
                s.Bp(0xF3, 100 | 200 << 8 | compare << 16 | ((compare + 3) & 7) << 19 | logic << 22);
                s.Triangle();
                h.Feed(s);
                h.Check("alpha logic");
            }
        for (uint32_t function = 0; function < 8; ++function)
        {
            h.Clear();
            auto s = State();
            s.Bp(0x40, 1 | function << 1 | 16);
            s.Triangle(false, false, -1);
            s.Triangle(true, false, -0.5f);
            h.Feed(s);
            h.Check("overlapping depth");
        }
        for (uint32_t mode = 0; mode < 4; ++mode)
        {
            h.Clear();
            auto s = State();
            s.Bp(0x41, mode == 0   ? 24 | 1 | 0x800 | 1 << 8 | 1 << 5
                       : mode == 1 ? 24 | 2 | 6 << 12
                       : mode == 2 ? 8
                                   : 16);
            s.Triangle();
            h.Feed(s);
            h.Check("subtract logic masks");
        }
        for (uint32_t scale = 0; scale < 4; ++scale)
            for (uint32_t bias = 0; bias < 3; ++bias)
            {
                h.Clear();
                auto s = State();
                s.Bp(0, 15 << 10);
                for (uint32_t stage = 0; stage < 16; ++stage)
                {
                    const uint32_t destination = (stage % 4) << 22;
                    s.Bp(0xC0 + 2 * stage,
                        15 << 12 | 10 << 8 | 13 << 4 | 15 | bias << 16 | 1 << 19 | scale << 20 | destination);
                    s.Bp(0xC1 + 2 * stage, 7 << 13 | 5 << 10 | 6 << 7 | 7 << 4 | 1 << 19 | destination);
                }
                s.Triangle();
                h.Feed(s);
                h.Check("16 TEV stages");
            }
        h.Clear();
        auto swap = State();
        swap.Bp(0xF6, 14);
        swap.Bp(0xF7, 4);
        swap.Triangle();
        h.Feed(swap);
        h.Check("raster swap");
        if (mapped)
        {
            for (uint32_t i = 0; i < 64; ++i)
                g_base[0x80004000u + i] = uint8_t(i * 17);
            h.Clear();
            auto texture = State(true);
            texture.Triangle(false, true);
            h.Feed(texture);
            h.Check("texture");
            for (uint32_t wrap = 0; wrap < 3; ++wrap)
                for (uint32_t linear = 0; linear < 2; ++linear)
                {
                    h.Clear();
                    auto sampleTexture = State(true);
                    sampleTexture.Bp(0x80, wrap | wrap << 2 | linear << 4);
                    sampleTexture.Triangle(false, true, -1, 3, -1);
                    h.Feed(sampleTexture);
                    h.Check("texture addressing and filter");
                }
            const uint64_t uploads = h.renderer.uploads;
            h.Feed(texture);
            EXPECT(h.renderer.uploads == uploads);
            EXPECT(h.renderer.cacheHits != 0);
            g_base[0x80004001u] ^= 255;
            h.Feed(texture);
            EXPECT(h.renderer.uploads == uploads + 1);
            h.Check("texture rewrite");
            h.Clear();
            std::fill_n(g_base + 0x80004000u, 32, uint8_t(0));
            g_base[0x80005000u] = 0xF8;
            g_base[0x80005001u] = 0;
            auto paletted = State(true);
            paletted.Bp(0x88, 3 | 3 << 10 | 8 << 20);
            paletted.Bp(0x98, 1 << 10);
            paletted.Bp(0x64, 0x5000 >> 5);
            paletted.Bp(0x65, 1 << 10);
            paletted.Triangle(false, true);
            h.Feed(paletted);
            h.Check("palette");
            const uint64_t paletteUploads = h.renderer.uploads;
            g_base[0x80005000u] = 0x07;
            g_base[0x80005001u] = 0xE0;
            auto usePalette = State(true);
            usePalette.Bp(0x88, 3 | 3 << 10 | 8 << 20);
            usePalette.Triangle(false, true);
            h.Feed(usePalette);
            EXPECT(h.renderer.uploads == paletteUploads);
            h.Check("palette snapshot");
            usePalette.Bp(0x65, 1 << 10);
            usePalette.Triangle(false, true);
            h.Feed(usePalette);
            EXPECT(h.renderer.uploads == paletteUploads + 1);
            h.Check("palette reload");
            for (uint32_t compare = 0; compare < 8; ++compare)
            {
                h.Clear();
                auto s = State();
                s.Bp(0xE0, 64 | 128 << 12);
                s.Bp(0xE1, 96 | 32 << 12);
                s.Bp(0xC0,
                    10 << 12 | 0 << 8 | 12 << 4 | 15 | 3 << 16 | (compare & 1) << 18 | 1 << 19 | (compare >> 1) << 20);
                s.Triangle();
                h.Feed(s);
                h.Check("TEV compare");
            }
            h.Clear();
            auto source = State();
            source.Triangle();
            h.Feed(source);
            h.Check("copy source");
            auto copy = State();
            copy.Bp(0x49, 0);
            copy.Bp(0x4A, 31 | 31 << 10);
            copy.Bp(0x4B, 0x8000 >> 5);
            copy.Bp(0x4D, 8);
            copy.Bp(0x4F, 0);
            copy.Bp(0x50, 0);
            copy.Bp(0x51, 0xFFFFFF);
            copy.Bp(0x52, (6 << 1) << 3 | copy::ClearAfter);
            h.Feed(copy);
            XfbCopy display;
            std::fill_n(g_base + 0x80008000u, 4096, uint8_t(0xA5));
            EXPECT(!CopyToTexture(*h.reference, g_base, h.gp.BpRegisters()));
            EXPECT(!h.renderer.Copy(h.gp, g_base, display));
            EXPECT(std::all_of(g_base + 0x80008000u, g_base + 0x80009000u, [](uint8_t byte) { return byte == 0xA5; }));
            h.Check("invalid copy stride preserves EFB");
            auto validStride = State();
            // RGBA8 uses 64-byte tiles, so eight tiles need sixteen 32-byte stride units.
            validStride.Bp(0x4D, 16);
            h.Feed(validStride);
            EXPECT(CopyToTexture(*h.reference, g_base, h.gp.BpRegisters()));
            EXPECT(h.renderer.Copy(h.gp, g_base, display));
            h.Check("copy clear");
            const uint64_t copiedUploads = h.renderer.uploads;
            auto sample = State(true);
            sample.Bp(0x88, 31 | 31 << 10 | 6 << 20);
            sample.Bp(0x94, 0x8000 >> 5);
            sample.Triangle(false, true);
            h.Feed(sample);
            EXPECT(h.renderer.uploads == copiedUploads);
            h.Check("copy sampled");
            for (uint32_t format = 0; format <= 6; ++format)
                for (uint32_t half = 0; half < 2; ++half)
                    for (uint32_t intensity = 0; intensity < 2; ++intensity)
                        for (uint32_t layout = 0; layout < 3; ++layout)
                        {
                            h.Clear();
                            auto input = State();
                            input.Bp(0xE2, 53 | 211 << 12);
                            input.Bp(0xE3, 169 | 107 << 12);
                            input.Bp(0xC0, 15 << 12 | 15 << 8 | 15 << 4 | 2 | 1 << 19);
                            input.Bp(0xC1, 7 << 13 | 7 << 10 | 7 << 7 | 1 << 4 | 1 << 19);
                            input.Triangle();
                            h.Feed(input);
                            const uint32_t sourceWidth = layout == 0 ? 32 : 31;
                            const uint32_t clippedWidth = layout == 2 ? 3 : sourceWidth;
                            const uint32_t width = (clippedWidth + (1u << half) - 1) >> half;
                            auto transfer = State();
                            transfer.Bp(0x49, layout == 0   ? 0
                                              : layout == 1 ? 3 | 3 << 10
                                                            : (EfbWidth - 3) | (EfbHeight - 3) << 10);
                            transfer.Bp(0x4A, (sourceWidth - 1) | (sourceWidth - 1) << 10);
                            transfer.Bp(0x4B, 0x8000 >> 5);
                            const uint32_t tileWidth = format <= 2 ? 8 : 4, tileBytes = format == 6 ? 64 : 32;
                            transfer.Bp(0x4D, ((width + tileWidth - 1) / tileWidth) * tileBytes / 32);
                            transfer.Bp(0x52, (format << 1) << 3 | half << 9 | intensity << 15);
                            h.Feed(transfer);
                            EXPECT(CopyToTexture(*h.reference, g_base, h.gp.BpRegisters()));
                            const uint32_t tileHeight = format == 0 ? 8 : 4;
                            const uint32_t size = ((width + tileWidth - 1) / tileWidth) *
                                                  ((width + tileHeight - 1) / tileHeight) * tileBytes;
                            std::vector<uint8_t> expected(g_base + 0x80008000u, g_base + 0x80008000u + size);
                            EXPECT(h.renderer.Copy(h.gp, g_base, display));
                            EXPECT(memcmp(expected.data(), g_base + 0x80008000u, expected.size()) == 0);
                            auto drawCopy = State(true);
                            drawCopy.Bp(0x88, (width - 1) | (width - 1) << 10 | format << 20);
                            drawCopy.Bp(0x94, 0x8000 >> 5);
                            drawCopy.Triangle(false, true);
                            const uint64_t beforeSample = h.renderer.uploads;
                            h.Feed(drawCopy);
                            EXPECT(h.renderer.uploads == beforeSample);
                            h.Check("copy format and box filter");
                        }
            h.Clear();
            auto displaySource = State();
            displaySource.Triangle(true);
            h.Feed(displaySource);
            auto xfb = State();
            xfb.Bp(0x49, 0);
            xfb.Bp(0x4A, 31 | 31 << 10);
            xfb.Bp(0x4B, 0xA000 >> 5);
            xfb.Bp(0x4D, 2);
            xfb.Bp(0x4E, 128);
            xfb.Bp(0x52, copy::ToXfb | copy::ScaleY);
            h.Feed(xfb);
            EXPECT(h.renderer.Copy(h.gp, g_base, display));
            auto* image = h.renderer.Display(g_base, 0x8000A000u);
            EXPECT(image != nullptr);
            if (image != nullptr)
            {
                std::vector<uint32_t> rgba;
                uint32_t width = 0, height = 0;
                EXPECT(gpu::ReadbackTexture(image, rgba, width, height));
                std::vector<uint8_t> expected(size_t(width) * height * 4);
                XfbToRgba(g_base + 0x8000A000u, width, height, display.stride, expected.data());
                const auto* pixels = reinterpret_cast<const uint8_t*>(rgba.data());
                for (size_t i = 0; i < expected.size(); ++i)
                    EXPECT(std::abs(int(expected[i]) - int(pixels[i])) <= 2);
                g_base[0x8000A000u] ^= 1;
                EXPECT(h.renderer.Display(g_base, 0x8000A000u) == nullptr);
            }
        }
    }
    gpu::Shutdown();
    SDL_Quit();
    fprintf(stderr, "[gx-test] %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
