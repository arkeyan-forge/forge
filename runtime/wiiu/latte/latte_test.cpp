// The decoder on broken programs, and the translation of the shaders latte_sample_gen.cpp assembles, run on the CPU.
#include "wiiu/latte/translate.h"
#include <cstdio>
// Last: its macros are Metal's keywords.
#include "wiiu/latte/latte_metal.h"

namespace metalcpu
{
#include "latte_samples.inc"
}

using namespace metalcpu;

namespace
{
    int g_failures = 0;

    void Check(const char* what, const float4& got, const float4& expected)
    {
        const float pairs[4][2] = { { got.x, expected.x }, { got.y, expected.y }, { got.z, expected.z },
            { got.w, expected.w } };
        for (const auto& [value, wanted] : pairs)
            if (!(std::fabs(value - wanted) <= 1e-5f))
            {
                fprintf(stderr, "%s: %g %g %g %g instead of %g %g %g %g\n", what, got.x, got.y, got.z, got.w,
                    expected.x, expected.y, expected.z, expected.w);
                g_failures++;
                return;
            }
    }

    void Check(const char* what, bool ok)
    {
        if (!ok)
        {
            fprintf(stderr, "%s\n", what);
            g_failures++;
        }
    }

    // The constants a draw gives its shaders, at the runtime's offsets.
    struct Draw
    {
        alignas(16) uint8_t shared[512] = {};
        float4 constants[256];
        Texture2DDescriptorHeap textures[1];
        SamplerDescriptorHeap samplers[1];

        Draw()
        {
            Set(280, 1.0f);
            Set(284, 1.0f);
            Set(300, 1.0f);
        }
        template <typename T>
        void Set(size_t offset, T value)
        {
            memcpy(shared + offset, &value, sizeof(value));
        }
        PushConstants Constants() const
        {
            return { ulong(uintptr_t(constants)), ulong(uintptr_t(constants)), ulong(uintptr_t(shared)) };
        }
        // The first colour of a pixel shader for one value of one parameter.
        template <typename Shader, typename Input>
        float4 Pixel(Shader shader, float4 Input::* parameter, const float4& value) const
        {
            Input input{};
            input.*parameter = value;
            g_discarded = false;
            return shader(input, true, textures, textures, textures, samplers, Constants()).oC0;
        }
    };
}

int main()
{
    Draw draw;

    // 2 (y + x), -|z| * 3 + 1 / 4, saturate(new x - 8), w / 2 of the scalar result.
    auto group = [&] { return draw.Pixel(groups::shaderMain, &groups::Interpolators::i5, { 1, 10, 2, 0 }); };
    Check("a group's operands and results", group(), { 22, -5.75f, 1, 0.125f });

    auto branch = [&](float x, float y) {
        return draw.Pixel(branches::shaderMain, &branches::Interpolators::i16, { x, y, 0, 0 });
    };
    Check("both branches taken", branch(1, 4), { 1, 12, 3, 0 });
    Check("the inner else", branch(1, -5), { 2, 10, 2, 0 });
    Check("the outer else", branch(-1, 6), { 3, 12, 2, 0 });
    Check("a pixel that stays", !g_discarded);
    branch(-101, 6);
    Check("a pixel killed", g_discarded);

    auto integer = [&](const float4& value) {
        return draw.Pixel(integers::shaderMain, &integers::Interpolators::i0, value);
    };
    Check("integers, passing", integer({ 2, 1, 2.75f, 0 }), { 1, 6, 2, 9 });
    Check("integers, failing", integer({ 1, 2, -1.5f, 0 }), { 0, 5, -1, 0 });

    // A cube map is read along the direction given, whatever its face.
    const float4 directions[] = { { 4, 1, -2, 3 }, { -4, 1, -2, 3 }, { 1, 4, -2, 3 }, { 1, -4, -2, 3 }, { 1, -2, 4, 3 },
        { 1, -2, -4, 3 } };
    for (const float4& direction : directions)
        Check("a cube map's direction", draw.Pixel(cube::shaderMain, &cube::Interpolators::i1, direction),
            { direction.x / 4, direction.y / 4, direction.z / 4, 3 });

    // An offset counts texels. A gather's first two channels are the coordinates here (latte_metal.h).
    Check("fetches some texels away",
        draw.Pixel(offsets::shaderMain, &offsets::Interpolators::i2, { 0.5f, 0.25f, 0, 0 }), { 0.4f, 0.45f, 0.5f, 0 });

    // The alpha test (0.125 here): >= unless a function is given.
    g_specConstants = latte::AlphaTestConstant;
    draw.Set(272, 0.125f);
    group();
    Check("the alpha test passes", !g_discarded);
    draw.Set(256, uint(4) << 16); // greater
    group();
    Check("the alpha test's function", g_discarded);

    vertex::VertexShaderInput input{};
    input.i3 = { 2, 0, 0, 0 };
    input.i0 = { 3, 4, -5, 10 };
    draw.constants[5] = { 1, 2, 3, 4 };
    draw.constants[7] = { 70, 0, 0, 0 };
    draw.Set(256, uint(1));      // -w to w
    draw.Set(260, uint(1) << 3); // input 3 holds integers
    const vertex::Interpolators output = vertex::shaderMain(draw.Constants(), input, 0);
    Check("the position in Direct3D's clip space", output.oPos, { 3, 4, 2.5f, 10 });
    Check("a parameter by its semantic", output.o17, input.i0);
    Check("an indexed constant", output.o5, { 70, 2, 0.5f, 10 });
    Check("a parameter left out", output.o0, { 0, 0, 0, 1 });

    // Broken programs are refused, not read past their end.
    for (uint32_t size = 0; size < 64; size++)
    {
        uint8_t bytes[64];
        memset(bytes, 0xA5, sizeof(bytes));
        Check("a broken program", !latte::Decode(bytes, size).error.empty());
    }
    Check("a shader without its registers", !latte::Translate(latte::Stage::Pixel, {}, {}).error.empty());

    if (g_failures == 0)
        printf("latte: ok\n");
    return g_failures == 0 ? 0 : 1;
}
