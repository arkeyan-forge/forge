// A made creation's HUD portrait as the collection keeps it: the game's bottom-up ARGB rows the right way up, its alpha
// dropped, cut round.
#include "creation_portrait.h"
#include <cstdio>
#include <vector>

namespace
{
    int g_checks, g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)
}

int main()
{
    // 8x8, pitch 40 (8 bytes of padding a row): the first row in memory is red, the last blue, the rest green.
    constexpr int Size = 8, Pitch = 40;
    std::vector<uint8_t> argb(size_t(Pitch) * Size, 0xEE);
    for (int y = 0; y < Size; y++)
        for (int x = 0; x < Size; x++)
        {
            uint8_t* p = &argb[size_t(y) * Pitch + size_t(x) * 4];
            p[0] = 0x40; // the frame's alpha: not a mask
            p[1] = y == 0 ? 0xFF : 0;
            p[2] = y != 0 && y != Size - 1 ? 0xFF : 0;
            p[3] = y == Size - 1 ? 0xFF : 0;
        }
    collection::Image image = imaginators::PortraitImage(argb.data() + 1, Size, Size, Pitch);
    CHECK(image.width == Size && image.height == Size && image.rgba.size() == size_t(Size) * Size);
    auto at = [&](int x, int y) { return image.rgba[size_t(y) * Size + size_t(x)]; };
    CHECK((at(4, 0) & 0xFFFFFF) == 0xFF0000); // the last row in memory is the top: blue (R in the low byte)
    CHECK((at(4, Size - 1) & 0xFFFFFF) == 0x0000FF);
    CHECK((at(4, 4) & 0xFFFFFF) == 0x00FF00);
    CHECK(at(4, 4) >> 24 == 0xFF); // inside the circle: opaque
    CHECK(at(0, 0) >> 24 == 0); // a corner: outside
    CHECK(at(4, 0) >> 24 > 0 && at(4, 0) >> 24 < 0xFF); // the edge: anti-aliased
    printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
