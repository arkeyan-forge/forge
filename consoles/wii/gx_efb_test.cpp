// The embedded frame buffer's copy to the external frame buffer and back (docs/runtime/wii/gx.md). No game data.
#include "wii/gx_efb.h"
#include "wii/gx_texture.h"
#include "wii/memory_map.h"
#include "platform/platform.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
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
    uint8_t* g_base = nullptr;

    bool Near(const uint8_t* pixel, uint32_t r, uint32_t g, uint32_t b)
    {
        return std::abs(int(pixel[0]) - int(r)) <= 2 && std::abs(int(pixel[1]) - int(g)) <= 2 &&
               std::abs(int(pixel[2]) - int(b)) <= 2 && pixel[3] == 255;
    }

    // A display copy of the EFB's top-left width x height to `address`, as GXCopyDisp sets it.
    void Copy(uint32_t bp[256], uint32_t address, uint32_t width, uint32_t height, uint32_t scale, bool clear)
    {
        bp[0x49] = 0;
        bp[0x4A] = (width - 1) | (height - 1) << 10;
        bp[0x4B] = address >> 5;
        bp[0x4D] = width * 2 / 32;
        bp[0x4E] = scale;
        bp[0x52] = copy::ToXfb | (clear ? copy::ClearAfter : 0) | (scale != 256 ? copy::ScaleY : 0);
    }

    void Colours(Efb& efb)
    {
        // Four colour bars, then back through YUYV.
        const uint32_t bars[4] = { 0xFF0000FF, 0xFF00FF00, 0xFFFF0000, 0xFFFFFFFF };
        for (uint32_t y = 0; y < EfbHeight; y++)
            for (uint32_t x = 0; x < EfbWidth; x++)
                efb.colour[y * EfbWidth + x] = bars[x / 160];
        uint32_t bp[256] = {};
        constexpr uint32_t Xfb = 0x01000000; // physical, in MEM1
        Copy(bp, Xfb, 640, 528, 256, false);
        XfbCopy done;
        EXPECT(CopyToXfb(efb, g_base, bp, done));
        EXPECT(done.width == 640 && done.height == 528 && done.stride == 1280 && done.address == Xfb);
        // White: Y 235, chroma 128.
        const uint8_t* white = g_base + 0x80000000 + Xfb + 2 * 500;
        EXPECT(white[0] == 235 && white[1] == 128 && white[2] == 235 && white[3] == 128);
        std::vector<uint8_t> rgba(640 * 528 * 4);
        XfbToRgba(g_base + 0x80000000 + Xfb, 640, 528, 1280, rgba.data());
        EXPECT(Near(&rgba[4 * 10], 255, 0, 0));
        EXPECT(Near(&rgba[4 * (200 + 640 * 100)], 0, 255, 0));
        EXPECT(Near(&rgba[4 * (400 + 640 * 527)], 0, 0, 255));
        EXPECT(Near(&rgba[4 * 639], 255, 255, 255));

        // Scaled to 576 lines (PAL's 528 stretched), with the clear after: the EFB then holds the clear colour.
        bp[0x4F] = 0x80 << 8 | 0x10; // A, R
        bp[0x50] = 0x20 << 8 | 0x30; // G, B
        bp[0x51] = 0x123456;
        const uint32_t scale = 256 * 528 / 576; // 234: GXSetDispCopyYScale(576 / 528.0)
        Copy(bp, Xfb, 640, 528, scale, true);
        EXPECT(CopyToXfb(efb, g_base, bp, done));
        EXPECT(done.height == 577); // (527 << 8) / 234 + 1: every source line, stretched
        EXPECT(efb.colour[0] == 0x80302010u && efb.colour[EfbWidth * EfbHeight - 1] == 0x80302010u);
        EXPECT(efb.depth[1234] == 0x123456);
        rgba.resize(size_t(640) * done.height * 4);
        XfbToRgba(g_base + 0x80000000 + Xfb, 640, done.height, 1280, rgba.data());
        EXPECT(Near(&rgba[4 * (639 + 640 * 575)], 255, 255, 255)); // the copy was made before the clear

        // A destination outside memory: refused, nothing written.
        Copy(bp, 0x01FFFFE0, 640, 528, 256, false); // past MEM1's 24 MB
        EXPECT(!CopyToXfb(efb, g_base, bp, done));
    }

    void Black()
    {
        const uint8_t black[4] = { 16, 128, 16, 128 };
        uint8_t rgba[8];
        XfbToRgba(black, 2, 1, 4, rgba);
        EXPECT(Near(rgba, 0, 0, 0) && Near(rgba + 4, 0, 0, 0));
        Efb* efb = new Efb;
        efb->Clear(0xFF00FF00, 0xFFFFFFFF, 630, 520, 100, 100); // clipped to the EFB
        EXPECT(efb->colour[EfbWidth * EfbHeight - 1] == 0xFF00FF00 && efb->depth[EfbWidth * EfbHeight - 1] == 0xFFFFFF);
        delete efb;
    }

    using Colour = std::array<uint32_t, 4>;
    constexpr uint32_t TextureAddress = wii::Mem1Cached + 0x20000;

    struct CopyCase
    {
        uint32_t format;
        TextureFormat texture;
        bool intensity = false, depth = false;
    };

    void TextureCopy(uint32_t bp[256], CopyCase test, uint32_t width, uint32_t height, uint32_t stride)
    {
        std::fill_n(bp, 256, 0u);
        bp[0x43] = test.depth ? 3 : 0;
        bp[0x49] = 13 | 9 << 10;
        bp[0x4A] = (width - 1) | (height - 1) << 10;
        bp[0x4B] = (TextureAddress & 0x1FFFFFFF) >> 5;
        bp[0x4D] = stride / 32;
        bp[0x52] = (test.format & 7) << 4 | (test.format >> 3) << 3 | (test.intensity ? copy::Intensity : 0);
    }

    void Pattern(Efb& efb)
    {
        for (uint32_t y = 0; y < EfbHeight; ++y)
            for (uint32_t x = 0; x < EfbWidth; ++x)
            {
                const uint32_t r = (37 * x + 19 * y) & 255, g = (11 * x + 53 * y) & 255, b = (71 * x + 7 * y) & 255,
                               a = (29 * x + 41 * y) & 255;
                efb.colour[y * EfbWidth + x] = r | g << 8 | b << 16 | a << 24;
                efb.depth[y * EfbWidth + x] =
                    ((17 * x + y) & 255) << 16 | ((x + 31 * y) & 255) << 8 | ((43 * x + 13 * y) & 255);
            }
    }

    Colour ExpectedTexel(const Efb& efb, CopyCase test, uint32_t left, uint32_t top, uint32_t width, uint32_t height,
        uint32_t x, uint32_t y, uint32_t step)
    {
        Colour colour{};
        uint32_t depth = 0;
        for (uint32_t dy = 0; dy < step; ++dy)
            for (uint32_t dx = 0; dx < step; ++dx)
            {
                const uint32_t at =
                    (top + std::min(y * step + dy, height - 1)) * EfbWidth + left + std::min(x * step + dx, width - 1);
                for (uint32_t c = 0; c < 4; ++c)
                    colour[c] += (efb.colour[at] >> (8 * c)) & 255;
                depth += efb.depth[at];
            }
        const uint32_t samples = std::max(step * step, 1u);
        for (uint32_t& c : colour)
            c /= samples;
        if (test.depth)
        {
            depth /= samples;
            colour = { depth >> 16, (depth >> 8) & 255, depth & 255, 255 };
            if (test.format == 3)
                colour[3] = colour[1];
        }
        else if (test.intensity)
            colour[0] = 16 + ((66 * colour[0] + 129 * colour[1] + 25 * colour[2] + 128) >> 8);

        const auto [r, g, b, a] = colour;
        switch (test.format)
        {
        case 0:
        case 1:
        case 8: return { r, r, r, r };
        case 2:
        case 3: return { r, r, r, a };
        case 4: return { r, g, b, 255 };
        case 7: return { a, a, a, a };
        case 9: return { g, g, g, g };
        case 10: return { b, b, b, b };
        case 11: return { r, r, r, g };
        case 12: return { g, g, g, b };
        default: return colour;
        }
    }

    Colour Precision(CopyCase test, const Colour& expected)
    {
        switch (test.format)
        {
        case 0:
        case 2: return { 15, 15, 15, 15 };
        case 4: return { 7, 3, 7, 0 };
        case 5: return expected[3] >= 224 ? Colour{ 7, 7, 7, 31 } : Colour{ 15, 15, 15, 31 };
        default: return {};
        }
    }

    void TextureRoundTrip(Efb& efb, CopyCase test, uint32_t sourceWidth, uint32_t sourceHeight, bool half,
        uint32_t left = 13, uint32_t top = 9)
    {
        const uint32_t clippedWidth = std::min(sourceWidth, EfbWidth - left),
                       clippedHeight = std::min(sourceHeight, EfbHeight - top), step = half ? 2 : 1;
        const uint32_t width = (clippedWidth + step - 1) / step, height = (clippedHeight + step - 1) / step;
        const uint32_t tileHeight = test.texture == TextureFormat::I4 ? 8 : 4;
        const uint32_t rowBytes = EncodedSize(test.texture, width, 1), stride = rowBytes + 32,
                       rows = (height + tileHeight - 1) / tileHeight;
        uint32_t bp[256];
        TextureCopy(bp, test, sourceWidth, sourceHeight, stride);
        bp[0x49] = left | top << 10;
        if (half)
            bp[0x52] |= copy::HalfSize;
        uint8_t* destination = g_base + TextureAddress;
        std::fill_n(destination - 32, stride * rows + 64, uint8_t(0xCD));
        EXPECT(CopyToTexture(efb, g_base, bp));
        EXPECT(SampledCopyOf(bp).size == 0);
        std::vector<uint8_t> tiled(size_t(rowBytes) * rows), rgba(size_t(width) * height * 4);
        for (uint32_t row = 0; row < rows; ++row)
        {
            std::copy_n(destination + row * stride, rowBytes, tiled.data() + row * rowBytes);
            EXPECT(std::all_of(destination + row * stride + rowBytes, destination + (row + 1) * stride,
                [](uint8_t v) { return v == 0xCD; }));
        }
        EXPECT(std::all_of(destination - 32, destination, [](uint8_t v) { return v == 0xCD; }));
        EXPECT(std::all_of(
            destination + rows * stride, destination + rows * stride + 32, [](uint8_t v) { return v == 0xCD; }));
        EXPECT(Decode(test.texture, tiled.data(), tiled.size(), width, height, rgba.data()));
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x)
            {
                const Colour expected = ExpectedTexel(efb, test, left, top, clippedWidth, clippedHeight, x, y, step);
                const Colour tolerance = Precision(test, expected);
                for (uint32_t c = 0; c < 4; ++c)
                    EXPECT(std::abs(int(rgba[4 * (y * width + x) + c]) - int(expected[c])) <= int(tolerance[c]));
            }
        bp[0x4D] = rowBytes / 32;
        const SampledCopy sampled = SampledCopyOf(bp);
        if (test.depth || test.format > 6)
            EXPECT(sampled.size == 0);
        else
        {
            EXPECT(sampled.address == (TextureAddress & 0x1FFFFFFF));
            EXPECT(sampled.width == width && sampled.height == height && sampled.format == test.format);
            EXPECT(sampled.size == tiled.size());
            EXPECT(CopyToTexture(efb, g_base, bp));
            EXPECT(memcmp(tiled.data(), destination, tiled.size()) == 0);
        }
    }

    void Textures(Efb& efb)
    {
        Pattern(efb);
        constexpr CopyCase Cases[] = { { 0, TextureFormat::I4, true }, { 1, TextureFormat::I8, true },
            { 2, TextureFormat::IA4, true }, { 3, TextureFormat::IA8, true }, { 4, TextureFormat::RGB565 },
            { 5, TextureFormat::RGB5A3 }, { 6, TextureFormat::RGBA8 }, { 0, TextureFormat::I4 },
            { 2, TextureFormat::IA4 }, { 3, TextureFormat::IA8 }, { 7, TextureFormat::I8 }, { 8, TextureFormat::I8 },
            { 9, TextureFormat::I8 }, { 10, TextureFormat::I8 }, { 11, TextureFormat::IA8 }, { 12, TextureFormat::IA8 },
            { 0, TextureFormat::I4, false, true }, { 1, TextureFormat::I8, false, true },
            { 3, TextureFormat::IA8, false, true }, { 6, TextureFormat::RGBA8, false, true },
            { 8, TextureFormat::I8, false, true }, { 9, TextureFormat::I8, false, true },
            { 10, TextureFormat::I8, false, true }, { 11, TextureFormat::IA8, false, true },
            { 12, TextureFormat::IA8, false, true } };
        for (const CopyCase test : Cases)
            for (bool half : { false, true })
            {
                TextureRoundTrip(efb, test, 13, 11, half);
                TextureRoundTrip(efb, test, 1, 1, half, 0, 0);
                TextureRoundTrip(efb, test, 26, 22, half);
                TextureRoundTrip(efb, test, 8, 8, half, EfbWidth - 3, EfbHeight - 3);
            }
    }

    void IntensityAndClear(Efb& efb)
    {
        constexpr uint32_t Colours[] = { 0xFF000000, 0xFFFFFFFF, 0xFF0000FF, 0xFF00FF00, 0xFFFF0000 };
        constexpr uint8_t Intensities[] = { 16, 235, 82, 144, 41 };
        uint32_t bp[256];
        TextureCopy(bp, { 1, TextureFormat::I8, true }, 5, 1, 32);
        bp[0x49] = 0;
        for (uint32_t x = 0; x < 5; ++x)
            efb.colour[x] = Colours[x];
        EXPECT(CopyToTexture(efb, g_base, bp));
        uint8_t rgba[20];
        EXPECT(Decode(TextureFormat::I8, g_base + TextureAddress, 32, 5, 1, rgba));
        for (uint32_t x = 0; x < 5; ++x)
            for (uint32_t c = 0; c < 4; ++c)
                EXPECT(rgba[4 * x + c] == Intensities[x]);

        efb.Clear(0xC0604020, 0xABCDEF, 0, 0, EfbWidth, EfbHeight);
        TextureCopy(bp, { 6, TextureFormat::RGBA8 }, 6, 4, 64);
        bp[0x52] |= copy::HalfSize | copy::ClearAfter;
        bp[0x4F] = 0x8010;
        bp[0x50] = 0x2030;
        bp[0x51] = 0x123456;
        EXPECT(CopyToTexture(efb, g_base, bp));
        std::array<uint8_t, 24> copied{};
        EXPECT(Decode(TextureFormat::RGBA8, g_base + TextureAddress, 64, 3, 2, copied.data()));
        for (uint32_t i = 0; i < 6; ++i)
            EXPECT(copied[4 * i] == 0x20 && copied[4 * i + 1] == 0x40 && copied[4 * i + 2] == 0x60 &&
                   copied[4 * i + 3] == 0xC0);
        for (uint32_t y = 0; y < EfbHeight; ++y)
            for (uint32_t x = 0; x < EfbWidth; ++x)
            {
                const bool cleared = x >= 13 && x < 19 && y >= 9 && y < 13;
                EXPECT(efb.colour[y * EfbWidth + x] == (cleared ? 0x80302010u : 0xC0604020u));
                EXPECT(efb.depth[y * EfbWidth + x] == (cleared ? 0x123456u : 0xABCDEFu));
            }
        std::array<uint8_t, 64> padded{};
        EXPECT(Decode(TextureFormat::RGBA8, g_base + TextureAddress, 64, 4, 4, padded.data()));
        for (uint32_t y = 0; y < 4; ++y)
            for (uint32_t x = 0; x < 4; ++x)
                if (x >= 3 || y >= 2)
                    EXPECT(padded[4 * (y * 4 + x)] == 0 && padded[4 * (y * 4 + x) + 1] == 0 &&
                           padded[4 * (y * 4 + x) + 2] == 0 && padded[4 * (y * 4 + x) + 3] == 0);
    }

    void TextureBounds(Efb& efb)
    {
        uint32_t bp[256];
        const auto refused = [&] {
            bp[0x52] |= copy::ClearAfter;
            efb.Clear(0x87654321, 0xABCDEF, 0, 0, EfbWidth, EfbHeight);
            std::fill_n(g_base + TextureAddress, 256, uint8_t(0xCD));
            EXPECT(!CopyToTexture(efb, g_base, bp));
            EXPECT(SampledCopyOf(bp).size == 0);
            EXPECT(std::all_of(
                g_base + TextureAddress, g_base + TextureAddress + 256, [](uint8_t v) { return v == 0xCD; }));
            EXPECT(
                std::all_of(std::begin(efb.colour), std::end(efb.colour), [](uint32_t v) { return v == 0x87654321; }));
            EXPECT(std::all_of(std::begin(efb.depth), std::end(efb.depth), [](uint32_t v) { return v == 0xABCDEF; }));
        };
        for (uint32_t memoryEnd : { wii::Mem1Cached + wii::Mem1Size, wii::Mem2Cached + wii::Mem2Size })
        {
            TextureCopy(bp, { 6, TextureFormat::RGBA8 }, 4, 8, 96);
            bp[0x4B] = ((memoryEnd - 64) & 0x1FFFFFFF) >> 5;
            std::fill_n(g_base + memoryEnd - 64, 64, uint8_t(0xCD));
            refused();
            EXPECT(std::all_of(g_base + memoryEnd - 64, g_base + memoryEnd, [](uint8_t v) { return v == 0xCD; }));
            bp[0x4B] = (memoryEnd & 0x1FFFFFFF) >> 5;
            refused();
            TextureCopy(bp, { 6, TextureFormat::RGBA8 }, 4, 4, 96);
            bp[0x4B] = ((memoryEnd - 64) & 0x1FFFFFFF) >> 5;
            EXPECT(CopyToTexture(efb, g_base, bp));
            EXPECT(g_base[memoryEnd - 64] == 0x87 && g_base[memoryEnd - 63] == 0x21);
        }
        for (uint32_t format : { 13u, 14u, 15u })
        {
            TextureCopy(bp, { format, TextureFormat::RGBA8 }, 4, 4, 64);
            refused();
        }
        TextureCopy(bp, { 4, TextureFormat::RGB565, false, true }, 4, 4, 32);
        refused();
        TextureCopy(bp, { 6, TextureFormat::RGBA8 }, 5, 4, 64);
        refused();
        TextureCopy(bp, { 6, TextureFormat::RGBA8 }, 4, 4, 0);
        refused();
        TextureCopy(bp, { 6, TextureFormat::RGBA8 }, 4, 4, 64);
        bp[0x49] = EfbWidth;
        refused();
        bp[0x49] = EfbHeight << 10;
        refused();
        bp[0x49] = 0;
        EXPECT(!CopyToTexture(efb, nullptr, bp));
    }

    void CopyBytes(Efb& efb)
    {
        constexpr CopyCase Cases[] = { { 11, TextureFormat::IA8 }, { 12, TextureFormat::IA8 },
            { 3, TextureFormat::IA8, false, true }, { 6, TextureFormat::RGBA8, false, true } };
        constexpr Colour Expected[] = { { 0x12, 0x12, 0x12, 0x34 }, { 0x34, 0x34, 0x34, 0x56 },
            { 0x12, 0x12, 0x12, 0x34 }, { 0x12, 0x34, 0x56, 0xFF } };
        efb.colour[9 * EfbWidth + 13] = 0x78563412;
        efb.depth[9 * EfbWidth + 13] = 0x123456;
        for (uint32_t i = 0; i < std::size(Cases); ++i)
        {
            uint32_t bp[256];
            const uint32_t size = EncodedSize(Cases[i].texture, 1, 1);
            TextureCopy(bp, Cases[i], 1, 1, size);
            EXPECT(CopyToTexture(efb, g_base, bp));
            uint8_t rgba[4];
            EXPECT(Decode(Cases[i].texture, g_base + TextureAddress, size, 1, 1, rgba));
            for (uint32_t c = 0; c < 4; ++c)
                EXPECT(rgba[c] == Expected[i][c]);
        }
    }
}

int main(int argc, char** argv)
{
    std::string error;
    const bool standalone = argc == 2 && strcmp(argv[1], "--standalone") == 0;
    if (standalone)
        g_base = PlatformReserveMemory(size_t(1) << 32);
    if ((standalone && !g_base) || (!standalone && !wii::MapAddressSpace(g_base, {}, error)))
    {
        fprintf(stderr, "cannot map the address space: %s\n", error.c_str());
        return 1;
    }
    auto efb = std::make_unique<Efb>();
    Colours(*efb);
    Black();
    Textures(*efb);
    IntensityAndClear(*efb);
    TextureBounds(*efb);
    CopyBytes(*efb);
    printf("gx efb test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
