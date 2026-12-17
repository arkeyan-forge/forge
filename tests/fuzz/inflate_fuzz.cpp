// Deflate streams of the disc's archives and pictures (host/art/lux_images.h), zlib-wrapped and raw.
#include "host/art/lux_images.h"
#include <cstdlib>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    // A small limit: a crafted stream expands 1000 times, and the limit itself is what is checked.
    constexpr size_t Limit = size_t(1) << 20;
    std::vector<uint8_t> out;
    if (art::lux::Inflate(data, size, out, Limit) && out.size() > Limit)
        abort();
    if (art::lux::InflateRaw(data, size, out, Limit) && out.size() > Limit)
        abort();
    return 0;
}
