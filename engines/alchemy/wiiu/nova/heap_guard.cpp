// The engine's heaps (alchemy/live_blocks.h): the game makes its level heap again at every zone, and can release an object
// of the zone before after that. The free of such a block, whose header describes a heap that is gone, is dropped: it
// would merge dead blocks into the new heap's lists (the Xbox 360 edition stopped there as races started).
#include "alchemy/wiiu/nova/heap_guard.h"
#include "alchemy/live_blocks.h"
#include "platform/platform.h"
#include "wiiu/guest.h"
#include <cstdio>

namespace
{
    alchemy::LiveBlocks& Blocks()
    {
        // The other heaps (MEM1, the foreground's) are the console's.
        static alchemy::LiveBlocks blocks(
            reinterpret_cast<std::atomic<uint64_t>*>(PlatformReserveMemory((wiiu::Mem2End >> 2) / 8)), wiiu::Mem2End);
        return blocks;
    }

    // Whether the block is the heap's as it is now; from here on it is no more.
    bool Release(uint32_t heap, uint32_t block)
    {
        if (block == 0 || Blocks().Freed(block))
            return true;
        static std::atomic<uint32_t> dropped = 0;
        if (const uint32_t count = ++dropped; count <= 8 || count % 100 == 0)
            fprintf(stderr, "[heap] free of %08X (heap %08X) dropped: its pool was made again since (%u)\n", block,
                heap, count);
        return false;
    }
}

void nova::HeapPoolMade(uint32_t memory, uint32_t bytes) { Blocks().PoolMade(memory, bytes); }

// (heap, memory, bytes)
WIIU_ORIGINAL(tlsf_add_pool);
WIIU_HOOK(tlsf_add_pool)
{
    Blocks().PoolMade(ctx.r4.u32, ctx.r5.u32);
    WIIU_CALL_ORIGINAL(tlsf_add_pool);
}

// (heap, alignment, bytes) -> the block
WIIU_ORIGINAL(tlsf_memalign);
WIIU_HOOK(tlsf_memalign)
{
    WIIU_CALL_ORIGINAL(tlsf_memalign);
    Blocks().Allocated(ctx.r3.u32);
}

// (heap, block, bytes) -> the block
WIIU_ORIGINAL(tlsf_realloc);
WIIU_HOOK(tlsf_realloc)
{
    const uint32_t old = ctx.r4.u32, bytes = ctx.r5.u32;
    if (old != 0)
        Blocks().Freed(old);
    WIIU_CALL_ORIGINAL(tlsf_realloc);
    Blocks().Allocated(ctx.r3.u32 == 0 && bytes != 0 ? old : ctx.r3.u32); // a refusal keeps the old block
}

// (heap, block)
WIIU_ORIGINAL(tlsf_free);
WIIU_HOOK(tlsf_free)
{
    if (Release(ctx.r3.u32, ctx.r4.u32))
        WIIU_CALL_ORIGINAL(tlsf_free);
}
