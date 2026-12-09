// ArkeyanConstantOffsetsTest: on Vulkan a draw's constants must lie in one upload buffer, inside the range its
// descriptor covers, since the translated shaders read them at offsets into that buffer.
#include "gpu/constant_offsets.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

    void Expect(bool condition, const char* what)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL %s\n", what);
            g_failures++;
        }
    }
}

int main()
{
    using constantoffsets::Block;
    using constantoffsets::Together;
    int a = 0, b = 0;
    const uint64_t range = 1ull << 27;

    const Block same[] = { { &a, 0, 4096 }, { &a, 4096, 4096 }, { &a, 8192, 368 } };
    Expect(Together(same, range), "one buffer, inside the range");

    const Block split[] = { { &a, 0, 4096 }, { &b, 0, 368 } };
    Expect(!Together(split, range), "the buffer grew between two uploads");

    const Block past[] = { { &a, range - 256, 368 } };
    Expect(!Together(past, range), "ends past the descriptor's range");

    const Block edge[] = { { &a, range - 368, 368 } };
    Expect(Together(edge, range), "ends at the range's last byte");

    const Block unused[] = { { &a, 0, 368 }, { nullptr, 0, 0 } };
    Expect(Together(unused, range), "a block the draw does not use (no pulled vertices) is ignored");

    Expect(Together({}, range), "no blocks");

    if (g_failures == 0)
        printf("ArkeyanConstantOffsetsTest: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
