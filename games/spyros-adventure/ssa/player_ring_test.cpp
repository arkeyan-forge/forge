// Players 3 and 4's ring pictures (games/spyros-adventure/ssa/player_ring.h): the number found where two pictures differ, the colour
// turned, the number redrawn, DXT5 there and back. Made-up pictures, no game data: ./ArkeyanSsaPlayerRingTest
#include "player_ring.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace ssarings;

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    constexpr uint32_t Blue = 0xFFE08020, Orange = 0xFF2080F0, White = 0xFFFFFFFF, Clear = 0;

    // A 32x32 ring: a coloured band, clear inside and out, and a white number: one bar (1) or two (2).
    Picture Ring(uint32_t color, int number)
    {
        Picture p{ 32, 32, std::vector<uint32_t>(32 * 32, Clear) };
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++)
            {
                const float d = std::hypot(x - 15.5f, y - 15.5f);
                if (d > 9.0f && d < 15.0f)
                    p.rgba[size_t(y) * 32 + x] = color;
            }
        for (int y = 2; y < 6; y++)
        {
            p.rgba[size_t(y) * 32 + 16] = White;
            if (number == 2)
                p.rgba[size_t(y) * 32 + 18] = White;
        }
        return p;
    }

    float Hue(uint32_t c)
    {
        const float r = float(c & 0xFF), g = float((c >> 8) & 0xFF), b = float((c >> 16) & 0xFF);
        const float high = std::fmax(r, std::fmax(g, b)), low = std::fmin(r, std::fmin(g, b));
        if (high == low)
            return -1.0f;
        float h = high == r   ? (g - b) / (high - low)
                  : high == g ? 2.0f + (b - r) / (high - low)
                              : 4.0f + (r - g) / (high - low);
        h *= 60.0f;
        return h < 0 ? h + 360.0f : h;
    }
}

int main()
{
    const Picture one = Ring(Blue, 1), two = Ring(Orange, 2);
    const Box box = NumberBox(one, two);
    // The second bar differs, one pixel around it.
    EXPECT(box.width == 3 && box.height == 6 && box.x == 17 && box.y == 1);
    EXPECT(NumberBox(one, one).width == 0);

    // Green, a 3x6 number box with its middle column covered.
    std::vector<float> digit(size_t(box.width) * box.height, 0.0f);
    for (uint32_t y = 1; y < 5; y++)
        digit[size_t(y) * box.width + 1] = 1.0f;
    const Picture green = PlayerRing(one, two, 120.0f, box, digit, 1.0f);
    EXPECT(std::fabs(Hue(green.rgba[size_t(16) * 32 + 3]) - 120.0f) < 2.0f); // the band, now green
    EXPECT(green.rgba[0] == Clear); // the clear corner
    EXPECT(green.rgba[size_t(3) * 32 + 18] == White); // the new number's middle
    EXPECT(green.rgba[size_t(3) * 32 + 16] == White); // Player 1's own bar, outside the box, kept
    // The new number's edge, next to it, takes the darkest colour, and stays opaque.
    EXPECT((green.rgba[size_t(3) * 32 + 17] >> 24) == 0xFF && green.rgba[size_t(3) * 32 + 17] != White);
    // A bad digit size: only the colour is turned.
    EXPECT(PlayerRing(one, two, 120.0f, box, {}, 1.0f).rgba[size_t(3) * 32 + 18] != White);

    // DXT5: flat blocks come back exactly, a gradient within a few steps.
    const std::vector<uint8_t> blocks = EncodeDxt5(green);
    EXPECT(blocks.size() == 8 * 8 * 16);
    const Picture back = DecodeDxt5(blocks.data(), 32, 32);
    EXPECT(back.rgba[0] == Clear);
    Picture ramp{ 8, 8, std::vector<uint32_t>(64) };
    for (uint32_t i = 0; i < 64; i++)
        ramp.rgba[i] = 0xFF000000u | (i * 4) << 8 | (255 - i * 4);
    const Picture rampBack = DecodeDxt5(EncodeDxt5(ramp).data(), 8, 8);
    int worst = 0;
    for (uint32_t i = 0; i < 64; i++)
        for (int shift : { 0, 8, 16, 24 })
            worst = std::max(
                worst, std::abs(int((ramp.rgba[i] >> shift) & 0xFF) - int((rampBack.rgba[i] >> shift) & 0xFF)));
    EXPECT(worst <= 24);

    fprintf(stderr, "%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
