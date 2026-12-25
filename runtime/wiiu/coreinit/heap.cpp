#include "wiiu/coreinit/heap.h"
#include <algorithm>
#include <cstdlib>

namespace wiiu::coreinit
{
    namespace
    {
        constexpr uint32_t Granularity = 0x10;

        constexpr uint64_t AlignUp(uint64_t value, uint32_t align)
        {
            return (value + align - 1) & ~uint64_t(align - 1);
        }

        // The alignment without its direction, at least `least`.
        uint32_t Magnitude(int32_t align, uint32_t least) { return std::max(uint32_t(std::abs(align)), least); }
    }

    ExpandedHeap::ExpandedHeap(uint32_t begin, uint32_t end)
        : m_begin(uint32_t(AlignUp(begin, Granularity))),
          m_end(end & ~(Granularity - 1)),
          m_largest(m_end > m_begin ? RegionOf(m_end - 1) + 1 : 0)
    {
        if (m_end > m_begin)
            AddFree(m_begin, m_end);
    }

    void ExpandedHeap::AddFree(uint32_t begin, uint32_t end)
    {
        m_free.emplace(begin, end);
        m_totalFree += end - begin;
        uint32_t& largest = m_largest[RegionOf(begin)];
        largest = std::max(largest, end - begin);
    }

    uint32_t ExpandedHeap::Place(uint32_t begin, uint32_t end, uint32_t size, uint32_t align, bool fromEnd)
    {
        if (uint64_t(size) + BlockHeader > end - begin)
            return 0;
        const uint64_t address = fromEnd ? (end - size) & ~(align - 1) : AlignUp(uint64_t(begin) + BlockHeader, align);
        return address >= uint64_t(begin) + BlockHeader && address + size <= end ? uint32_t(address) : 0;
    }

    uint32_t ExpandedHeap::Alloc(uint32_t size, int32_t align)
    {
        if (size > m_end - m_begin)
            return 0;
        size = uint32_t(AlignUp(std::max(size, 1u), Granularity));
        const uint32_t alignment = Magnitude(align, Granularity);
        const bool fromEnd = align < 0;

        std::lock_guard lock(m_mutex);
        const uint32_t regions = uint32_t(m_largest.size());
        for (uint32_t i = 0; i < regions; i++)
        {
            const uint32_t region = fromEnd ? regions - 1 - i : i;
            if (m_largest[region] < size + BlockHeader)
                continue;
            const uint32_t first = m_begin + (region << RegionShift);
            const auto regionBegin = m_free.lower_bound(first);
            const auto regionEnd =
                region + 1 < regions ? m_free.lower_bound(first + (1u << RegionShift)) : m_free.end();
            uint32_t largest = 0;
            auto found = m_free.end();
            uint32_t address = 0;
            for (auto it = regionBegin; it != regionEnd; ++it)
            {
                largest = std::max(largest, it->second - it->first);
                if (const uint32_t place = Place(it->first, it->second, size, alignment, fromEnd))
                {
                    found = it;
                    address = place;
                    if (!fromEnd)
                        break; // the last one is wanted otherwise
                }
            }
            if (found == m_free.end())
            {
                m_largest[region] = largest;
                continue;
            }
            const auto [begin, end] = *found;
            m_free.erase(found);
            m_totalFree -= end - begin;
            const Block block{ address - BlockHeader, address + size };
            if (block.begin > begin)
                AddFree(begin, block.begin);
            if (block.end < end)
                AddFree(block.end, end);
            m_used.emplace(address, block);
            return address;
        }
        return 0;
    }

    bool ExpandedHeap::Free(uint32_t address)
    {
        std::lock_guard lock(m_mutex);
        const auto used = m_used.find(address);
        if (used == m_used.end())
            return false;
        auto [begin, end] = used->second;
        m_used.erase(used);
        auto next = m_free.lower_bound(begin);
        if (next != m_free.end() && next->first == end)
        {
            end = next->second;
            m_totalFree -= next->second - next->first;
            next = m_free.erase(next);
        }
        if (next != m_free.begin())
        {
            const auto previous = std::prev(next);
            if (previous->second == begin)
            {
                begin = previous->first;
                m_totalFree -= previous->second - previous->first;
                m_free.erase(previous);
            }
        }
        AddFree(begin, end);
        return true;
    }

    uint32_t ExpandedHeap::SizeOf(uint32_t address) const
    {
        std::lock_guard lock(m_mutex);
        const auto used = m_used.find(address);
        return used != m_used.end() ? used->second.end - address : 0;
    }

    uint32_t ExpandedHeap::LargestAlloc(int32_t align) const
    {
        const uint32_t alignment = Magnitude(align, Granularity);
        std::lock_guard lock(m_mutex);
        uint32_t largest = 0;
        for (const auto& [begin, end] : m_free)
        {
            const uint64_t address = AlignUp(uint64_t(begin) + BlockHeader, alignment);
            if (address < end)
                largest = std::max(largest, uint32_t(end - address));
        }
        return largest;
    }

    uint32_t ExpandedHeap::TotalFree() const
    {
        std::lock_guard lock(m_mutex);
        return m_totalFree;
    }

    uint32_t FrameHeap::Alloc(uint32_t size, int32_t align)
    {
        const uint32_t alignment = Magnitude(align, 4);
        std::lock_guard lock(m_mutex);
        const uint64_t bytes = AlignUp(std::max(size, 1u), 4);
        if (bytes > m_tail - m_head)
            return 0;
        if (align < 0)
        {
            const uint32_t address = uint32_t(m_tail - bytes) & ~(alignment - 1);
            if (address < m_head)
                return 0;
            m_tail = address;
            return address;
        }
        const uint64_t address = AlignUp(m_head, alignment);
        if (address + bytes > m_tail)
            return 0;
        m_head = uint32_t(address + bytes);
        return uint32_t(address);
    }

    void FrameHeap::Free(uint32_t mode)
    {
        std::lock_guard lock(m_mutex);
        if (mode & 1)
            m_head = m_begin;
        if (mode & 2)
            m_tail = m_end;
    }

    uint32_t FrameHeap::LargestAlloc(int32_t align) const
    {
        const uint32_t alignment = Magnitude(align, 4);
        std::lock_guard lock(m_mutex);
        const uint64_t address = AlignUp(m_head, alignment);
        return address < m_tail ? uint32_t(m_tail - address) : 0;
    }
}
