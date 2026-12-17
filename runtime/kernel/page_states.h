#pragma once

#include <algorithm>
#include <cstdint>
#include <map>

// Which pages of the virtual heaps are reserved but not committed, for NtQueryVirtualMemory. Only those pages are
// recorded: every other page of an allocation counts as committed, so memory the runtime hands out without
// NtAllocateVirtualMemory (pool allocations, host-side guest buffers) keeps answering MEM_COMMIT. The host memory
// behind a reserved page stays readable and keeps its contents: only the answers change.
namespace kernel
{
    class ReservedPages
    {
    public:
        // [base, base + size) becomes reserved only: MEM_RESERVE without MEM_COMMIT, or MEM_DECOMMIT.
        void Reserve(uint32_t base, uint32_t size)
        {
            uint64_t begin = base, end = uint64_t(base) + size;
            Commit(base, size);
            // Merge with a neighbour that touches, so a query sees one run.
            auto next = m_ranges.find(uint32_t(end));
            if (next != m_ranges.end())
            {
                end = next->second;
                m_ranges.erase(next);
            }
            auto previous = m_ranges.lower_bound(base);
            if (previous != m_ranges.begin() && std::prev(previous)->second == begin)
                std::prev(previous)->second = end;
            else
                m_ranges[base] = end;
        }

        // [base, base + size) becomes committed (MEM_COMMIT), or leaves the table when the allocation is released.
        void Commit(uint32_t base, uint32_t size)
        {
            uint64_t begin = base, end = uint64_t(base) + size;
            auto it = m_ranges.lower_bound(base);
            if (it != m_ranges.begin() && std::prev(it)->second > begin)
                --it;
            while (it != m_ranges.end() && it->first < end)
            {
                uint64_t rangeBegin = it->first, rangeEnd = it->second;
                it = m_ranges.erase(it);
                if (rangeBegin < begin)
                    m_ranges[uint32_t(rangeBegin)] = begin;
                if (rangeEnd > end)
                    m_ranges[uint32_t(end)] = rangeEnd;
            }
        }

        struct Run
        {
            bool committed;
            uint32_t size; // bytes of the same state from the queried page, up to the allocation's end
        };

        // The state of `page` and how far it runs, inside an allocation ending at `allocationEnd`.
        Run Query(uint32_t page, uint64_t allocationEnd) const
        {
            auto it = m_ranges.upper_bound(page);
            if (it != m_ranges.begin() && std::prev(it)->second > page)
                return { false, uint32_t(std::min(std::prev(it)->second, allocationEnd) - page) };
            uint64_t end = it != m_ranges.end() ? std::min<uint64_t>(it->first, allocationEnd) : allocationEnd;
            return { true, uint32_t(end - page) };
        }

    private:
        std::map<uint32_t, uint64_t> m_ranges; // begin -> end, disjoint, never touching
    };
}
