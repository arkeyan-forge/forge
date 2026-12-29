#pragma once

// A shader's key is its program's hash. Two shaders of a game can share a program and differ by their registers alone (the
// inputs linked to other outputs): the second one's key covers both, and the runtime looks for that one first.
#include <cstdint>
#include <span>
#ifndef XXH_INLINE_ALL
#define XXH_INLINE_ALL
#endif
#include <xxhash.h>

namespace latte
{
    // `registers`: GX2VertexShader's or GX2PixelShader's, in the host's byte order.
    inline uint64_t LinkedHash(uint64_t program, std::span<const uint32_t> registers)
    {
        return XXH3_64bits_withSeed(registers.data(), registers.size_bytes(), program);
    }
}
