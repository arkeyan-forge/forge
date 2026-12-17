#include "host/secure_random.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
    void Check(bool value, const char* message)
    {
        if (!value)
        {
            fprintf(stderr, "FAIL: %s\n", message);
            std::exit(1); // NOLINT(concurrency-mt-unsafe): one thread
        }
    }
}

int main()
{
    std::array<uint8_t, 32> first{};
    std::array<uint8_t, 32> second{};
    Check(securerandom::Fill(first) && securerandom::Fill(second), "two 32-byte draws");
    Check(first != second, "two draws differ");
    Check(securerandom::Fill({}), "an empty span");
    // A large buffer is filled to its end: no zero run of 64 bytes is left (odds of 2^-512 by chance).
    std::vector<uint8_t> large(1 << 21, 0);
    Check(securerandom::Fill(large), "a 2 MiB draw");
    Check(std::any_of(large.end() - 64, large.end(), [](uint8_t b) { return b != 0; }), "the end of a large draw");
    std::vector<int> counts(256, 0);
    for (uint8_t b : large)
        counts[b]++;
    // Each value about 8192 times; a generator stuck on a few values fails.
    Check(*std::min_element(counts.begin(), counts.end()) > 7000, "every byte value appears");
    puts("secure random: ok");
}
