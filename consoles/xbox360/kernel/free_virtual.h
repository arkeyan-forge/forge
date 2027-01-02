#pragma once

#include <cstdint>

// What NtFreeVirtualMemory answers, from the heap's own record of the block holding the address: no page-state
// tracking, so a decommit of pages already decommitted still succeeds, and a partial release frees the whole block.
namespace kernel
{
    constexpr uint32_t MemDecommit = 0x4000, MemRelease = 0x8000;
    constexpr uint32_t StatusFreeVmNotAtBase = 0xC000009F, StatusMemoryNotAllocated = 0xC00000A0,
                       StatusInvalidParameter = 0xC000000D;

    struct FreeCheck
    {
        uint32_t status;  // 0 when the call goes ahead
        bool release;     // free the block at `base`
        bool partial;     // a release naming a size other than the block's
    };

    // `base` and `blockSize`: the allocation containing `address` (GuestHeap::FindAllocation), base 0 when none.
    inline FreeCheck CheckFree(
        uint32_t freeType, uint32_t address, uint32_t regionSize, uint32_t base, uint32_t blockSize, uint32_t pageSize)
    {
        if (freeType != MemDecommit && freeType != MemRelease)
            return { StatusInvalidParameter, false, false };
        if (base == 0)
            return { StatusMemoryNotAllocated, false, false };
        if (freeType == MemDecommit)
        {
            // Size 0 decommits up to the end of the block.
            const uint64_t end = uint64_t(address) + regionSize;
            return { end <= uint64_t(base) + blockSize ? 0u : StatusMemoryNotAllocated, false, false };
        }
        if ((address & ~(pageSize - 1)) != base)
            return { StatusFreeVmNotAtBase, false, false };
        return { 0, true, regionSize != 0 && regionSize != blockSize };
    }
}
