// ArkeyanBlockTexturesTest: what a GPU without BC textures holds them as, and their blocks decoded for it. No GPU.
#include "gpu/block_textures.h"
#include <cstdio>
#include <vector>

namespace
{
    using plume::RenderFormat;
    int g_failures = 0;

    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            printf("FAILED: %s\n", what);
            g_failures++;
        }
    }

    // A block of eight values: the two ends, then 16 indices of 3 bits.
    std::vector<uint8_t> ValueBlock(uint8_t first, uint8_t second, const uint8_t (&indices)[16])
    {
        uint64_t bits = 0;
        for (int i = 0; i < 16; i++)
            bits |= uint64_t(indices[i]) << (i * 3);
        std::vector<uint8_t> block{ first, second };
        for (int i = 0; i < 6; i++)
            block.push_back(uint8_t(bits >> (i * 8)));
        return block;
    }

    constexpr uint8_t Counting[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 7, 6, 5, 4, 3, 2, 1, 0 };
    constexpr uint8_t Zeros[16] = {};

    // `format`'s blocks decoded into rows `pitch` bytes apart, over 0xEE bytes.
    std::vector<uint8_t> Decoded(
        RenderFormat format, const std::vector<uint8_t>& blocks, uint32_t width, uint32_t height, uint32_t pitch)
    {
        const uint32_t blockPitch = (width + 3) / 4 * RenderFormatSize(format);
        std::vector<uint8_t> out(size_t(pitch) * height, 0xEE);
        gpu::blocktextures::Decode(format, blocks.data(), blockPitch, width, height, out.data(), pitch);
        return out;
    }

    void TestHeld()
    {
        using gpu::blocktextures::Held;
        Expect(Held(RenderFormat::BC1_UNORM) == RenderFormat::R8G8B8A8_UNORM, "BC1 is held as RGBA");
        Expect(Held(RenderFormat::BC2_UNORM) == RenderFormat::R8G8B8A8_UNORM, "BC2 is held as RGBA");
        Expect(Held(RenderFormat::BC3_UNORM) == RenderFormat::R8G8B8A8_UNORM, "BC3 is held as RGBA");
        Expect(Held(RenderFormat::BC4_UNORM) == RenderFormat::R8_UNORM, "BC4 keeps its one channel");
        Expect(Held(RenderFormat::BC5_UNORM) == RenderFormat::R8G8_UNORM, "BC5 keeps its two channels");
        Expect(Held(RenderFormat::R16_FLOAT) == RenderFormat::R16_FLOAT, "another format is itself");
    }

    void TestBc4()
    {
        // The first end above the second: six values between them.
        const uint8_t wide[8] = { 200, 100, 185, 171, 157, 142, 128, 114 };
        std::vector<uint8_t> out = Decoded(RenderFormat::BC4_UNORM, ValueBlock(200, 100, Counting), 4, 4, 4);
        bool same = true;
        for (int i = 0; i < 16; i++)
            same &= out[i] == wide[Counting[i]];
        Expect(same, "BC4, eight values");
        // Else four values between them, then 0 and 255.
        const uint8_t narrow[8] = { 100, 200, 120, 140, 160, 180, 0, 255 };
        out = Decoded(RenderFormat::BC4_UNORM, ValueBlock(100, 200, Counting), 4, 4, 4);
        same = true;
        for (int i = 0; i < 16; i++)
            same &= out[i] == narrow[Counting[i]];
        Expect(same, "BC4, six values, 0 and 255");
    }

    void TestBc5()
    {
        std::vector<uint8_t> blocks = ValueBlock(10, 0, Zeros);
        const std::vector<uint8_t> green = ValueBlock(100, 200, Counting);
        blocks.insert(blocks.end(), green.begin(), green.end());
        const std::vector<uint8_t> out = Decoded(RenderFormat::BC5_UNORM, blocks, 4, 4, 8);
        Expect(out[0] == 10 && out[1] == 100 && out[2] == 10 && out[3] == 200, "BC5: red then green");
        Expect(out[6] == 10 && out[7] == 140, "BC5: the first row's last texel");
        Expect(out[14] == 10 && out[15] == 255, "BC5: the second row's last texel");
    }

    void TestColours()
    {
        // Pure red and pure blue ends, the four indices along the first row.
        const std::vector<uint8_t> opaque{ 0x00, 0xF8, 0x1F, 0x00, 0xE4, 0, 0, 0 };
        std::vector<uint8_t> out = Decoded(RenderFormat::BC1_UNORM, opaque, 4, 4, 16);
        Expect(out[0] == 255 && out[1] == 0 && out[2] == 0 && out[3] == 255, "BC1: the first end");
        Expect(out[4] == 0 && out[6] == 255 && out[7] == 255, "BC1: the second end");
        Expect(out[8] == 170 && out[10] == 85 && out[12] == 85 && out[14] == 170, "BC1: two thirds, one third");
        // The ends the other way round: the last index is transparent black.
        const std::vector<uint8_t> holes{ 0x1F, 0x00, 0x00, 0xF8, 0xE4, 0, 0, 0 };
        out = Decoded(RenderFormat::BC1_UNORM, holes, 4, 4, 16);
        Expect(out[8] == 127 && out[10] == 127 && out[11] == 255, "BC1 with holes: the middle colour");
        Expect(out[12] == 0 && out[14] == 0 && out[15] == 0, "BC1 with holes: transparent black");

        std::vector<uint8_t> bc2{ 0x21, 0, 0, 0, 0, 0, 0, 0xF0 };
        bc2.insert(bc2.end(), opaque.begin(), opaque.end());
        out = Decoded(RenderFormat::BC2_UNORM, bc2, 4, 4, 16);
        Expect(out[0] == 255 && out[3] == 17 && out[7] == 34 && out[63] == 255, "BC2: four bits of alpha a texel");

        std::vector<uint8_t> bc3 = ValueBlock(100, 200, Counting);
        bc3.insert(bc3.end(), holes.begin(), holes.end());
        out = Decoded(RenderFormat::BC3_UNORM, bc3, 4, 4, 16);
        Expect(out[3] == 100 && out[7] == 200 && out[11] == 120, "BC3: its alpha block");
        Expect(out[12] == 170 && out[14] == 85, "BC3: always four colours, whatever the ends' order");
    }

    // Levels smaller than a block, sizes that are not whole blocks, rows further apart than their texels.
    void TestSizes()
    {
        const std::vector<uint8_t> block = ValueBlock(100, 200, Counting);
        const std::vector<uint8_t> small = Decoded(RenderFormat::BC4_UNORM, block, 2, 2, 5);
        const std::vector<uint8_t> expected{ 100, 200, 0xEE, 0xEE, 0xEE, 160, 180, 0xEE, 0xEE, 0xEE };
        Expect(small == expected, "a 2x2 level: the block's corner, nothing past it");
        Expect(Decoded(RenderFormat::BC4_UNORM, block, 1, 1, 1) == std::vector<uint8_t>{ 100 }, "a 1x1 level");

        constexpr uint32_t Width = 102, Height = 59, Pitch = 512, Across = (Width + 3) / 4, Down = (Height + 3) / 4;
        std::vector<uint8_t> blocks;
        for (uint32_t i = 0; i < Across * Down; i++)
        {
            const std::vector<uint8_t> flat = ValueBlock(uint8_t(i % 251), 0, Zeros);
            blocks.insert(blocks.end(), flat.begin(), flat.end());
        }
        const std::vector<uint8_t> out = Decoded(RenderFormat::BC4_UNORM, blocks, Width, Height, Pitch);
        bool texels = true, padding = true;
        for (uint32_t y = 0; y < Height; y++)
            for (uint32_t x = 0; x < Pitch; x++)
                if (x < Width)
                    texels &= out[y * Pitch + x] == (y / 4 * Across + x / 4) % 251;
                else
                    padding &= out[y * Pitch + x] == 0xEE;
        Expect(texels, "102x59: every texel from its own block");
        Expect(padding, "102x59: nothing written between the rows");
    }
}

int main()
{
    TestHeld();
    TestBc4();
    TestBc5();
    TestColours();
    TestSizes();
    if (g_failures == 0)
        printf("ArkeyanBlockTexturesTest: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
