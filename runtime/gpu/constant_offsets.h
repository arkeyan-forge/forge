#pragma once

// Vulkan: the translated shaders read a draw's constants (both float banks, the shared constants, the pulled vertices)
// at 32-bit offsets into one upload buffer bound as descriptor set 4, not through 64-bit device addresses, which need
// shaderInt64 (Adreno has none). gpu/draw.cpp uploads a draw's blocks again when they did not all land in one buffer
// inside the range its descriptor covers. Plain code, tested on every system (constant_offsets_test.cpp).
#include <cstdint>
#include <span>

namespace constantoffsets
{
    // The smallest maxStorageBufferRange Vulkan allows (2^27 bytes): the upload buffer's descriptor covers no more.
    constexpr uint64_t Range = 1ull << 27;

    // Where one block went: its buffer (nullptr: the draw has none of this block), offset and size.
    struct Block
    {
        const void* buffer;
        uint64_t offset;
        uint64_t size;
    };

    // True when every block the draw uses is in the same buffer and ends within `range`.
    inline bool Together(std::span<const Block> blocks, uint64_t range)
    {
        const void* buffer = nullptr;
        for (const Block& block : blocks)
        {
            if (block.buffer == nullptr)
                continue;
            if ((buffer != nullptr && block.buffer != buffer) || block.offset + block.size > range)
                return false;
            buffer = block.buffer;
        }
        return true;
    }
}
