#pragma once

// Vulkan: each translated shader comes in two forms. One reads a draw's constants (both float banks, the shared
// constants, the pulled vertices) through 64-bit device addresses; the other at 32-bit offsets into one upload buffer
// bound as descriptor set 4, for GPUs without shaderInt64 (Adreno). The address form runs wherever the GPU allows it:
// the offset form made Giants several times slower on an AMD GPU under Windows. With the offset form, gpu/draw.cpp uploads a draw's
// blocks again when they did not all land in one buffer inside the range its descriptor covers. Plain code, tested on
// every system (constant_offsets_test.cpp).
#include <cstdint>
#include <cstring>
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

    // One form of a SPIR-V shader cache entry: the form count, each form's size, then the smol-v modules, the offset
    // form first (patches/xenosrecomp.patch). Empty when the entry lacks that form or does not hold together.
    inline std::span<const uint8_t> SpirvForm(std::span<const uint8_t> entry, bool addresses)
    {
        const size_t index = addresses ? 1 : 0;
        uint32_t count = 0;
        if (entry.size() < 4)
            return {};
        memcpy(&count, entry.data(), 4);
        if (index >= count || entry.size() < 4 + uint64_t(count) * 4)
            return {};
        uint64_t offset = 4 + uint64_t(count) * 4;
        uint32_t size = 0;
        for (size_t i = 0; i <= index; i++)
        {
            memcpy(&size, entry.data() + 4 + i * 4, 4);
            if (i < index)
                offset += size;
        }
        if (size == 0 || offset + size > entry.size())
            return {};
        return entry.subspan(size_t(offset), size);
    }
}
