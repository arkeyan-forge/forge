// The heaps: MEM1 and the foreground bucket are frame heaps, MEM2 (what the executable leaves) an expanded one, as the
// console sets them up. A heap's handle is a header in guest memory: the game reads its tag and its bounds there.
#include "wiiu/coreinit/heap.h"
#include "wiiu/coreinit/thread.h"
#include <cstdio>
#include <memory>
#include <shared_mutex>

namespace wiiu::coreinit
{
    namespace
    {
        constexpr uint32_t HeaderSize = 0x60;
        constexpr uint32_t Tag = 0x00, Begin = 0x18, End = 0x1C;
        constexpr uint32_t ExpandedTag = 0x45585048, FrameTag = 0x46524D48; // "EXPH", "FRMH"
        constexpr uint32_t ZeroFill = 1;                                    // of the flags given at creation

        struct Heap
        {
            uint32_t begin = 0, end = 0, flags = 0;
            std::unique_ptr<ExpandedHeap> expanded; // or
            std::unique_ptr<FrameHeap> frame;
        };
        std::shared_mutex g_lock;
        std::unordered_map<uint32_t, Heap> g_heaps; // by handle; an entry stays where it is until it is destroyed
        uint32_t g_mem1 = 0, g_mem2 = 0, g_foreground = 0;

        uint32_t CreateHeap(uint32_t address, uint32_t size, uint32_t tag, uint32_t flags)
        {
            const uint32_t handle = (address + 3) & ~3u, end = (address + size) & ~3u;
            if (address == 0 || size < HeaderSize + 0x20 || end < handle)
                return 0;
            Heap heap{ (handle + HeaderSize + 0xF) & ~0xFu, end, flags, nullptr, nullptr };
            if (tag == ExpandedTag)
                heap.expanded = std::make_unique<ExpandedHeap>(heap.begin, end);
            else
                heap.frame = std::make_unique<FrameHeap>(heap.begin, end);
            memset(g_memory.Translate(handle), 0, HeaderSize);
            g_memory.Write<uint32_t>(handle + Tag, tag);
            g_memory.Write<uint32_t>(handle + Begin, heap.begin);
            g_memory.Write<uint32_t>(handle + End, end);
            std::unique_lock lock(g_lock);
            g_heaps.insert_or_assign(handle, std::move(heap));
            return handle;
        }

        Heap* Find(uint32_t handle)
        {
            std::shared_lock lock(g_lock);
            const auto it = g_heaps.find(handle);
            return it != g_heaps.end() ? &it->second : nullptr;
        }

        ExpandedHeap* Expanded(uint32_t handle, const char* call)
        {
            Heap* heap = Find(handle);
            if (heap == nullptr || heap->expanded == nullptr)
            {
                fprintf(stderr, "[wiiu] %s: 0x%08X is no expanded heap\n", call, handle);
                return nullptr;
            }
            return heap->expanded.get();
        }

        FrameHeap* Frame(uint32_t handle, const char* call)
        {
            Heap* heap = Find(handle);
            if (heap == nullptr || heap->frame == nullptr)
            {
                fprintf(stderr, "[wiiu] %s: 0x%08X is no frame heap\n", call, handle);
                return nullptr;
            }
            return heap->frame.get();
        }

        uint32_t AllocExpanded(uint32_t handle, uint32_t size, int32_t align, const char* call)
        {
            ExpandedHeap* heap = Expanded(handle, call);
            if (heap == nullptr)
                return 0;
            const uint32_t address = heap->Alloc(size, align);
            if (address == 0)
                fprintf(stderr, "[wiiu] %s(0x%08X, 0x%X, %d): no room (0x%X free, largest 0x%X)\n", call, handle, size,
                    align, heap->TotalFree(), heap->LargestAlloc(align));
            else if (Find(handle)->flags & ZeroFill)
                memset(g_memory.Translate(address), 0, size);
            return address;
        }

        void FreeExpanded(uint32_t handle, uint32_t address, const char* call)
        {
            ExpandedHeap* heap = address != 0 ? Expanded(handle, call) : nullptr;
            if (heap != nullptr && !heap->Free(address))
                fprintf(stderr, "[wiiu] %s: 0x%08X is no block of heap 0x%08X\n", call, address, handle);
        }
    } // namespace

    void InitHeaps()
    {
        const uint32_t dataEnd = (Image().dataEnd + 0xFFF) & ~0xFFFu;
        g_mem1 = CreateHeap(Mem1Base, Mem1Size, FrameTag, 0);
        g_mem2 = CreateHeap(dataEnd, Mem2End - dataEnd, ExpandedTag, 0);
        g_foreground = CreateHeap(ForegroundBase, ForegroundSize, FrameTag, 0);
    }
} // namespace wiiu::coreinit

namespace wiiu
{
    using namespace coreinit;

    WIIU_EXPORT(MEMGetBaseHeapHandle)
    {
        const uint32_t arena = ctx.r3.u32;
        Return(ctx, arena == 0 ? g_mem1 : arena == 1 ? g_mem2 : arena == 8 ? g_foreground : 0);
    }

    WIIU_EXPORT(MEMCreateExpHeapEx)
    {
        Return(ctx, CreateHeap(ctx.r3.u32, ctx.r4.u32, ExpandedTag, ctx.r5.u32 & 0xFFFF));
    }
    WIIU_EXPORT(MEMDestroyExpHeap)
    {
        const uint32_t handle = ctx.r3.u32;
        std::unique_lock lock(g_lock);
        if (g_heaps.erase(handle) != 0)
            g_memory.Write<uint32_t>(handle + Tag, 0);
        Return(ctx, handle); // the memory the heap was made in
    }
    WIIU_EXPORT(MEMAllocFromExpHeapEx)
    {
        Return(ctx, AllocExpanded(ctx.r3.u32, ctx.r4.u32, ctx.r5.s32, "MEMAllocFromExpHeapEx"));
    }
    WIIU_EXPORT(MEMFreeToExpHeap) { FreeExpanded(ctx.r3.u32, ctx.r4.u32, "MEMFreeToExpHeap"); }
    WIIU_EXPORT(MEMGetAllocatableSizeForExpHeapEx)
    {
        const ExpandedHeap* heap = Expanded(ctx.r3.u32, "MEMGetAllocatableSizeForExpHeapEx");
        Return(ctx, heap != nullptr ? heap->LargestAlloc(ctx.r4.s32) : 0);
    }
    WIIU_EXPORT(MEMGetTotalFreeSizeForExpHeap)
    {
        const ExpandedHeap* heap = Expanded(ctx.r3.u32, "MEMGetTotalFreeSizeForExpHeap");
        Return(ctx, heap != nullptr ? heap->TotalFree() : 0);
    }
    // Only the block is given: a heap may lie inside another one's block, whose own address is never the same.
    WIIU_EXPORT(MEMGetSizeForMBlockExpHeap)
    {
        const uint32_t address = ctx.r3.u32;
        std::shared_lock lock(g_lock);
        // The widest heap's answer: one made in a block that the game freed since, without destroying it, may still
        // know a block where the outer heap has another now.
        uint32_t size = 0, widest = 0;
        for (const auto& [handle, heap] : g_heaps)
            if (heap.expanded != nullptr && address >= heap.begin && address < heap.end &&
                heap.end - heap.begin > widest)
                if (const uint32_t found = heap.expanded->SizeOf(address); found != 0)
                {
                    size = found;
                    widest = heap.end - heap.begin;
                }
        Return(ctx, size);
    }

    WIIU_EXPORT(MEMAllocFromFrmHeapEx)
    {
        FrameHeap* heap = Frame(ctx.r3.u32, "MEMAllocFromFrmHeapEx");
        const uint32_t address = heap != nullptr ? heap->Alloc(ctx.r4.u32, ctx.r5.s32) : 0;
        if (heap != nullptr && address == 0)
            fprintf(stderr, "[wiiu] MEMAllocFromFrmHeapEx(0x%08X, 0x%X, %d): no room (largest 0x%X)\n", ctx.r3.u32,
                ctx.r4.u32, ctx.r5.s32, heap->LargestAlloc(ctx.r5.s32));
        Return(ctx, address);
    }
    WIIU_EXPORT(MEMFreeToFrmHeap)
    {
        if (FrameHeap* heap = Frame(ctx.r3.u32, "MEMFreeToFrmHeap"))
            heap->Free(ctx.r4.u32);
    }
    WIIU_EXPORT(MEMGetAllocatableSizeForFrmHeapEx)
    {
        const FrameHeap* heap = Frame(ctx.r3.u32, "MEMGetAllocatableSizeForFrmHeapEx");
        Return(ctx, heap != nullptr ? heap->LargestAlloc(ctx.r4.s32) : 0);
    }

    // The default heap's functions, called through pointers the library exports as data (InitRuntimeLibrary).
    WIIU_EXPORT(MEMAllocFromDefaultHeapEx)
    {
        Return(ctx, AllocExpanded(g_mem2, ctx.r3.u32, ctx.r4.s32, "MEMAllocFromDefaultHeapEx"));
    }
    WIIU_EXPORT(MEMAllocFromDefaultHeap)
    {
        Return(ctx, AllocExpanded(g_mem2, ctx.r3.u32, 4, "MEMAllocFromDefaultHeap"));
    }
    WIIU_EXPORT(MEMFreeToDefaultHeap) { FreeExpanded(g_mem2, ctx.r3.u32, "MEMFreeToDefaultHeap"); }
}
