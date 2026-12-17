// A Wii disc's game module and its executable (tools/arkeyan-builder/rso_link.h), linked into one ELF: input[0-1] is
// the ELF's length, then the ELF, then the module. Malformed input must end in an error, never an exception or a crash.
#include "rso_link.h"
#include <algorithm>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    if (size < 2)
        return 0;
    const std::span<const uint8_t> input(data + 2, size - 2);
    const size_t split = std::min(size_t(data[0] | data[1] << 8), input.size());
    // The addresses of the builder's own test (rso_link_test.cpp).
    (void)rso_link::Link(input.first(split), input.subspan(split), 0x81800000, 0x81810000);
    (void)rso_link::Link(
        input.first(split), input.subspan(split), 0x81800000, 0x81810000, rso_link::ExportTable{ 0x80010100, 1 });
    return 0;
}
