#include "gpu.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
    using namespace ctr::pica;
    unsigned checks = 0, failures = 0;
    void Expect(bool condition, const char* message)
    {
        ++checks;
        if (!condition)
        {
            ++failures;
            std::printf("FAIL %s\n", message);
        }
    }
    bool Near(float a, float b) { return std::abs(a - b) < 0.0001f; }
    constexpr uint32_t Base = 0x20000000;
    constexpr uint32_t Identity = 15 | (0x1b << 5) | (0x1b << 14) | (0x1b << 23);
    uint32_t F24(float f)
    {
        const uint32_t bits = std::bit_cast<uint32_t>(f);
        if (f == 0)
            return 0;
        return ((bits >> 8) & 0x800000) | ((((bits >> 23) & 255) - 64) << 16) | ((bits >> 7) & 65535);
    }
    struct Fixture
    {
        std::vector<uint8_t> memory = std::vector<uint8_t>(1 << 20);
        Gpu gpu{ [this](uint32_t address, size_t size) -> uint8_t* {
            if (address < Base || uint64_t(address - Base) + size > memory.size())
                return nullptr;
            return memory.data() + (address - Base);
        } };
        std::vector<uint32_t> commands;
        void Write(unsigned reg, uint32_t value, unsigned mask = 15)
        {
            commands.insert(commands.end(), { value, reg | (mask << 16) });
        }
        void Run()
        {
            std::memcpy(memory.data(), commands.data(), commands.size() * 4);
            gpu.RunCommandList(Base, uint32_t(commands.size() * 4));
            commands.clear();
        }
        void Setup()
        {
            Write(0x11e, 8 | (7 << 12) | (1 << 24));
            Write(0x117, 0);
            Write(0x116, 3);
            Write(0x11d, (Base + 0x10000) / 8);
            Write(0x11c, (Base + 0x20000) / 8);
            Write(0x41, F24(4));
            Write(0x43, F24(4));
            Write(0x4d, F24(-1));
            Write(0x6d, 1);
            Write(0x107, 0xf00);
            Write(0x112, 15);
            Write(0x113, 15);
            Write(0x114, 3);
            Write(0x115, 3);
            Write(0x102, 3);
            Write(0x8f, 0);
            Write(0x242, 2);
            Write(0x2ba, 0);
            Write(0x2bb, 0x76543210);
            Write(0x2bc, 0xfedcba98);
            Write(0x2bd, 7);
            Write(0x50, 0x03020100);
            Write(0x51, 0x0b0a0908);
            Write(0x52, 0x1f1f0d0c);
            Write(0x2d5, 0);
            Write(0x2d6, Identity);
            Write(0x2cb, 0);
            Write(0x2cc, (0x13u << 26) | (0 << 21) | (0 << 12));
            Write(0x2cc, (0x13u << 26) | (1 << 21) | (1 << 12));
            Write(0x2cc, (0x13u << 26) | (2 << 21) | (2 << 12));
            Write(0x2cc, 0x22u << 26);
            for (unsigned stage = 0; stage < 6; ++stage)
            {
                const unsigned r = stage < 4 ? 0xc0 + stage * 8 : 0xf0 + (stage - 4) * 8;
                Write(r, 0x000f000f);
                Write(r + 1, 0);
                Write(r + 2, 0);
            }
            Write(0xc0, 0);
            Write(0x200, (Base + 0x30000) / 8);
            Write(0x201, 0xfff);
            Write(0x202, 2u << 28);
            Write(0x203, 0);
            Write(0x204, 0x210);
            Write(0x205, (48 << 16) | (3u << 28));
            Write(0x228, 3);
            const float vertices[3][12] = { { -1, -1, -0.5f, 1, 1, 0, 0, 1, 0, 0, 0, 1 },
                { 1, -1, -0.5f, 1, 1, 0, 0, 1, 1, 0, 0, 1 }, { -1, 1, -0.5f, 1, 1, 0, 0, 1, 0, 1, 0, 1 } };
            std::memcpy(memory.data() + 0x30000, vertices, sizeof(vertices));
        }
        // The pixel at window (x, y), y up: the buffer's row 7 - y.
        Colour Pixel(unsigned x, unsigned y)
        {
            return DecodeColour(memory.data() + 0x10000 + Morton(x, 7 - y, 8) * 4, 0);
        }
    };
    void Commands()
    {
        Fixture f;
        f.Write(0x30, 0xaabbccdd);
        f.Write(0x30, 0x11223344, 5);
        f.commands.insert(f.commands.end(), { 0x55, 0x80000000u | (2 << 20) | (15 << 16) | 0x20, 0x66, 0x77 });
        f.Run();
        Expect(f.gpu.Register(0x30) == 0xaa22cc44, "command byte masks");
        Expect(f.gpu.Register(0x20) == 0x55 && f.gpu.Register(0x21) == 0x66 && f.gpu.Register(0x22) == 0x77,
            "consecutive parameters");
        f.commands = { 1, (3 << 20) | (15 << 16) | 0x10 };
        f.Run();
        Expect(f.gpu.Faults() == 1, "truncated command rejected");
        f.gpu.RunCommandList(Base + 1, 8);
        Expect(f.gpu.Faults() == 2, "unaligned list rejected");
        f.gpu.RunCommandList(0, 8);
        Expect(f.gpu.Faults() == 3, "unmapped list rejected");
        for (unsigned channel = 0; channel < 2; ++channel)
        {
            // A list that hands over to another through a command buffer channel, as a game's material lists do.
            Fixture jump;
            jump.Write(0x238 + channel, 3);
            jump.Write(0x23a + channel, (Base + 0x100) >> 3);
            jump.Write(0x23c + channel, 1);
            jump.Write(0x30, 0xdead);
            const uint32_t next[] = { 0xbeef, 0xf0031, 7, 0xf0032, 0, 0xf0010 };
            std::memcpy(jump.memory.data() + 0x100, next, sizeof(next));
            jump.Run();
            Expect(jump.gpu.Register(0x31) == 0xbeef && jump.gpu.Register(0x32) == 7 && jump.gpu.Register(0x30) == 0,
                "command buffer jump");
        }
        Fixture loop;
        loop.Write(0x238, 3);
        loop.Write(0x23a, Base >> 3);
        loop.Write(0x23c, 1);
        loop.Run();
        Expect(loop.gpu.Faults() == 1, "command buffer jumping forever stopped");
    }
    void Formats()
    {
        Expect(Float24(0x3f0000) == 1 && Float24(0xbf0000) == -1, "float24 signs");
        Expect(Float24(1) > 0 && Float24(0) == 0 && std::isinf(Float24(0x7f0000)), "float24 special values");
        bool seen[64]{};
        for (unsigned y = 0; y < 8; ++y)
            for (unsigned x = 0; x < 8; ++x)
                seen[Morton(x, y, 8)] = true;
        Expect(std::all_of(std::begin(seen), std::end(seen), [](bool v) { return v; }), "Morton tile bijection");
        Expect(Morton(8, 0, 16) == 64 && Morton(0, 8, 16) == 128, "Morton tile rows");
        const Colour expected[14] = { { 255, 0, 0, 255 }, { 255, 0, 0, 255 }, { 255, 0, 0, 255 }, { 255, 0, 0, 255 },
            { 255, 0, 0, 255 }, { 85, 85, 85, 170 }, { 85, 170, 0, 255 }, { 85, 85, 85, 255 }, { 255, 255, 255, 85 },
            { 85, 85, 85, 170 }, { 85, 85, 85, 255 }, { 255, 255, 255, 85 }, { 2, 2, 2, 255 }, { 2, 2, 2, 85 } };
        for (unsigned format = 0; format < 14; ++format)
        {
            std::array<uint8_t, 256> data{};
            static constexpr uint8_t packed[5][4] = { { 255, 0, 0, 255 }, { 0, 0, 255, 0 }, { 1, 248, 0, 0 },
                { 0, 248, 0, 0 }, { 15, 240, 0, 0 } };
            if (format < 5)
                std::copy_n(packed[format], 4, data.data());
            if (format == 5 || format == 6)
            {
                data[0] = 170;
                data[1] = 85;
            }
            if (format == 7 || format == 8)
                data[0] = 85;
            if (format == 9)
                data[0] = 0x5a;
            if (format == 10 || format == 11 || format == 13)
                data[0] = 5;
            Colour actual{};
            Expect(DecodeTexel(data.data(), data.size(), 8, 8, format, 0, 0, actual) && actual == expected[format],
                "texture format hand bytes");
            Expect(!DecodeTexel(data.data(), 0, 8, 8, format, 0, 0, actual), "texture truncated input");
        }
        // The whole texture at once, as texel by texel.
        std::vector<uint8_t> noise(24 * 16 * 4);
        for (size_t i = 0; i < noise.size(); ++i)
            noise[i] = uint8_t((i * 2654435761u) >> 13);
        for (unsigned format = 0; format < 14; ++format)
        {
            std::vector<Colour> all(20 * 16);
            DecodeTexture(noise.data(), 20, 16, format, all.data());
            bool same = TextureSize(20, 16, format) <= noise.size();
            for (unsigned y = 0; y < 16; ++y)
                for (unsigned x = 0; x < 20; ++x)
                {
                    Colour one{};
                    same &=
                        DecodeTexel(noise.data(), noise.size(), 20, 16, format, x, y, one) && one == all[y * 20 + x];
                }
            Expect(same, "a whole texture decodes as its texels do");
        }
        for (unsigned format = 0; format < 5; ++format)
        {
            uint8_t bytes[4]{};
            EncodeColour(bytes, format, { 255, 255, 255, 255 });
            Expect(DecodeColour(bytes, format) == Colour{ 255, 255, 255, 255 }, "colour encode round trip");
        }
    }
    bool Run(Shader& s, const std::array<Vec, 16>& in, std::array<Vec, 16>& out)
    {
        Shader::Batch batch;
        s.Prepare(0);
        for (unsigned row = 0; row < 64; ++row)
        {
            batch.rows[row].fill(0);
            batch.rows[row][0] = in[row / 4][row % 4];
        }
        const bool ran = s.Run(batch, 1) == 1;
        for (unsigned row = 0; row < 64 && ran; ++row)
            out[row / 4][row % 4] = batch.rows[Shader::Results + row][0];
        return ran;
    }
    void Shaders()
    {
        Shader s;
        s.SetDescriptor(0, Identity);
        std::array<Vec, 16> in{}, out{};
        in[0] = { 2, 3, 4, 5 };
        in[1] = { 3, 2, 1, 4 };
        in[2] = { 1, 1, 1, 1 };
        struct Case
        {
            unsigned op;
            Vec expected;
        };
        const Case cases[] = { { 0, { 5, 5, 5, 9 } }, { 1, { 16, 16, 16, 16 } }, { 2, { 36, 36, 36, 36 } },
            { 3, { 20, 20, 20, 20 } }, { 4, { 1, 6, 4, 4 } }, { 5, { 4, 4, 4, 4 } }, { 6, { 1, 1, 1, 1 } },
            { 7, { 2, 3, 0, 5 } }, { 8, { 6, 6, 4, 20 } }, { 9, { 0, 1, 1, 1 } }, { 10, { 1, 0, 0, 0 } },
            { 11, { 2, 3, 4, 5 } }, { 12, { 3, 3, 4, 5 } }, { 13, { 2, 2, 1, 4 } }, { 14, { 0.5f, 0.5f, 0.5f, 0.5f } },
            { 15, { 1 / std::sqrt(2.0f), 1 / std::sqrt(2.0f), 1 / std::sqrt(2.0f), 1 / std::sqrt(2.0f) } },
            { 19, { 2, 3, 4, 5 } } };
        for (const auto& item : cases)
        {
            s.SetCode(0, (item.op << 26) | (1 << 7));
            s.SetCode(1, 0x22u << 26);
            bool good = Run(s, in, out);
            for (unsigned i = 0; i < 4; ++i)
                good &= Near(out[0][i], item.expected[i]);
            Expect(good, "shader arithmetic opcode");
        }
        for (unsigned op = 0x18; op <= 0x1b; ++op)
        {
            s.SetCode(0, (op << 26) | (1 << 7));
            s.SetCode(1, 0x22u << 26);
            Expect(Run(s, in, out), "inverted shader opcode");
        }
        for (unsigned op : { 0x30u, 0x38u })
        {
            s.SetCode(0, (op << 26) | (1 << (op == 0x30 ? 12 : 10)) | (2 << 5));
            s.SetCode(1, 0x22u << 26);
            Expect(Run(s, in, out) && out[0] == Vec{ 7, 7, 5, 21 }, "MAD and MADI");
        }
        s.SetCode(0, (0x24u << 26) | (4 << 10) | 1);
        s.SetCode(1, 0x22u << 26);
        s.SetCode(4, (0x13u << 26));
        Expect(Run(s, in, out) && out[0] == in[0], "shader CALL return");
        s.booleans = 1;
        s.SetCode(0, (0x27u << 26) | (2 << 10) | 1);
        s.SetCode(1, (0x13u << 26));
        s.SetCode(2, (0x13u << 26) | (1 << 12));
        s.SetCode(3, 0x22u << 26);
        Expect(Run(s, in, out) && out[0] == in[0], "shader IF true skips else");
        s.booleans = 0;
        Expect(Run(s, in, out) && out[0] == in[1], "shader IF false executes else");
        s.integers[0] = { 2, 0, 1, 0 };
        s.SetCode(0, (0x29u << 26) | (2 << 10));
        s.SetCode(1, (0u << 26) | (16 << 21) | (16 << 12) | (2 << 7));
        s.SetCode(2, 0x21u << 26);
        s.SetCode(3, (0x13u << 26) | (16 << 12));
        s.SetCode(4, 0x22u << 26);
        Expect(Run(s, in, out) && out[0] == Vec{ 3, 3, 3, 3 }, "shader LOOP iterations");
        s.SetCode(0, (0x2du << 26) | 1);
        s.booleans = 0;
        Expect(!Run(s, in, out), "shader execution budget");
        s.SetCode(0, (0x12u << 26));
        s.SetCode(1, (0x13u << 26) | (1 << 19) | (32 << 12));
        s.SetCode(2, 0x22u << 26);
        s.floats[2] = { 9, 8, 7, 6 };
        Expect(Run(s, in, out) && out[0] == s.floats[2], "MOVA indexed uniform");
        s.SetCode(0, (0x2eu << 26) | (2 << 24) | (1 << 7));
        s.SetCode(1, (0x2cu << 26) | (1 << 25) | (2 << 22) | (4 << 10));
        s.SetCode(2, 0x22u << 26);
        s.SetCode(4, (0x13u << 26));
        s.SetCode(5, 0x22u << 26);
        Expect(Run(s, in, out) && out[0] == in[0], "CMP and conditional jump");
    }
    void PassingStages()
    {
        auto registers = std::make_unique<Registers>();
        uint32_t* const stage = &(*registers)[StageRegister(1)];
        auto set = [&](uint32_t sources, uint32_t operands, uint32_t functions, uint32_t constant, uint32_t scales) {
            const uint32_t values[] = { sources, operands, functions, constant, scales };
            std::copy(std::begin(values), std::end(values), stage);
            return StagePasses(*registers, 1);
        };
        Expect(set(0x0fff0fff, 0, 0, 0, 0), "a stage left unused passes");
        Expect(!StagePasses(*registers, 0), "the first never does");
        Expect(set(0x0fff0efe, 0x200, 4, 0x00ffffff, 0), "a tint by no alpha passes");
        Expect(!set(0x0fff0efe, 0x200, 4, 0x01ffffff, 0), "a tint by some does not");
        Expect(!set(0x0fff0efe, 0x000, 4, 0x00ffffff, 0), "nor a mix by the constant's colour");
        Expect(!set(0x0fff0fff, 0, 0, 0, 1) && !set(0x0ff30fff, 0, 0, 0, 0), "nor a scale, nor another alpha");
        Expect(set(0x0fff0fe1, 2, 8, 0xffffffff, 0), "a light added while the lights are off passes");
        (*registers)[0x8f] = 1;
        Expect(!set(0x0fff0fe1, 2, 8, 0xffffffff, 0), "and does not while they are on");
    }
    void PlainStages()
    {
        // Sources: the interpolated colour 0, the textures 3 to 5, the constant 14; the colour's in the low half.
        const auto product = Plain(0x00030003, 0, 0x00010001);
        Expect(product && product->images == 1 && product->unit[0] == 0, "a plain stage on the first texture");
        const auto modulate = Plain(0x00040004, 0, 0x00010001);
        Expect(
            modulate && modulate->unit[0] == 1 && modulate->operands == 0x001001, "texture 1 times the vertex colour");
        const auto mixed = Plain(0x000e0053, 0, 0x00000000);
        Expect(mixed && mixed->images == 1 && mixed->operands == 0x002001, "a texture's colour with a constant alpha");
        const auto black = Plain(0x0000000c, 0, 0);
        Expect(
            black && black->images == 0 && black->operands == PlainZero, "a source the console does not have is black");
        const auto two = Plain(0x00030043, 0, 0x00000001);
        Expect(two && two->images == 2 && two->unit[1] == 1 && two->operands == 0x001051, "two textures are plain");
        Expect(!Plain(0x00000543, 0, 9), "three are not");
        Expect(!Plain(0x00000001, 0, 0) && !Plain(0x0000000f, 0, 0), "nor the lights and the stage before");
        Expect(!Plain(0x00000003, 1, 0) && !Plain(0x00000003, 1 << 12, 0), "nor a part of a colour");
        Expect(Plain(0x00000003, 1 << 4, 0).has_value(), "an operand the function does not read does not count");
        Expect(!Plain(0x00000003, 0, 6) && !Plain(0x00000003, 0, 7 << 16), "nor the dot products");

        if (!product)
            return; // said above
        PlainStage tinted = *product;
        Expect(tinted.Multiply(0x0fff0ffe, 0, 1) && tinted.factors == (PlainConstant | PlainOne << 4),
            "a second stage multiplies the colour by its constant");
        Expect(tinted.Multiply(0x000f004f, 0, 0x00010001) && tinted.products == 2 && tinted.unit[1] == 1 &&
                   tinted.factors >> 8 == PlainSecond,
            "a third by another texture, the alpha by the vertex's");
        Expect(tinted.Multiply(0x0fff0fff, 0, 0) && !tinted.Multiply(0x0fff0fff, 0, 0), "three products, no more");
        PlainStage other = *product;
        Expect(!other.Multiply(0x0fff0fef, 0x10, 1) && !other.Multiply(0x0fff0fef, 0, 2), "not by a part, nor a sum");
    }
    void Transfers()
    {
        Fixture f;
        for (unsigned bytes = 2; bytes <= 4; ++bytes)
        {
            f.gpu.MemoryFill(Base + 0x4000, Base + 0x4065, 0x12345678, bytes == 4 ? 512 : bytes == 3 ? 256 : 0);
            bool good = true;
            for (unsigned i = 0; i < 101; ++i)
                good &= f.memory[0x4000 + i] == uint8_t(0x12345678 >> ((i % bytes) * 8));
            Expect(good, "fill repeating pattern and tail");
        }
        for (unsigned format = 0; format < 5; ++format)
        {
            for (unsigned i = 0; i < 64; ++i)
                EncodeColour(f.memory.data() + 0x5000 + i * 4, 0, { uint8_t(i * 4), 0, 255, 255 });
            f.gpu.DisplayTransfer(Base + 0x5000, Base + 0x6000, 8 | (8 << 16), 8 | (8 << 16), 2 | (format << 12));
            f.gpu.DisplayTransfer(Base + 0x6000, Base + 0x7000, 8 | (8 << 16), 8 | (8 << 16), format << 8);
            bool good = true;
            for (unsigned i = 0; i < 64; ++i)
            {
                uint8_t encoded[4]{};
                EncodeColour(encoded, format, { uint8_t(i * 4), 0, 255, 255 });
                good &= DecodeColour(f.memory.data() + 0x7000 + i * 4, 0) == DecodeColour(encoded, format);
            }
            Expect(good, "linear tiled conversion round trip");
        }
        f.gpu.DisplayTransfer(Base + 0x5000, Base + 0x8000, 8 | (8 << 16), 8 | (8 << 16), 2 | (2 << 24));
        Expect(DecodeColour(f.memory.data() + 0x8000, 0) == Colour{ 18, 0, 255, 255 }, "2x2 box downscale");
        for (unsigned i = 0; i < 64; ++i)
            f.memory[0x9000 + i] = uint8_t(i);
        f.gpu.TextureCopy(Base + 0x9000, Base + 0xa000, 32, 1 | (1 << 16), 1 | (2 << 16), 8);
        Expect(f.memory[0xa000 + 15] == 15 && f.memory[0xa000 + 48] == 32, "texture copy independent row gaps");
        for (unsigned y = 0; y < 3; ++y)
            for (unsigned x = 0; x < 4; ++x)
                EncodeColour(f.memory.data() + 0xb000 + x * 16 + (2 - y) * 4, 0, { uint8_t(x), uint8_t(y), 0, 255 });
        uint32_t upright[12]{};
        Expect(
            f.gpu.DecodeScreen(Base + 0xb000, 0, 16, 4, 3, upright) && upright[11] == 0xff000203, "rotated LCD stride");
        Expect(!f.gpu.DecodeScreen(Base, 0, 4, 4, 3, upright), "LCD rejects short stride");
        const uint64_t before = f.gpu.Faults();
        f.gpu.DisplayTransfer(Base, Base + 0x1000, 0, 0, 0);
        Expect(f.gpu.Faults() == before + 1, "transfer invalid dimensions");
    }
    void Drawing()
    {
        Fixture f;
        f.Setup();
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.gpu.Faults() == 0 && f.gpu.Draws() == 1, "draw command executes shader");
        Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 255 } && f.Pixel(7, 7) == Colour{}, "flat triangle tiled pixels");
        f.Write(0x80, 1);
        f.Write(0x82, 8 | (8 << 16));
        f.Write(0x85, (Base + 0x40000) / 8);
        f.Write(0x8e, 0);
        for (unsigned i = 0; i < 64; ++i)
            EncodeColour(f.memory.data() + 0x40000 + i * 4, 0, { 0, 255, 0, 255 });
        f.Write(0xc0, 0x00030003);
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.Pixel(1, 1) == Colour{ 0, 255, 0, 255 }, "textured triangle");
        f.Write(0xc0, 0);
        f.Write(0x104, 1 | (4 << 4) | (255 << 8));
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.Pixel(1, 1) == Colour{ 0, 255, 0, 255 }, "alpha rejection");
        f.Write(0x104, 0);
        f.Write(0x107, 0x1f01 | (4 << 4));
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.Pixel(1, 1) == Colour{ 0, 255, 0, 255 }, "depth rejection");
        f.Write(0x107, 0x1f01 | (1 << 4));
        f.Write(0x105, 1 | (1 << 4) | (255 << 8) | (42 << 16) | (255u << 24));
        f.Write(0x106, 2 << 8);
        f.Write(0x22e, 1);
        f.Run();
        const unsigned dp = 0x20000 + Morton(1, 1, 8) * 4;
        Expect(f.memory[dp + 3] == 42 && f.memory[dp] == 255 && f.memory[dp + 2] == 127, "depth and stencil write");
        f.Write(0x105, 0);
        f.Write(0x107, 0x200);
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 255 }, "colour write masks");
        f.Write(0x107, 0xf00);
        f.Write(0x100, 1 << 8);
        f.Write(0x101, (1 << 16) | (1 << 20) | (1 << 24));
        f.Write(0xc0, 0x000e000e);
        f.Write(0xc3, 0xff00ff00);
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.Pixel(1, 1) == Colour{ 255, 255, 0, 255 }, "additive blend");
        f.Write(0x100, 0);
        f.Write(0x102, 11);
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 0 }, "logic XOR");
        f.Write(0x102, 3);
        f.Write(0x65, 3);
        f.Write(0x66, 4 | (4 << 16));
        f.Write(0x67, 7 | (7 << 16));
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 0 }, "scissor keeps outside unchanged");
    }
}
namespace
{
    void Pack(Fixture& f, unsigned reg, Vec value)
    {
        uint32_t v[4];
        for (unsigned i = 0; i < 4; ++i)
            v[i] = F24(value[i]);
        f.Write(reg, v[3] << 8 | v[2] >> 16);
        f.Write(reg + 1, v[2] << 16 | v[1] >> 8);
        f.Write(reg + 2, v[1] << 24 | v[0]);
    }
    void Inputs()
    {
        for (unsigned type = 0; type < 4; ++type)
        {
            Fixture f;
            f.Setup();
            f.Write(0x201, 0xf | ((type | 12) << 4) | 0xf00);
            f.Write(0x205, (48 << 16) | (3u << 28));
            for (unsigned n = 0; n < 3; ++n)
            {
                uint8_t* p = f.memory.data() + 0x30000 + n * 48 + 16;
                if (type < 2)
                {
                    p[0] = 1;
                    p[1] = 0;
                    p[2] = 0;
                    p[3] = 1;
                    std::memmove(p + 4, p + 16, 16);
                }
                if (type == 2)
                {
                    uint16_t c[4] = { 1, 0, 0, 1 };
                    std::memcpy(p, c, 8);
                    std::memmove(p + 8, p + 16, 16);
                }
            }
            f.Write(0x22e, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 255 }, "all attribute component types");
        }
        for (unsigned indexBytes = 1; indexBytes <= 2; ++indexBytes)
        {
            Fixture f;
            f.Setup();
            uint8_t* indices = f.memory.data() + 0x31000;
            if (indexBytes == 1)
            {
                indices[0] = 0;
                indices[1] = 1;
                indices[2] = 2;
            }
            else
            {
                indices[0] = 0;
                indices[2] = 1;
                indices[4] = 2;
            }
            f.Write(0x227, 0x1000 | (indexBytes == 2 ? 0x80000000u : 0));
            f.Write(0x22f, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 255 }, "index buffer widths");
        }
        {
            // The shaded vertices an indexed draw keeps are its own: the next draw reads the buffer again.
            Fixture f;
            f.Setup();
            uint8_t* indices = f.memory.data() + 0x31000;
            indices[0] = 0, indices[1] = 1, indices[2] = 2, indices[3] = 2, indices[4] = 1, indices[5] = 0;
            f.Write(0x228, 6);
            f.Write(0x227, 0x1000);
            f.Write(0x22f, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 255 }, "indexed draw reusing its vertices");
            for (unsigned n = 0; n < 3; ++n)
            {
                const float blue[4] = { 0, 0, 1, 1 };
                std::memcpy(f.memory.data() + 0x30000 + n * 48 + 16, blue, sizeof(blue));
            }
            f.Write(0x22f, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ 0, 0, 255, 255 }, "the next draw shades its vertices again");
        }
        {
            // 363 vertices: shaded on several threads, then assembled in order.
            Fixture f;
            f.Setup();
            const float red[3][12] = { { -1, -1, -0.5f, 1, 1, 0, 0, 1, 0, 0, 0, 1 },
                { 1, -1, -0.5f, 1, 1, 0, 0, 1, 1, 0, 0, 1 }, { -1, 1, -0.5f, 1, 1, 0, 0, 1, 0, 1, 0, 1 } };
            for (unsigned n = 0; n < 128; ++n)
                std::memcpy(f.memory.data() + 0x30000 + n * sizeof(red), red, sizeof(red));
            // The last triangle blue: drawn last, it must stay on top.
            for (unsigned n = 360; n < 363; ++n)
            {
                const float blue[4] = { 0, 0, 1, 1 };
                std::memcpy(f.memory.data() + 0x30000 + n * 48 + 16, blue, sizeof(blue));
            }
            f.Write(0x228, 363);
            f.Write(0x22e, 1);
            f.Run();
            Expect(f.gpu.Faults() == 0 && f.Pixel(1, 1) == Colour{ 0, 0, 255, 255 }, "large draw shaded in parallel");
        }
        {
            // 64 x 64: bands of rows on several threads, every row drawn.
            Fixture f;
            f.Setup();
            f.Write(0x11e, 64 | (63 << 12) | (1 << 24));
            f.Write(0x41, F24(32));
            f.Write(0x43, F24(32));
            const float quad[3][12] = { { -1, -1, -0.5f, 1, 1, 0, 0, 1, 0, 0, 0, 1 },
                { 3, -1, -0.5f, 1, 1, 0, 0, 1, 1, 0, 0, 1 }, { -1, 3, -0.5f, 1, 1, 0, 0, 1, 0, 1, 0, 1 } };
            std::memcpy(f.memory.data() + 0x30000, quad, sizeof(quad));
            f.Write(0x22e, 1);
            f.Run();
            unsigned drawn = 0;
            for (unsigned y = 0; y < 64; ++y)
                for (unsigned x = 0; x < 64; ++x)
                    drawn +=
                        DecodeColour(f.memory.data() + 0x10000 + Morton(x, y, 64) * 4, 0) == Colour{ 255, 0, 0, 255 };
            Expect(drawn == 64 * 64, "large target drawn in every band");
        }
        for (unsigned mode = 0; mode < 3; ++mode)
        {
            Fixture f;
            f.Setup();
            f.Write(0x25e, mode << 8);
            f.Write(0x22e, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 255 }, "triangles strips fans");
        }
        Fixture fixed;
        fixed.Setup();
        fixed.Write(0x204, 0x20);
        fixed.Write(0x205, (48 << 16) | (2u << 28));
        fixed.Write(0x202, (2u << 28) | (1 << 17));
        fixed.Write(0x232, 1);
        Pack(fixed, 0x233, { 0, 0, 1, 1 });
        fixed.Write(0x22e, 1);
        fixed.Run();
        Expect(fixed.Pixel(1, 1) == Colour{ 0, 0, 255, 255 }, "packed fixed attribute");
        Fixture immediate;
        immediate.Setup();
        immediate.Write(0x242, 2);
        immediate.Write(0x25f, 1);
        immediate.Write(0x232, 15);
        for (unsigned n = 0; n < 3; ++n)
        {
            Pack(immediate, 0x233, { n == 1 ? 1.0f : -1.0f, n == 2 ? 1.0f : -1.0f, -0.5f, 1 });
            Pack(immediate, 0x233, { 0, 0, 1, 1 });
            Pack(immediate, 0x233, { 0, 0, 0, 1 });
        }
        immediate.Run();
        Expect(immediate.Pixel(1, 1) == Colour{ 0, 0, 255, 255 }, "immediate vertex submission");
        for (unsigned format = 0; format < 2; ++format)
        {
            Fixture f;
            f.Setup();
            f.Write(0x2cb, 1);
            f.Write(0x2cc, (0x13u << 26) | (1 << 21) | (32 << 12));
            f.Write(0x2c0, format ? 0x80000000u : 0);
            if (format)
                for (float c : { 1.0f, 0.0f, 1.0f, 0.0f })
                    f.Write(0x2c1, std::bit_cast<uint32_t>(c));
            else
                Pack(f, 0x2c1, { 0, 1, 0, 1 });
            f.Write(0x22e, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ 0, 255, 0, 255 }, "float24 and float32 uniform upload");
        }
        {
            // The words as the hardware takes them: w and the top of z first, the bottom of y and x last.
            Fixture f;
            f.Setup();
            f.Write(0x2cb, 1);
            f.Write(0x2cc, (0x13u << 26) | (1 << 21) | (32 << 12));
            f.Write(0x2c0, 0);
            f.Write(0x2c1, 0x3F000000);
            f.Write(0x2c2, 0);
            f.Write(0x2c3, 0x3F0000);
            f.Write(0x22e, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ 255, 0, 0, 255 }, "float24 uniform words in the hardware's order");
        }
        Fixture sparse;
        sparse.Setup();
        sparse.Write(0x2cb, 1);
        sparse.Write(0x2cc, (0x13u << 26) | (4 << 21) | (1 << 12));
        sparse.Write(0x2bd, 0x11);
        sparse.Write(0x22e, 1);
        sparse.Run();
        Expect(sparse.Pixel(1, 1) == Colour{ 255, 0, 0, 255 }, "sparse output map");
        Fixture clipped;
        clipped.Setup();
        float z = 1;
        std::memcpy(clipped.memory.data() + 0x30000 + 8, &z, 4);
        clipped.Write(0x22e, 1);
        clipped.Run();
        Expect(clipped.Pixel(0, 0) == Colour{} && clipped.Pixel(5, 0) == Colour{ 255, 0, 0, 255 },
            "near plane clips triangle");
        Fixture culled;
        culled.Setup();
        culled.Write(0x40, 1);
        culled.Write(0x22e, 1);
        culled.Run();
        Expect(culled.Pixel(1, 1) == Colour{}, "front face culling");
        Fixture invalid;
        invalid.Setup();
        invalid.Write(0x203, 0x8000000);
        invalid.Write(0x22e, 1);
        invalid.Run();
        Expect(invalid.gpu.Faults() == 1 && invalid.Pixel(1, 1) == Colour{}, "unmapped attribute buffer");
        Fixture unread;
        unread.Setup();
        unread.Write(0x206, 0x8000000);
        unread.Write(0x207, 3);
        unread.Write(0x208, (16 << 16) | (1u << 28));
        unread.Write(0x22e, 1);
        unread.Run();
        Expect(unread.gpu.Faults() == 1 && unread.Pixel(1, 1) == Colour{},
            "unmapped attribute buffer the program does not read");
        for (uint32_t format = 0; format < 16; ++format)
            for (const uint32_t past : { 0u, 1u })
            {
                Fixture edge; // three vertices up to the memory's last byte, or one byte past it
                edge.Setup();
                const uint32_t bytes = ((format >> 2) + 1) * ((format & 3) == 3 ? 4 : (format & 3) == 2 ? 2 : 1);
                edge.Write(0x201, format);
                edge.Write(0x203, uint32_t(edge.memory.size()) - 0x30000 - 3 * bytes + past);
                edge.Write(0x204, 0);
                edge.Write(0x205, (bytes << 16) | (1u << 28));
                edge.Write(0x22e, 1);
                edge.Run();
                Expect(edge.gpu.Faults() == past, "vertices at the end of the memory");
            }
    }
    void Flow()
    {
        Shader s;
        s.SetDescriptor(0, Identity);
        std::array<Vec, 16> in{}, out{};
        in[0] = { 2, 3, 4, 5 };
        in[1] = { 3, 2, 1, 4 };
        const Vec inverseExpected[] = { { 20, 20, 20, 20 }, { 1, 6, 4, 4 }, { 0, 1, 1, 1 }, { 1, 0, 0, 0 } };
        for (unsigned op = 0x18; op <= 0x1b; ++op)
        {
            s.SetCode(0, (op << 26) | (1 << 7));
            s.SetCode(1, 0x22u << 26);
            Expect(Run(s, in, out) && out[0] == inverseExpected[op - 0x18], "inverted arithmetic expected values");
        }
        for (unsigned op : { 0x25u, 0x26u })
            for (unsigned enabled = 0; enabled < 2; ++enabled)
            {
                s.booleans = uint16_t(enabled);
                s.SetCode(0, (op << 26) | (4 << 10) | 1 | (op == 0x25 ? ((enabled ? 0u : 1u) << 25) | (2 << 22) : 0));
                s.SetCode(1, 0x22u << 26);
                s.SetCode(4, 0x13u << 26);
                Expect(Run(s, in, out) && out[0] == (enabled ? in[0] : Vec{}), "CALLC CALLU both branches");
            }
        for (unsigned op : { 0x20u, 0x23u })
        {
            s.integers[0] = { 10, 0, 1, 0 };
            s.SetCode(0, (0x29u << 26) | (3 << 10));
            s.SetCode(1, (op << 26) | (2 << 22));
            s.SetCode(2, 0x13u << 26);
            s.SetCode(3, 0x21u << 26);
            s.SetCode(4, 0x22u << 26);
            Expect(Run(s, in, out) && out[0] == Vec{}, "BREAK BREAKC leave loop");
        }
        for (unsigned enabled = 0; enabled < 2; ++enabled)
        {
            s.SetCode(0, (0x28u << 26) | (3 << 10) | 1 | (enabled ? 0u : 1u) << 25 | (2 << 22));
            s.SetCode(1, 0x13u << 26);
            s.SetCode(2, 0x21u << 26);
            s.SetCode(3, (0x13u << 26) | (1 << 12));
            s.SetCode(4, 0x22u << 26);
            Expect(Run(s, in, out) && out[0] == (enabled ? in[0] : in[1]), "IFC both branches");
        }
        s.SetDescriptor(0, 8 | (0xff << 5) | (1 << 4));
        s.SetCode(0, 0x13u << 26);
        s.SetCode(1, 0x22u << 26);
        Expect(Run(s, in, out) && out[0] == Vec{ -5, 0, 0, 0 }, "swizzle negate destination mask");
        s.SetDescriptor(0, Identity);
        s.SetCode(0, (8u << 26) | (1 << 7));
        in[0].fill(0);
        in[1].fill(INFINITY);
        Expect(Run(s, in, out) && out[0] == Vec{}, "zero times infinity");
        s.SetCode(0, (2u << 26) | (1 << 7));
        in[0] = { 0, 1, 1, 1 };
        in[1] = { INFINITY, 2, 3, 4 };
        Expect(Run(s, in, out) && out[0] == Vec{ 9, 9, 9, 9 }, "nor in a sum of products");
    }
    // What a long session keeps.
    void Kept()
    {
        Shader s;
        s.SetCode(0, 0x22u << 26); // end
        for (uint32_t left = 0; left < Shader::MostPrograms * 2; ++left)
        {
            s.SetCode(8, left); // a longer program's end, never run
            s.Prepare(0);
        }
        Expect(s.Programs() <= Shader::MostPrograms, "the same program is not kept again for ever");

        // Two steps of the clock a list, from an odd one: no list ever sees a multiple of 256.
        uint64_t last = 0;
        unsigned sweeps = 0;
        for (uint64_t time = 1; time < 4096; time += 2)
            sweeps += SweepDue(time, last);
        Expect(sweeps == 15, "the textures no longer drawn are looked for whatever the clock's step");
    }
    // What a batch adds to one vertex: each has its own numbers, constants and branches.
    void Batches()
    {
        constexpr unsigned End = 0x22u << 26, Move = 0x13u << 26;
        Shader s;
        s.SetDescriptor(0, Identity);
        s.SetDescriptor(1, 15 | (0x6c << 5)); // y, z, w, x
        Shader::Batch batch;
        const auto run = [&](unsigned count) {
            s.Prepare(0);
            for (unsigned row = 0; row < 64; ++row)
                for (unsigned i = 0; i < Shader::Width; ++i)
                    batch.rows[row][i] = float(i) + float(row) / 64;
            return s.Run(batch, count);
        };
        const auto each = [&](unsigned count, auto expected) {
            bool good = true;
            for (unsigned i = 0; i < count; ++i)
                for (unsigned c = 0; c < 4; ++c)
                    good &= batch.rows[Shader::Results + c][i] == expected(float(i), i, c);
            return good;
        };
        // r0 = v0; r0 = r0.yzwx; o0 = r0
        s.SetCode(0, Move | (16 << 21));
        s.SetCode(1, Move | (16 << 21) | (16 << 12) | 1);
        s.SetCode(2, Move | (16 << 12));
        s.SetCode(3, End);
        for (const unsigned count : { 1u, 5u, Shader::Width })
            Expect(run(count) == (1u << count) - 1 &&
                       each(count, [](float x, unsigned, unsigned c) { return x + float((c + 1) % 4) / 64; }),
                "a register turned in place");
        // a0 = v0; o0 = c[a0.x + 1]
        for (unsigned i = 0; i < 96; ++i)
            s.floats[i].fill(float(i) * 10);
        s.SetCode(0, 0x12u << 26);
        s.SetCode(1, Move | (1 << 19) | (33 << 12));
        s.SetCode(2, End);
        Expect(run(16) == 0xffff && each(16, [](float x, unsigned, unsigned) { return (x + 1) * 10; }),
            "a constant for each vertex");
        s.SetCode(1, Move | (1 << 19) | (32 << 12) | (90 << 12));
        Expect(run(16) == 0xffff && each(16, [](float x, unsigned i, unsigned) { return i < 6 ? (x + 90) * 10 : 1; }),
            "ones past the last constant");
        // cmp v0.x < c0.x; if: o0 = c1, else: o0 = c2; the end is the same
        s.floats[0].fill(5);
        s.SetDescriptor(2, 15 | (0x1b << 5) | (0x1b << 14));
        s.SetCode(0, (0x2eu << 26) | (4 << 24) | (4 << 21) | (32 << 12) | 2);
        s.SetCode(1, (0x28u << 26) | (1 << 25) | (2 << 22) | (3 << 10) | 1);
        s.SetCode(2, Move | (33 << 12));
        s.SetCode(3, Move | (34 << 12));
        s.SetCode(4, End);
        Expect(run(16) == 0xffff && each(16, [](float, unsigned i, unsigned) { return i < 5 ? 10.0f : 20.0f; }),
            "vertices that part at a branch");
        // The same, with a break outside of a loop: the program fails for the vertices that take it.
        s.SetCode(1, (0x23u << 26) | (1 << 25) | (2 << 22));
        Expect(run(16) == 0xffe0, "some vertices fail alone");
        // Another program at the same place, then the first again.
        s.SetCode(1, End);
        Expect(run(2) == 3 && each(2, [](float, unsigned, unsigned) { return 0.0f; }), "no result is zeros");
    }
    void Combiners()
    {
        const int expected[10] = { 64, 32, 192, 64, 96, 0, 0, 0, 160, 96 };
        for (unsigned function = 0; function < 10; ++function)
        {
            Fixture f;
            f.Setup();
            f.Write(0xc0, 0x00e30e30);
            f.Write(0xc3, 0x80808080);
            f.Write(0xc2, function | (function << 16));
            f.Write(0x80, 1);
            f.Write(0x82, 8 | (8 << 16));
            f.Write(0x85, (Base + 0x40000) / 8);
            for (unsigned i = 0; i < 64; ++i)
                EncodeColour(f.memory.data() + 0x40000 + i * 4, 0, { 128, 128, 128, 128 });
            for (unsigned i = 0; i < 3; ++i)
            {
                const float c[4] = { 64.0f / 255, 64.0f / 255, 64.0f / 255, 64.0f / 255 };
                std::memcpy(f.memory.data() + 0x30000 + i * 48 + 16, c, 16);
            }
            f.Write(0x22e, 1);
            f.Run();
            Expect(std::abs(int(f.Pixel(1, 1)[0]) - expected[function]) <= 1, "combiner functions");
        }
        Fixture buffer;
        buffer.Setup();
        buffer.Write(0xc0, 0x000e000e);
        buffer.Write(0xc3, 0xff55aa33);
        buffer.Write(0xe0, (1 << 8) | (1 << 12));
        buffer.Write(0xfd, 0xff010203);
        buffer.Write(0xc8, 0x000d000d);
        buffer.Write(0x22e, 1);
        buffer.Run();
        Expect(buffer.Pixel(1, 1) == Colour{ 3, 2, 1, 255 }, "a stage reads the buffer the stage before left");
        buffer.Write(0xd0, 0x000d000d);
        buffer.Write(0x22e, 1);
        buffer.Run();
        Expect(buffer.Pixel(1, 1) == Colour{ 51, 170, 85, 255 }, "combiner buffer stage feedback");
        const unsigned expectedLogic[16] = { 0, 0x24, 0x81, 0xa5, 255, 0x5a, 0x3c, 0xc3, 0xdb, 0xbd, 0x42, 0x99, 0x66,
            0x18, 0xe7, 0x7e };
        for (unsigned operation = 0; operation < 16; ++operation)
        {
            Fixture f;
            f.Setup();
            f.Write(0xc0, 0x000e000e);
            f.Write(0xc3, 0xa5a5a5a5);
            f.Write(0x102, operation);
            std::fill_n(f.memory.data() + 0x10000, 256, uint8_t(0x3c));
            f.Write(0x22e, 1);
            f.Run();
            Expect(f.Pixel(1, 1) == Colour{ uint8_t(expectedLogic[operation]), uint8_t(expectedLogic[operation]),
                                        uint8_t(expectedLogic[operation]), uint8_t(expectedLogic[operation]) },
                "all logic operations");
        }
    }
}

namespace
{
    void Sampling()
    {
        // Texel (x, y) with t up: row 7 - y in memory.
        for (unsigned unit = 0; unit < 3; ++unit)
            for (unsigned mode = 0; mode < 4; ++mode)
            {
                Fixture f;
                f.Setup();
                const unsigned r = unit == 0 ? 0x81 : unit == 1 ? 0x91 : 0x99;
                const unsigned semantic = unit == 0 ? 12 : unit == 1 ? 14 : 22;
                f.Write(0x52, 0x1f1f0000u | (semantic + 1) << 8 | semantic);
                f.Write(0x80, 1 << unit);
                f.Write(r, 0xff0000ff);
                f.Write(r + 1, 8 | (8 << 16));
                f.Write(r + 2, (mode << 12) | (mode << 8));
                f.Write(r + 4, (Base + 0x40000) / 8);
                f.Write(0xc0, (3 + unit) | ((3 + unit) << 16));
                for (unsigned y = 0; y < 8; ++y)
                    for (unsigned x = 0; x < 8; ++x)
                        EncodeColour(f.memory.data() + 0x40000 + Morton(x, 7 - y, 8) * 4, 0,
                            { 0, uint8_t(x * 32), uint8_t(y * 32), 255 });
                const float uv[4] = { 1.125f, 0.125f, 0, 1 };
                for (unsigned n = 0; n < 3; ++n)
                    std::memcpy(f.memory.data() + 0x30000 + n * 48 + 32, uv, 16);
                f.Write(0x22e, 1);
                f.Run();
                const Colour expected = mode == 1 ? Colour{ 255, 0, 0, 255 }
                                                  : Colour{ 0,
                                                        uint8_t(mode == 2   ? 32
                                                                : mode == 3 ? 192
                                                                            : 224),
                                                        32, 255 };
                Expect(f.Pixel(1, 1) == expected, "texture units and wrap modes");
            }
        Fixture linear;
        linear.Setup();
        linear.Write(0x80, 1);
        linear.Write(0x82, 8 | (8 << 16));
        linear.Write(0x83, 2);
        linear.Write(0x85, (Base + 0x40000) / 8);
        linear.Write(0xc0, 0x00030003);
        for (unsigned y = 0; y < 8; ++y)
            for (unsigned x = 0; x < 8; ++x)
                EncodeColour(linear.memory.data() + 0x40000 + Morton(x, 7 - y, 8) * 4, 0,
                    { uint8_t(x * 32), uint8_t(y * 32), 0, 255 });
        const float uv[4] = { 0.125f, 0.125f, 0, 1 };
        for (unsigned n = 0; n < 3; ++n)
            std::memcpy(linear.memory.data() + 0x30000 + n * 48 + 32, uv, 16);
        linear.Write(0x22e, 1);
        linear.Run();
        Expect(linear.Pixel(1, 1) == Colour{ 16, 16, 0, 255 }, "bilinear four tap average");
        std::array<uint8_t, 32> etc{};
        etc[4] = 2;
        etc[5] = 0;
        etc[6] = 0;
        etc[7] = 0xf8;
        Colour colour{};
        DecodeTexel(etc.data(), etc.size(), 8, 8, 12, 0, 0, colour);
        Expect(colour == Colour{ 255, 2, 2, 255 }, "ETC differential endpoint");
        etc.fill(0);
        etc[7] = 0xf0;
        DecodeTexel(etc.data(), etc.size(), 8, 8, 12, 0, 0, colour);
        Expect(colour == Colour{ 255, 2, 2, 255 }, "ETC individual endpoint");
        DecodeTexel(etc.data(), etc.size(), 8, 8, 12, 3, 0, colour);
        Expect(colour == Colour{ 2, 2, 2, 255 }, "ETC subblock selection");
        etc.fill(0);
        etc[0] = 0x21;
        etc[1] = 0x43;
        DecodeTexel(etc.data(), etc.size(), 8, 8, 13, 0, 1, colour);
        Expect(colour[3] == 34, "ETC alpha column order");
        etc[0] = 0x51;
        DecodeTexel(etc.data(), etc.size(), 8, 8, 13, 0, 1, colour);
        Expect(colour[3] == 85, "ETC block replaced at the same address");
        uint8_t rgb565[2] = { 0, 0x40 };
        Expect(DecodeColour(rgb565, 2)[0] == 66, "five bit replication");
    }
    void FragmentTests()
    {
        const bool passes[8] = { false, true, false, true, true, true, false, false };
        for (unsigned function = 0; function < 8; ++function)
        {
            Fixture f;
            f.Setup();
            f.Write(0x104, 1 | (function << 4) | (128 << 8));
            f.Write(0xc0, 0x000e000e);
            f.Write(0xc3, 0x400000ff);
            f.Write(0x22e, 1);
            f.Run();
            Expect((f.Pixel(1, 1)[0] == 255) == passes[function], "all alpha comparisons");
        }
        for (unsigned format : { 0u, 2u, 3u })
            for (unsigned function = 0; function < 8; ++function)
            {
                Fixture f;
                f.Setup();
                f.Write(0x116, format);
                f.Write(0x107, 0xf01 | (function << 4));
                std::fill_n(f.memory.data() + 0x20000, 256, uint8_t(255));
                f.Write(0x22e, 1);
                f.Run();
                Expect((f.Pixel(1, 1)[0] == 255) == passes[function], "all depth formats and comparisons");
            }
        const uint8_t stencilResults[8] = { 254, 0, 17, 255, 253, 1, 255, 253 };
        for (unsigned op = 0; op < 8; ++op)
        {
            Fixture f;
            f.Setup();
            f.Write(0x105, 1 | (1 << 4) | (255 << 8) | (17 << 16) | (255u << 24));
            f.Write(0x106, op << 8);
            std::fill_n(f.memory.data() + 0x20000, 256, uint8_t(254));
            f.Write(0x22e, 1);
            f.Run();
            Expect(f.memory[0x20000 + Morton(1, 1, 8) * 4 + 3] == stencilResults[op], "all stencil operations");
        }
        {
            // The colour, depth and stencil writes turned off, the masks left on.
            const size_t at = 0x20000 + Morton(1, 6, 8) * 4;
            Fixture colourOff;
            colourOff.Setup();
            colourOff.Write(0x113, 0);
            colourOff.Write(0x107, 0x1f00);
            std::fill_n(colourOff.memory.data() + 0x20000, 256, uint8_t(255));
            colourOff.Write(0x22e, 1);
            colourOff.Run();
            Expect(colourOff.Pixel(1, 1) == Colour{} && colourOff.memory[at + 2] != 255,
                "colour writes off, depth written");
            Fixture depthOff;
            depthOff.Setup();
            depthOff.Write(0x115, 1);
            depthOff.Write(0x107, 0x1f00);
            std::fill_n(depthOff.memory.data() + 0x20000, 256, uint8_t(255));
            depthOff.Write(0x22e, 1);
            depthOff.Run();
            Expect(
                depthOff.Pixel(1, 1) == Colour{ 255, 0, 0, 255 } && depthOff.memory[at + 2] == 255, "depth writes off");
            Fixture stencilOff;
            stencilOff.Setup();
            stencilOff.Write(0x115, 2);
            stencilOff.Write(0x105, 1 | (1 << 4) | (255 << 8) | (17 << 16) | (255u << 24));
            stencilOff.Write(0x106, 2 << 8);
            std::fill_n(stencilOff.memory.data() + 0x20000, 256, uint8_t(254));
            stencilOff.Write(0x22e, 1);
            stencilOff.Run();
            Expect(stencilOff.memory[at + 3] == 254 && stencilOff.Pixel(1, 1) == Colour{ 255, 0, 0, 255 },
                "stencil writes off");
        }
        Fixture fail;
        fail.Setup();
        fail.Write(0x105, 1 | (255 << 8) | (17 << 16) | (255u << 24));
        fail.Write(0x106, 2);
        fail.Write(0x22e, 1);
        fail.Run();
        Expect(fail.Pixel(1, 1) == Colour{} && fail.memory[0x20000 + Morton(1, 1, 8) * 4 + 3] == 17,
            "stencil fail prevents colour");
        Fixture zfail;
        zfail.Setup();
        zfail.Write(0x105, 1 | (1 << 4) | (255 << 8) | (17 << 16) | (255u << 24));
        zfail.Write(0x107, 0xf01);
        zfail.Write(0x106, 2 << 4);
        zfail.Write(0x22e, 1);
        zfail.Run();
        Expect(zfail.Pixel(1, 1) == Colour{} && zfail.memory[0x20000 + Morton(1, 1, 8) * 4 + 3] == 17,
            "depth fail stencil operation");
        for (unsigned equation = 0; equation < 5; ++equation)
        {
            Fixture f;
            f.Setup();
            f.Write(0xc0, 0x000e000e);
            f.Write(0xc3, 0x40404040);
            std::fill_n(f.memory.data() + 0x10000, 256, uint8_t(128));
            f.Write(0x100, 1 << 8);
            f.Write(0x101, 0x11110000 | equation | (equation << 8));
            f.Write(0x22e, 1);
            f.Run();
            const uint8_t expected[5] = { 192, 0, 64, 64, 128 };
            Expect(f.Pixel(1, 1)[0] == expected[equation], "all blend equations");
        }
    }
    void TransferEdges()
    {
        Fixture f;
        for (unsigned y = 0; y < 8; ++y)
            for (unsigned x = 0; x < 8; ++x)
                EncodeColour(f.memory.data() + 0x10000 + Morton(x, y, 8) * 4, 0, { uint8_t(x), uint8_t(y), 0, 255 });
        f.gpu.DisplayTransfer(Base + 0x10000, Base + 0x20000, 8 | (8 << 16), 8 | (8 << 16), 1);
        Expect(DecodeColour(f.memory.data() + 0x20000, 0) == Colour{ 0, 7, 0, 255 }, "display transfer vertical flip");
        f.gpu.DisplayTransfer(Base + 0x10000, Base + 0x30000, 8 | (8 << 16), 8 | (8 << 16), 1 << 5);
        Expect(std::memcmp(f.memory.data() + 0x10000, f.memory.data() + 0x30000, 256) == 0, "tiled to tiled transfer");
        f.gpu.DisplayTransfer(Base + 0x10000, Base + 0x10000, 8 | (8 << 16), 8 | (8 << 16), 0);
        Expect(
            DecodeColour(f.memory.data() + 0x10000 + 32, 0) == Colour{ 0, 1, 0, 255 }, "overlapping transfer snapshot");
        const uint64_t before = f.gpu.Faults();
        const auto memory = f.memory;
        f.gpu.MemoryFill(0x27fffff8, 0x28000010, 0xffffffff, 512);
        f.gpu.TextureCopy(Base, Base + 0x2000, 64, 1 << 16, 0, 0);
        Expect(f.gpu.Faults() == before + 2 && memory == f.memory, "invalid transfers do not mutate memory");
        f.Write(0x10, 1);
        f.Write(0x30, 123);
        f.Run();
        Expect(f.gpu.Register(0x30) == 0, "finalize ends command list");
    }
}

namespace
{
    void Projection()
    {
        Fixture f;
        f.Setup();
        const float vertices[3][12] = { { -1, -1, -0.5f, 1, 1, 0, 0, 1, 0, 0, 0, 1 },
            { 2, -2, -1, 2, 0, 1, 0, 1, 1, 0, 0, 1 }, { -1, 1, -0.5f, 1, 0, 0, 1, 1, 0, 1, 0, 1 } };
        std::memcpy(f.memory.data() + 0x30000, vertices, sizeof(vertices));
        f.Write(0x22e, 1);
        f.Run();
        const Colour colour = f.Pixel(1, 1);
        Expect(colour == Colour{ 175, 26, 52, 255 }, "perspective correct vertex colour");
        f.Write(0x107, 0x1000);
        f.Write(0x6d, 0);
        f.Write(0x22e, 1);
        f.Run();
        const unsigned dp = 0x20000 + Morton(1, 1, 8) * 4;
        const uint32_t z = unsigned(f.memory[dp]) | unsigned(f.memory[dp + 1]) << 8 | unsigned(f.memory[dp + 2]) << 16;
        const float inverse = 0.625f + 0.1875f / 2 + 0.1875f;
        Expect(std::abs(double(z) - double(0.5f / inverse) * 16777215) < 2, "w buffer depth");
        f.Write(0x4c, 1);
        f.Write(0x4d, F24(-0.5f));
        f.Write(0x4e, F24(0.25f));
        f.Write(0x6d, 1);
        f.Write(0x22e, 1);
        f.Run();
        Expect(f.memory[dp] == 255 && f.memory[dp + 2] == 127, "depth range transform");
        Fixture behind;
        behind.Setup();
        const float w = -1;
        for (unsigned i = 0; i < 3; ++i)
            std::memcpy(behind.memory.data() + 0x30000 + i * 48 + 12, &w, 4);
        behind.Write(0x22e, 1);
        behind.Run();
        Expect(behind.Pixel(1, 1) == Colour{}, "negative w clipped");
        Fixture flat;
        flat.Setup();
        std::memcpy(flat.memory.data() + 0x30000, vertices, sizeof(vertices));
        flat.Write(0x58, 1);
        flat.Write(0x22e, 1);
        flat.Run();
        Expect(flat.Pixel(1, 1) == Colour{ 0, 0, 255, 255 }, "flat colour from provoking vertex");
    }
    void Screens()
    {
        for (unsigned width : { 320u, 400u })
            for (unsigned format = 0; format < 5; ++format)
            {
                Fixture f;
                const unsigned bytes = PixelBytes(format), stride = 240 * bytes;
                for (unsigned x = 0; x < width; ++x)
                    for (unsigned y = 0; y < 240; ++y)
                        EncodeColour(f.memory.data() + 0x10000 + x * stride + (239 - y) * bytes, format,
                            { uint8_t(x), uint8_t(y), 255, 255 });
                std::vector<uint32_t> image(width * 240);
                bool good = f.gpu.DecodeScreen(Base + 0x10000, format, stride, int(width), 240, image.data());
                for (unsigned x : { 0u, width - 1 })
                    for (unsigned y : { 0u, 239u })
                    {
                        uint8_t bytesOut[4]{};
                        EncodeColour(bytesOut, format, { uint8_t(x), uint8_t(y), 255, 255 });
                        const Colour c = DecodeColour(bytesOut, format);
                        good &= image[y * width + x] ==
                                (uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16 | uint32_t(c[3]) << 24);
                    }
                Expect(good, "top bottom LCD all formats");
            }
        Fixture f;
        f.gpu.MemoryFill(Base + 0x1000, Base + 0x1006, 0x12345678, 768);
        Expect(f.memory[0x1003] == 0x78 && f.memory[0x1005] == 0x34, "fill mode three uses 24 bits");
    }
}

void LightTables()
{
    const auto next = [](uint32_t written) {
        const uint32_t entry = ctr::pica::LightEntry(written);
        return int32_t(entry & 4095) + (int32_t(entry << 7) >> 19);
    };
    Expect(next(1000 | 8 << 12) == 1016, "a light table that rises");
    Expect(next(1638 | 0x898u << 12) == 1334, "a light table that falls: a sign, then the size");
    Expect(next(4095 | 0xfffu << 12) == 1, "the longest fall");
}

int main()
{
    LightTables();
    Commands();
    Formats();
    Shaders();
    PassingStages();
    PlainStages();
    Transfers();
    Drawing();
    Inputs();
    Flow();
    Batches();
    Kept();
    Combiners();
    Sampling();
    FragmentTests();
    TransferEdges();
    Projection();
    Screens();
    std::printf("PICA: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
