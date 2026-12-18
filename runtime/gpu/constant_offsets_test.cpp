// ArkeyanConstantOffsetsTest: on Vulkan a draw's constants must lie in one upload buffer, inside the range its
// descriptor covers, since the translated shaders read them at offsets into that buffer.
#include "gpu/constant_offsets.h"
#include <cstdio>
#include <cstring>
#include <vector>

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

    // A SPIR-V shader cache entry: count, sizes, then the modules, the offset form first.
    auto entryOf = [](std::vector<std::vector<uint8_t>> forms) {
        std::vector<uint8_t> entry;
        auto word = [&](uint32_t value) {
            uint8_t bytes[4];
            memcpy(bytes, &value, 4);
            entry.insert(entry.end(), bytes, bytes + 4);
        };
        word(uint32_t(forms.size()));
        for (const auto& form : forms)
            word(uint32_t(form.size()));
        for (const auto& form : forms)
            entry.insert(entry.end(), form.begin(), form.end());
        return entry;
    };
    using constantoffsets::SpirvForm;
    const std::vector<uint8_t> both = entryOf({ { 1, 2, 3 }, { 4, 5 } });
    const auto offsets = SpirvForm(both, false), addresses = SpirvForm(both, true);
    Expect(offsets.size() == 3 && offsets[0] == 1 && offsets[2] == 3, "the offset form is the first");
    Expect(addresses.size() == 2 && addresses[0] == 4 && addresses[1] == 5, "the address form is the second");
    const std::vector<uint8_t> one = entryOf({ { 1, 2, 3 } });
    Expect(SpirvForm(one, false).size() == 3, "an entry without the address form still has the offset form");
    Expect(SpirvForm(one, true).empty(), "an entry without the address form gives none");
    std::vector<uint8_t> cut = both;
    cut.pop_back();
    Expect(SpirvForm(cut, true).empty(), "a module past the entry's end is refused");
    Expect(SpirvForm(std::span<const uint8_t>(both.data(), 2), false).empty(), "an entry shorter than its count");
    Expect(SpirvForm(entryOf({ {}, { 4 } }), false).empty(), "an empty module is refused");

    if (g_failures == 0)
        printf("ArkeyanConstantOffsetsTest: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
