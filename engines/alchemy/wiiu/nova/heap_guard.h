#pragma once

#include <cstdint>

namespace nova
{
    // A pool of the engine's heaps is made again: its blocks are gone. For a game whose heap is not made by tlsf_add_pool.
    void HeapPoolMade(uint32_t memory, uint32_t bytes);
}
