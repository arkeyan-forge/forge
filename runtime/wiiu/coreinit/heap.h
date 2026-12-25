#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace wiiu::coreinit
{
    // The blocks of an expanded heap over [begin, end) of guest memory: first fit from the start, or from the end for a
    // negative alignment. Only addresses here: nothing reads or writes the guest's memory. Thread safe.
    class ExpandedHeap
    {
    public:
        // What the console puts before each block. Kept free here, so a write just past a block hits nothing either.
        static constexpr uint32_t BlockHeader = 0x10;

        ExpandedHeap(uint32_t begin, uint32_t end);

        uint32_t Alloc(uint32_t size, int32_t align); // 0 when there is no room
        bool Free(uint32_t address);                  // false when `address` is no block of this heap
        uint32_t SizeOf(uint32_t address) const;      // a block's usable size, 0 when it is none
        uint32_t LargestAlloc(int32_t align) const;
        uint32_t TotalFree() const;

    private:
        struct Block
        {
            uint32_t begin, end;
        };
        static constexpr uint32_t RegionShift = 20;

        // Where a block of `size` bytes fits in the free range [begin, end), 0 when it does not.
        static uint32_t Place(uint32_t begin, uint32_t end, uint32_t size, uint32_t align, bool fromEnd);
        uint32_t RegionOf(uint32_t address) const { return (address - m_begin) >> RegionShift; }
        void AddFree(uint32_t begin, uint32_t end);

        mutable std::mutex m_mutex;
        uint32_t m_begin, m_end;
        uint32_t m_totalFree = 0;
        std::map<uint32_t, uint32_t> m_free; // begin -> end
        // For each megabyte, no free range that begins there is larger than this: the search skips it.
        std::vector<uint32_t> m_largest;
        std::unordered_map<uint32_t, Block> m_used; // the address given out -> its block with the header
    };

    // A frame heap: a stack from each end.
    class FrameHeap
    {
    public:
        FrameHeap(uint32_t begin, uint32_t end) : m_begin(begin), m_end(end), m_head(begin), m_tail(end) {}

        uint32_t Alloc(uint32_t size, int32_t align); // 0 when there is no room
        void Free(uint32_t mode);                     // bit 0: what came from the head, bit 1: from the tail
        uint32_t LargestAlloc(int32_t align) const;

    private:
        mutable std::mutex m_mutex;
        uint32_t m_begin, m_end, m_head, m_tail;
    };
}
