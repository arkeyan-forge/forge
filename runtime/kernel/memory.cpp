#include "memory.h"
#include "kernel/address_protect.h"
#include "kernel/alloc_log.h"
#include "kernel/free_virtual.h"
#include "kernel/page_states.h"
#include "netplay/events.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <ppc_config.h>
#include <ppc_context.h>

namespace
{
    // The probe's event log (ARKEYAN_NETPLAY_EVENTS): the order and addresses of the kernel's allocations, which follow
    // the order in which the guest's threads ask.
    void NoteAllocation(const char* what, uint32_t address, uint32_t size)
    {
        if (!netplay::g_events.load(std::memory_order_acquire))
            return;
        char detail[48];
        snprintf(detail, sizeof(detail), "%s 0x%08X 0x%X", what, address, size);
        netplay::NoteEvent("memory", detail);
    }

    constexpr uint32_t StatusSuccess = 0;
    constexpr uint32_t StatusNoMemory = 0xC0000017;

    constexpr uint32_t MemCommit = 0x1000;
    constexpr uint32_t MemLargePages = 0x20000000;
    constexpr uint32_t Mem16MBPages = 0x80000000;
    constexpr uint32_t PageReadWrite = 0x04;

    constexpr uint32_t PhysicalMask = 0x1FFFFFFF;
    constexpr uint32_t PhysicalWindowsBase = 0xA0000000;
    constexpr uint32_t E0WindowOffset = 0x1000;

    // The window each physical allocation is addressed through, by physical base. The windows don't alias, so
    // hardware handed a physical address (XMA) needs it to find the guest address the title reads and writes.
    std::mutex g_windowMutex;
    std::map<uint32_t, uint32_t> g_physicalWindows;
    // What MmQueryAddressProtect answers for each physical allocation (kernel/address_protect.h), by physical base.
    kernel::PhysicalProtects g_physicalProtects;
    // The virtual heaps' pages reserved but not committed (kernel/page_states.h), for NtQueryVirtualMemory.
    std::mutex g_pageStatesMutex;
    kernel::ReservedPages g_reservedPages;
    // Bumped when a physical allocation is freed: PhysicalToGuest's per-thread cache holds for one generation.
    std::atomic<uint32_t> g_windowGeneration;

    uint32_t WindowAddress(uint32_t window, uint32_t physical)
    {
        // As on the console, the 0xE0000000 window (4 KB pages) addresses physical memory 0x1000 bytes further on.
        return window == 0xE0000000 ? 0xE0000000 | (physical - E0WindowOffset) : window | physical;
    }

    GuestHeap& VirtualHeapFor(uint32_t address, uint32_t allocationType)
    {
        if (address != 0)
            return g_virtualHeap64K.Contains(address) ? g_virtualHeap64K : g_virtualHeap4K;
        return (allocationType & MemLargePages) ? g_virtualHeap64K : g_virtualHeap4K;
    }

    // Allocation base containing `address` in whichever heap owns it, 0 if none.
    uint32_t FindAllocation(uint32_t address, uint32_t* size)
    {
        if (address >= PhysicalWindowsBase)
        {
            uint32_t offset = g_physicalHeap.FindAllocation(address & PhysicalMask, size);
            return offset != 0 ? (address & ~PhysicalMask) | offset : 0;
        }
        return VirtualHeapFor(address, 0).FindAllocation(address, size);
    }
}

uint32_t PhysicalAlloc(uint32_t size, uint32_t alignment, uint32_t window, uint32_t minPhysical, uint32_t maxPhysical)
{
    uint32_t physical = g_physicalHeap.Alloc(size, alignment, 0, minPhysical, maxPhysical);
    if (physical == 0)
        return 0;

    std::lock_guard lock(g_windowMutex);
    g_physicalWindows[physical] = window;
    // The heap counted the block before its window was known: a plan made in between left it out.
    g_allocationChanges.fetch_add(1, std::memory_order_release);
    return window | physical;
}

uint32_t PhysicalToGuest(uint32_t physical)
{
    physical &= PhysicalMask;

    // Every draw translates its vertex, index and texture addresses, most of them in a few allocations (the vertex
    // ring buffer): remember the allocations used last per thread, most recent first.
    struct Allocation
    {
        uint32_t base = 0, size = 0, window = 0;
    };
    constexpr uint32_t CacheSize = 8;
    thread_local Allocation cache[CacheSize];
    thread_local uint32_t cacheGeneration = ~0u;
    uint32_t generation = g_windowGeneration.load(std::memory_order_acquire);
    if (cacheGeneration != generation)
    {
        for (Allocation& allocation : cache)
            allocation = {};
        cacheGeneration = generation;
    }
    for (uint32_t i = 0; i < CacheSize; i++)
    {
        if (physical - cache[i].base < cache[i].size)
        {
            Allocation found = cache[i];
            std::copy_backward(cache, cache + i, cache + i + 1);
            cache[0] = found;
            return WindowAddress(found.window, physical);
        }
    }

    std::lock_guard lock(g_windowMutex);
    uint32_t size = 0;
    auto window = g_physicalWindows.find(g_physicalHeap.FindAllocation(physical, &size));
    if (window == g_physicalWindows.end())
        return 0;
    std::copy_backward(cache, cache + CacheSize - 1, cache + CacheSize);
    cache[0] = { window->first, size, window->second };
    return WindowAddress(window->second, physical);
}

PPC_FUNC(__imp__NtAllocateVirtualMemory)
{
    uint32_t baseAddressPointer = ctx.r3.u32;
    uint32_t regionSizePointer = ctx.r4.u32;
    uint32_t allocationType = ctx.r5.u32;

    uint32_t requested = g_memory.Read<uint32_t>(baseAddressPointer);
    GuestHeap& heap = VirtualHeapFor(requested, allocationType);
    uint32_t pageSize = heap.PageSize();
    uint32_t alignedBase = requested & ~(pageSize - 1);
    // 64 bits: a size near 4 GB must not wrap to a small one.
    uint64_t wanted =
        (uint64_t(g_memory.Read<uint32_t>(regionSizePointer)) + (requested - alignedBase) + pageSize - 1) &
        ~uint64_t(pageSize - 1);
    uint32_t size = uint32_t(wanted);

    uint32_t address;
    bool inReservation = false;
    if (wanted > heap.SizeBytes())
        address = 0;
    else if (alignedBase == 0)
        address = heap.Alloc(size);
    else if (heap.FindAllocation(alignedBase) != 0)
    {
        address = heap.Holds(alignedBase, size) ? alignedBase : 0; // committing pages of an earlier reservation
        inReservation = true;
    }
    else
        address = heap.Alloc(size, 0, alignedBase);

    if (address == 0)
    {
        fprintf(stderr, "[kernel] NtAllocateVirtualMemory: out of memory (base 0x%08X size 0x%08X)\n", requested, size);
        AllocLog(
            ctx, "NtAllocateVirtualMemory (base, size, type; status)", requested, size, allocationType, StatusNoMemory);
        ctx.r3.u64 = StatusNoMemory;
        return;
    }

    if (allocationType & MemCommit)
    {
        std::lock_guard lock(g_pageStatesMutex);
        g_reservedPages.Commit(address, size);
    }
    else if (!inReservation)
    {
        std::lock_guard lock(g_pageStatesMutex);
        g_reservedPages.Reserve(address, size);
    }

    g_memory.Write<uint32_t>(baseAddressPointer, address);
    g_memory.Write<uint32_t>(regionSizePointer, size);
    AllocLog(ctx, "NtAllocateVirtualMemory (base, size, type; base)", requested, size, allocationType, address);
    NoteAllocation("virtual", address, size);
    ctx.r3.u64 = StatusSuccess;
}

PPC_FUNC(__imp__NtFreeVirtualMemory)
{
    uint32_t baseAddressPointer = ctx.r3.u32;
    uint32_t regionSizePointer = ctx.r4.u32;
    uint32_t freeType = ctx.r5.u32;

    uint32_t address = g_memory.Read<uint32_t>(baseAddressPointer);
    uint32_t regionSize = g_memory.Read<uint32_t>(regionSizePointer);
    GuestHeap& heap = VirtualHeapFor(address, 0);
    uint32_t blockSize = 0;
    uint32_t block = heap.FindAllocation(address, &blockSize);
    const kernel::FreeCheck check = kernel::CheckFree(freeType, address, regionSize, block, blockSize, heap.PageSize());

    if (check.status != StatusSuccess || check.partial)
    {
        // Once per kind of call, so a game that hits one shows it in the log without a line per frame.
        static std::atomic<uint32_t> logged{ 0 };
        const uint32_t kind = check.partial                                    ? 1u
                              : check.status == kernel::StatusInvalidParameter ? 2u
                              : check.status == kernel::StatusFreeVmNotAtBase  ? 4u
                              : freeType == kernel::MemDecommit                ? 8u
                                                                               : 16u;
        if ((logged.fetch_or(kind) & kind) == 0)
            fprintf(stderr, "[kernel] NtFreeVirtualMemory: %s (base 0x%08X size 0x%08X type 0x%X; status 0x%08X)\n",
                check.partial ? "partial release frees the whole block" : "refused", address, regionSize, freeType,
                check.status);
    }

    if (check.status == StatusSuccess && freeType == kernel::MemDecommit)
    {
        // Decommitted pages stay reserved and keep their contents here (on the console they become undefined).
        uint32_t pageSize = heap.PageSize();
        uint32_t begin = address & ~(pageSize - 1);
        uint64_t blockEnd = uint64_t(block) + blockSize;
        // Size 0 decommits from the base to the allocation's end.
        uint64_t end = regionSize == 0
                           ? blockEnd
                           : std::min<uint64_t>(
                                 (uint64_t(address) + regionSize + pageSize - 1) & ~uint64_t(pageSize - 1), blockEnd);
        if (end > begin)
        {
            std::lock_guard lock(g_pageStatesMutex);
            g_reservedPages.Reserve(begin, uint32_t(end - begin));
        }
    }
    else if (check.release)
    {
        uint32_t size = heap.Free(block);
        if (size != 0)
        {
            std::lock_guard lock(g_pageStatesMutex);
            g_reservedPages.Commit(block, size); // leaves the table
        }
        g_memory.Write<uint32_t>(regionSizePointer, size);
        NoteAllocation("free virtual", address, size);
    }

    ctx.r3.u64 = check.status;
}

PPC_FUNC(__imp__MmAllocatePhysicalMemoryEx)
{
    uint32_t size = ctx.r4.u32;
    uint32_t protect = ctx.r5.u32;
    uint32_t minAddress = ctx.r6.u32 & PhysicalMask;
    uint32_t maxAddress = ctx.r7.u32 & PhysicalMask;
    uint32_t alignment = ctx.r8.u32;

    // The page size picks the window the allocation is addressed through.
    uint32_t window = 0xE0000000;
    uint32_t pageSize = 0x1000;
    if (protect & MemLargePages)
    {
        window = 0xA0000000;
        pageSize = 0x10000;
    }
    else if (protect & Mem16MBPages)
    {
        window = 0xC0000000;
        pageSize = 0x1000000;
    }

    // The 0xE0000000 window addresses physical memory 0x1000 bytes further on (see PhysicalToGuest): reserve that page
    // too, so the physical range the GPU sees never overlaps the next allocation.
    uint32_t reserved = RoundToPages(uint64_t(size) + (window == 0xE0000000 ? E0WindowOffset : 0), pageSize);
    uint32_t address = reserved == 0 ? 0
                                     : PhysicalAlloc(reserved, alignment > pageSize ? alignment : pageSize, window,
                                           minAddress, maxAddress);
    if (address == 0)
    {
        fprintf(stderr, "[kernel] MmAllocatePhysicalMemoryEx: no room (size 0x%08X, range 0x%08X-0x%08X)\n", size,
            minAddress, maxAddress);
        AllocLog(ctx, "MmAllocatePhysicalMemoryEx (size, min, max)", size, minAddress, maxAddress, 0);
        ctx.r3.u64 = 0;
        return;
    }

    {
        std::lock_guard lock(g_windowMutex);
        g_physicalProtects.Set(address & PhysicalMask, protect);
    }
    AllocLog(ctx, "MmAllocatePhysicalMemoryEx (size, protect, alignment)", size, protect, alignment, address);
    NoteAllocation("physical", address, size);
    ctx.r3.u64 = address;
}

PPC_FUNC(__imp__MmFreePhysicalMemory)
{
    uint32_t physical = ctx.r4.u32 & PhysicalMask;
    uint32_t window = ctx.r4.u32 & ~PhysicalMask;
    {
        std::lock_guard lock(g_windowMutex);
        auto allocated = g_physicalWindows.find(physical);
        if (allocated != g_physicalWindows.end())
        {
            window = allocated->second;
            g_physicalWindows.erase(allocated);
        }
        g_physicalProtects.Erase(physical);
        g_windowGeneration.fetch_add(1, std::memory_order_release);
    }
    g_physicalHeap.Free(physical, window);
    NoteAllocation("free physical", physical, 0);
}

// (type, physical address, size, protect): engine 1 of the title's XMA code maps its hardware contexts this way.
// The context array is ordinary guest memory here, so hand back the address the allocation is used through.
PPC_FUNC(__imp__MmMapIoSpace) { ctx.r3.u64 = PhysicalToGuest(ctx.r4.u32); }

PPC_FUNC(__imp__MmGetPhysicalAddress)
{
    uint32_t address = ctx.r3.u32;
    ctx.r3.u64 = (address & PhysicalMask) + (address >= 0xE0000000 ? E0WindowOffset : 0);
}

PPC_FUNC(__imp__MmQueryAllocationSize)
{
    uint32_t size = 0;
    FindAllocation(ctx.r3.u32, &size);
    AllocLog(ctx, "MmQueryAllocationSize (address; size)", ctx.r3.u32, 0, 0, size);
    ctx.r3.u64 = size;
}

PPC_FUNC(__imp__MmQueryAddressProtect)
{
    uint32_t address = ctx.r3.u32;
    bool image = address >= PPC_IMAGE_BASE && address < PPC_IMAGE_BASE + PPC_IMAGE_SIZE;
    uint32_t protect = image || FindAllocation(address, nullptr) != 0 ? PageReadWrite : 0;
    if (protect != 0 && address >= PhysicalWindowsBase)
    {
        std::lock_guard lock(g_windowMutex);
        protect = g_physicalProtects.Get(g_physicalHeap.FindAllocation(address & PhysicalMask));
    }
    AllocLog(ctx, "MmQueryAddressProtect (address; protect)", address, 0, 0, protect);
    ctx.r3.u64 = protect;
}

// NtQueryVirtualMemory(address, MEMORY_BASIC_INFORMATION* out, debug memory flag): base address, allocation base,
// allocation protect, region size, state, protect, type (7 words). A page of an allocation is MEM_COMMIT or MEM_RESERVE
// (g_reservedPages), the region the run of pages in that state up to the allocation's end; elsewhere MEM_FREE, one
// page. Swap Force's XAPI heap creation (sub_82F45998) asks it whether its initial region is committed or only
// reserved: without an answer it built the heap at address 0. Layout and statuses as in Xenia (BSD).
PPC_FUNC(__imp__NtQueryVirtualMemory)
{
    constexpr uint32_t MemReserve = 0x2000, MemFree = 0x10000, MemPrivate = 0x20000, MemImage = 0x1000000;
    constexpr uint32_t StatusInvalidParameter = 0xC000000D;
    uint32_t address = ctx.r3.u32;
    uint32_t info = ctx.r4.u32;
    if (info == 0)
    {
        ctx.r3.u64 = StatusInvalidParameter;
        return;
    }
    uint32_t page = address & ~0xFFFu, allocation = 0, size = 0, type = MemPrivate;
    if (address >= PPC_IMAGE_BASE && address < PPC_IMAGE_BASE + PPC_IMAGE_SIZE)
    {
        allocation = PPC_IMAGE_BASE;
        size = PPC_IMAGE_SIZE;
        type = MemImage;
    }
    else
    {
        allocation = FindAllocation(address, &size);
    }
    bool used = allocation != 0;
    kernel::ReservedPages::Run run{ true, used ? allocation + size - page : 0x1000 };
    if (used && type == MemPrivate)
    {
        std::lock_guard lock(g_pageStatesMutex);
        run = g_reservedPages.Query(page, uint64_t(allocation) + size);
    }
    uint32_t state = !used ? MemFree : run.committed ? MemCommit : MemReserve;
    uint32_t protect = used && run.committed ? PageReadWrite : 0;
    uint32_t words[7] = { page, used ? allocation : 0, used ? PageReadWrite : 0, run.size, state, protect,
        used ? type : 0 };
    for (int i = 0; i < 7; i++)
        g_memory.Write<uint32_t>(info + 4 * i, words[i]);
    AllocLog(ctx, "NtQueryVirtualMemory (address; region size, state)", address, words[3], words[4], StatusSuccess);
    ctx.r3.u64 = StatusSuccess;
}

// MmQueryStatistics(MM_STATISTICS*): the caller sets the size field (first) to 104. Layout as in Xenia (BSD): size,
// total physical pages, kernel pages, a title section and a system section (available pages, total and reserved
// virtual bytes, physical, pool, stack, image, heap, virtual, page-table and cache pages), highest physical page.
// 512 MB of 4 KB pages; the title's used pages are everything allocated in the guest heaps, the rest is available.
PPC_FUNC(__imp__MmQueryStatistics)
{
    constexpr uint32_t StatisticsSize = 104;
    constexpr uint32_t StatusInvalidParameter = 0xC000000D;
    constexpr uint32_t StatusBufferTooSmall = 0xC0000023;
    constexpr uint32_t TotalPages = 0x20000;
    constexpr uint32_t KernelPages = 0x100;
    constexpr uint32_t TitleSection = 12;

    uint32_t stats = ctx.r3.u32;
    if (stats == 0)
    {
        ctx.r3.u64 = StatusInvalidParameter;
        return;
    }
    if (g_memory.Read<uint32_t>(stats) != StatisticsSize)
    {
        ctx.r3.u64 = StatusBufferTooSmall;
        return;
    }

    uint64_t usedBytes = 0;
    for (const GuestHeap* heap : { &g_physicalHeap, &g_virtualHeap4K, &g_virtualHeap64K })
        heap->ForEachAllocation([&](uint32_t, uint32_t size) { usedBytes += size; });
    uint32_t usedPages = uint32_t(std::min<uint64_t>(usedBytes / 0x1000, TotalPages - KernelPages));

    memset(g_memory.Translate(stats), 0, StatisticsSize);
    auto title = [&](uint32_t field, uint32_t value) {
        g_memory.Write<uint32_t>(stats + TitleSection + field * 4, value);
    };
    g_memory.Write<uint32_t>(stats + 0, StatisticsSize);
    g_memory.Write<uint32_t>(stats + 4, TotalPages);
    g_memory.Write<uint32_t>(stats + 8, KernelPages);
    title(0, TotalPages - KernelPages - usedPages); // available pages
    title(1, 0x2FFE0000); // total virtual bytes (Xenia's figure)
    title(2, uint32_t(std::min<uint64_t>(usedBytes, 0xFFFFFFFF))); // reserved virtual bytes
    title(3, usedPages); // physical pages
    title(4, 0x10); // pool
    title(5, 0x100); // stack
    title(6, uint32_t(PPC_IMAGE_SIZE / 0x1000)); // image
    title(7, 0x100); // heap
    title(8, 0x100); // virtual
    title(9, 0x100); // page table
    title(10, 0x100); // cache
    g_memory.Write<uint32_t>(stats + StatisticsSize - 4, TotalPages - 1); // highest physical page
    AllocLog(ctx, "MmQueryStatistics (; total pages, available pages)", 0, TotalPages,
        TotalPages - KernelPages - usedPages, StatusSuccess);
    ctx.r3.u64 = StatusSuccess;
}
