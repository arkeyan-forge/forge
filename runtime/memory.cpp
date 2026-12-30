#include "memory.h"
#include "host/log_problem.h"
#include "host/machine_state.h"
#include "platform/platform.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstdlib>

GuestMemory g_memory;
GuestHeap g_virtualHeap4K(0x00010000, 0x40000000, 0x1000);
GuestHeap g_virtualHeap64K(0x40000000, 0x70000000, 0x10000);
GuestHeap g_physicalHeap(0x00010000, 0x20000000, 0x1000); // offset 0 would read as a failed allocation

static constexpr uint64_t GuestMemorySize = 0x100000000ull;
static constexpr uint64_t TailGuardSize = 0x10000;
static constexpr uint32_t SystemHeapBegin = 0x70000000;
static constexpr uint32_t SystemHeapEnd = 0x80000000;

void GuestMemory::Reserve()
{
    base = PlatformReserveMemory(GuestMemorySize + TailGuardSize);
    if (base == nullptr)
    {
        LogError("memory", "cannot reserve 4 GB of address space for guest memory");
        LogExit(1); // before any guest thread: nothing to join
    }

    // Nothing is mapped at the bottom of the console's address space: trap null pointer accesses.
    PlatformProtectNoAccess(base, 0x10000);
    // A guest pointer plus a guest length past 0xFFFFFFFF (memory a remote player's repair can write) faults here
    // instead of reaching the host memory after the block.
    PlatformProtectNoAccess(base + GuestMemorySize, TailGuardSize);

    m_systemNext = SystemHeapBegin;
}

uint32_t GuestMemory::SystemAlloc(uint32_t size, uint32_t align)
{
    std::lock_guard lock(m_mutex);

    uint32_t address = (m_systemNext + align - 1) & ~(align - 1);
    if (uint64_t(address) + size > SystemHeapEnd)
    {
        fprintf(stderr, "System heap exhausted allocating 0x%X bytes\n", size);
        abort();
    }

    m_systemNext = address + size;
    return address;
}

GuestHeap::GuestHeap(uint32_t begin, uint32_t end, uint32_t pageSize) : m_begin(begin), m_end(end), m_pageSize(pageSize)
{
    m_free.emplace(begin, end - begin);
}

uint32_t GuestHeap::Alloc(uint32_t size, uint32_t align, uint32_t address, uint32_t minAddress, uint32_t maxAddress)
{
    std::lock_guard lock(m_mutex);

    size = (size + m_pageSize - 1) & ~(m_pageSize - 1);
    align = align > m_pageSize ? align : m_pageSize;
    // The heap splits only at page boundaries, and the rounding below is a mask: anything else is refused.
    if (size == 0 || !std::has_single_bit(align) || (address & (m_pageSize - 1)) != 0)
        return 0;
    const uint64_t minPage = (uint64_t(minAddress) + m_pageSize - 1) & ~uint64_t(m_pageSize - 1);

    for (auto it = m_free.begin(); it != m_free.end(); ++it)
    {
        auto [blockBase, blockSize] = *it;
        uint64_t blockEnd = uint64_t(blockBase) + blockSize;
        uint64_t start = address != 0 ? address : std::max<uint64_t>(blockBase, minPage);
        uint64_t base = address != 0 ? start : (start + align - 1) & ~uint64_t(align - 1);
        if (base < blockBase || base + size > blockEnd)
            continue;
        if (base + size - 1 > maxAddress)
            break; // the free blocks are in address order: every later one ends higher

        m_free.erase(it);
        if (base > blockBase)
            m_free.emplace(blockBase, uint32_t(base - blockBase));
        if (base + size < blockEnd)
            m_free.emplace(uint32_t(base + size), uint32_t(blockEnd - base - size));

        m_used.emplace(uint32_t(base), size);
        m_usedBytes.fetch_add(size, std::memory_order_relaxed);
        g_allocationChanges.fetch_add(1, std::memory_order_release);
        return uint32_t(base);
    }

    return 0;
}

uint32_t GuestHeap::Free(uint32_t address, uint32_t window)
{
    std::lock_guard lock(m_mutex);

    auto used = m_used.find(address);
    if (used == m_used.end())
        return 0;

    uint32_t base = used->first;
    uint32_t size = used->second;
    const uint32_t freedSize = size;
    m_used.erase(used);
    m_usedBytes.fetch_sub(size, std::memory_order_relaxed);
    g_allocationChanges.fetch_add(1, std::memory_order_release);
    memset(g_memory.Translate(window | base), 0, size);

    // Coalesce with the neighbouring free blocks.
    auto next = m_free.lower_bound(base);
    if (next != m_free.end() && next->first == base + size)
    {
        size += next->second;
        next = m_free.erase(next);
    }
    if (next != m_free.begin())
    {
        auto previous = std::prev(next);
        if (previous->first + previous->second == base)
        {
            base = previous->first;
            size += previous->second;
            m_free.erase(previous);
        }
    }
    m_free.emplace(base, size);

    return freedSize;
}

uint32_t GuestHeap::FindAllocation(uint32_t address, uint32_t* size) const
{
    std::lock_guard lock(m_mutex);

    auto it = m_used.upper_bound(address);
    if (it == m_used.begin())
        return 0;

    --it;
    if (address >= it->first + it->second)
        return 0;

    if (size != nullptr)
        *size = it->second;
    return it->first;
}

bool GuestHeap::Holds(uint32_t address, uint64_t size) const
{
    uint32_t allocationSize = 0;
    uint32_t base = FindAllocation(address, &allocationSize);
    return base != 0 && uint64_t(address) + size <= uint64_t(base) + allocationSize;
}

uint32_t GuestHeap::NextAllocation(uint32_t address, uint32_t* size) const
{
    std::lock_guard lock(m_mutex);
    const auto it = AllocationAtOrAfter(m_used, address);
    if (it == m_used.end())
        return 0;
    if (size != nullptr)
        *size = it->second;
    return it->first;
}

void GuestHeap::ForEachAllocation(const std::function<void(uint32_t base, uint32_t size)>& visit) const
{
    std::map<uint32_t, uint32_t> used;
    {
        std::lock_guard lock(m_mutex);
        used = m_used;
    }
    for (const auto& [base, size] : used)
        visit(base, size);
}

GuestMemoryUse ReadGuestMemoryUse() { return { g_physicalHeap.UsedBytes(), g_physicalHeap.SizeBytes() }; }
