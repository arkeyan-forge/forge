#include "guest.h"
#include "arm_context.h"
#include "platform/platform.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <utility>
#include <set>
#include <vector>

ArmFunc** g_armFuncTable;
uint32_t g_armCodeBase, g_armCodeSize;

namespace android
{
    uint8_t* g_base;

    namespace
    {
        constexpr uint64_t AddressSpace = 0x100000000ull;
        constexpr uint32_t HostFunctions = 0x10000; // bytes of addresses below the image for AddFunction
        // The guest's address space past the image.
        constexpr uint32_t SmallBegin = 0x20000000, SmallEnd = 0x80000000;
        constexpr uint32_t LargeBegin = 0x80000000, LargeEnd = 0xF0000000;
        constexpr uint32_t LargeSize = 1 << 20;
        constexpr uint32_t HeaderSize = 8; // the block's size, then Magic
        constexpr uint32_t Magic = 0x41424C4B, FreeMagic = 0x46524545;
        // An aligned address inside a block: its own header holds its distance from the block's address.
        constexpr uint32_t AlignedMagic = 0x414C474E;

        std::vector<ArmFunc*> g_table;
        std::mutex g_replacedMutex;
        std::map<uint32_t, ArmFunc*> g_replaced; // by an address the table cannot hold
        std::atomic<uint32_t> g_nextFunction;
        std::atomic<uint32_t> g_nextThread{ 1 };
        thread_local Thread* t_thread;
        std::mutex g_allThreadsMutex;
        std::vector<const Thread*> g_allThreads; // never freed, for LogThreads

        // Blocks under 1 MB come from lists by size, four sizes to each power of two, and go back to them; the others
        // from a map of free ranges.
        // shortcut: one lock, and small blocks never merge; split the lists per thread if it shows in a profile.
        class Heap
        {
        public:
            uint32_t Allocate(uint32_t size)
            {
                if (size > LargeEnd - LargeBegin - 0x1000)
                    return 0;
                std::lock_guard lock(m_mutex);
                uint32_t block, room;
                if (size + HeaderSize >= LargeSize)
                {
                    room = (size + HeaderSize + 0xFFF) & ~0xFFFu;
                    block = TakeLarge(room);
                }
                else
                {
                    const uint32_t list = List(size + HeaderSize, room);
                    block = m_lists[list];
                    if (block != 0)
                        m_lists[list] = arm::Load<uint32_t>(g_base, block + HeaderSize);
                    else if (SmallEnd - m_next >= room)
                    {
                        block = m_next;
                        m_next += room;
                    }
                }
                if (block == 0)
                    return 0;
                arm::Store<uint32_t>(g_base, block, room);
                arm::Store<uint32_t>(g_base, block + 4, Magic);
                return block + HeaderSize;
            }

            void Free(uint32_t address)
            {
                const uint32_t block = address - HeaderSize;
                std::lock_guard lock(m_mutex);
                if (address < SmallBegin || address >= LargeEnd || arm::Load<uint32_t>(g_base, block + 4) != Magic)
                {
                    Log("free of %08X, which is not a block in use", address);
                    return;
                }
                const uint32_t room = arm::Load<uint32_t>(g_base, block);
                arm::Store<uint32_t>(g_base, block + 4, FreeMagic);
                if (room >= LargeSize)
                {
                    GiveLarge(block, room);
                    return;
                }
                uint32_t same;
                const uint32_t list = List(room, same);
                arm::Store<uint32_t>(g_base, address, m_lists[list]);
                m_lists[list] = block;
            }

        private:
            static uint32_t List(uint32_t size, uint32_t& room)
            {
                if (size <= 256)
                {
                    room = (size + 15) & ~15u;
                    return room / 16;
                }
                const uint32_t power = uint32_t(std::bit_width(size - 1)) - 1; // size is in (2^power, 2^(power + 1)]
                const uint32_t quarter = 1u << (power - 2);
                const uint32_t quarters = (size - (1u << power) + quarter - 1) / quarter; // 1 to 4
                room = (1u << power) + quarters * quarter;
                return 17 + (power - 8) * 4 + quarters - 1;
            }
            uint32_t TakeLarge(uint32_t room)
            {
                for (auto it = m_free.begin(); it != m_free.end(); ++it)
                    if (it->second >= room)
                    {
                        const uint32_t block = it->first, left = it->second - room;
                        m_free.erase(it);
                        if (left != 0)
                            m_free.emplace(block + room, left);
                        return block;
                    }
                return 0;
            }
            void GiveLarge(uint32_t block, uint32_t room)
            {
                auto next = m_free.lower_bound(block);
                if (next != m_free.end() && block + room == next->first)
                {
                    room += next->second;
                    next = m_free.erase(next);
                }
                if (next != m_free.begin())
                    if (auto before = std::prev(next); before->first + before->second == block)
                    {
                        before->second += room;
                        return;
                    }
                m_free.emplace(block, room);
            }

            std::mutex m_mutex;
            uint32_t m_next = SmallBegin;
            std::array<uint32_t, 80> m_lists{};
            std::map<uint32_t, uint32_t> m_free{ { LargeBegin, LargeEnd - LargeBegin } };
        };
        Heap g_heap;
    }

    void Log(const char* format, ...)
    {
        static std::mutex mutex;
        std::lock_guard lock(mutex);
        va_list arguments;
        va_start(arguments, format);
        fprintf(stderr, "[android] ");
        vfprintf(stderr, format, arguments);
        fputc('\n', stderr);
        va_end(arguments);
    }

    void StartProcess(const std::filesystem::path& imagePath)
    {
        g_base = PlatformReserveMemory(AddressSpace);
        std::ifstream file(imagePath, std::ios::binary);
        if (g_base == nullptr ||
            !file.read(reinterpret_cast<char*>(g_base) + g_armLayout.imageBase, std::streamsize(g_armLayout.imageSize)))
        {
            fprintf(stderr, "Cannot load the game's program\n");
            std::_Exit(1);
        }
        PlatformProtectNoAccess(g_base, 0x10000);
        // The table also covers the imports, just below the code, and the host functions, below them.
        g_armCodeBase = g_armLayout.codeBase - HostFunctions;
        g_armCodeSize = g_armLayout.codeSize + HostFunctions;
        g_nextFunction = g_armCodeBase;
        g_table.assign(g_armCodeSize / 2, ArmBadCall);
        for (const ArmFuncMapping* f = g_armFunctions; f->host != nullptr; f++)
            g_table[((f->guest & ~1u) - g_armCodeBase) / 2] = f->host;
        g_armFuncTable = g_table.data();
    }

    void RunInitializers()
    {
        for (const uint32_t* function = g_armInitializers; *function != 0; function++)
            Call(*function, {});
    }

    uint32_t AddFunction(ArmFunc* function)
    {
        const uint32_t address = g_nextFunction.fetch_add(4);
        if (address >= g_armLayout.codeBase)
            abort();
        g_table[((address & ~1u) - g_armCodeBase) / 2] = function;
        return address;
    }

    ArmFunc* ReplaceFunction(uint32_t address, ArmFunc* function)
    {
        if ((address & ~1u) - g_armCodeBase < g_armCodeSize)
        {
            ArmFunc* const was = std::exchange(g_table[((address & ~1u) - g_armCodeBase) / 2], function);
            return was == ArmBadCall ? nullptr : was;
        }
        std::lock_guard lock(g_replacedMutex);
        ArmFunc*& entry = g_replaced[address];
        return std::exchange(entry, function);
    }

    uint32_t Allocate(uint32_t size) { return g_heap.Allocate(size); }
    namespace
    {
        // The address of the block an aligned address is in; any other is its own.
        uint32_t Unaligned(uint32_t address)
        {
            if (address >= SmallBegin + HeaderSize && address < LargeEnd &&
                arm::Load<uint32_t>(g_base, address - 4) == AlignedMagic)
                return address - arm::Load<uint32_t>(g_base, address - HeaderSize);
            return address;
        }
    }
    uint32_t AllocateAligned(uint32_t alignment, uint32_t size)
    {
        if (!std::has_single_bit(alignment) || uint64_t(size) + alignment + HeaderSize > UINT32_MAX)
            return 0;
        if (alignment <= HeaderSize)
            return Allocate(size);
        const uint32_t block = Allocate(size + alignment + HeaderSize);
        if (block == 0)
            return 0;
        const uint32_t address = (block + HeaderSize + alignment - 1) & ~(alignment - 1);
        arm::Store<uint32_t>(g_base, address - HeaderSize, address - block);
        arm::Store<uint32_t>(g_base, address - 4, AlignedMagic);
        return address;
    }
    void Free(uint32_t address)
    {
        if (address != 0)
            g_heap.Free(Unaligned(address));
    }
    uint32_t AllocationSize(uint32_t address)
    {
        if (address == 0)
            return 0;
        const uint32_t block = Unaligned(address);
        return arm::Load<uint32_t>(g_base, block - HeaderSize) - HeaderSize - (address - block);
    }
    uint32_t AllocateZeroed(uint32_t size)
    {
        const uint32_t address = Allocate(size);
        if (address != 0)
            memset(g_base + address, 0, size);
        return address;
    }
    uint32_t Reallocate(uint32_t address, uint32_t size)
    {
        if (address == 0)
            return Allocate(size);
        const uint32_t old = AllocationSize(address);
        if (size <= old && size >= old / 2)
            return address;
        const uint32_t moved = Allocate(size);
        if (moved != 0)
        {
            memcpy(g_base + moved, g_base + address, std::min(old, size));
            Free(address);
        }
        return moved;
    }
    uint32_t CopyString(const std::string& text)
    {
        const uint32_t address = Allocate(uint32_t(text.size()) + 1);
        if (address != 0)
            memcpy(g_base + address, text.c_str(), text.size() + 1);
        return address;
    }

    void LogThreads()
    {
        std::lock_guard lock(g_allThreadsMutex);
        for (const Thread* thread : g_allThreads)
        {
            // The words of its stack that are code addresses: its callers, and some left from earlier calls.
            std::string callers;
            for (uint32_t i = 0, found = 0; i < 1024 && found < 16; i++)
            {
                const uint32_t word = arm::Load<uint32_t>(g_base, thread->ctx.r[13] + i * 4);
                if (word - g_armLayout.codeBase >= g_armLayout.codeSize || (word & 3) != 0)
                    continue;
                char text[16];
                snprintf(text, sizeof(text), " %08X", word);
                callers += text;
                found++;
            }
            Log("thread %u (%s): last call from before %08X, stack%s", thread->id, thread->name.c_str(),
                thread->ctx.r[14], callers.c_str());
        }
    }

    Thread* FindThread(uint32_t id)
    {
        std::lock_guard lock(g_allThreadsMutex);
        for (const Thread* thread : g_allThreads)
            if (thread->id == id)
                return const_cast<Thread*>(thread);
        return nullptr;
    }

    void StandFor(Thread* thread) { t_thread = thread; }

    Thread& Current()
    {
        if (t_thread == nullptr)
        {
            // Never freed: the game may read another thread's stack after it ended.
            t_thread = new Thread;
            t_thread->id = g_nextThread++;
            std::lock_guard lock(g_allThreadsMutex);
            g_allThreads.push_back(t_thread);
            t_thread->stack = AllocateZeroed(DefaultStack);
            t_thread->ctx.r[13] = t_thread->stack + DefaultStack - 64;
            t_thread->ctx.r[13] &= ~7u;
            t_thread->ctx.tls = AllocateZeroed(0x200); // bionic's slots: [0] points at itself
            arm::Store<uint32_t>(g_base, t_thread->ctx.tls, t_thread->ctx.tls);
            t_thread->ctx.exclusiveAddress = 1;
            t_thread->errorNumber = AllocateZeroed(4);
        }
        return *t_thread;
    }

    void SetErrno(int value) { arm::Store<uint32_t>(g_base, Current().errorNumber, uint32_t(value)); }

    uint32_t Call(uint32_t function, std::initializer_list<uint32_t> arguments)
    {
        return Call(function, std::span<const uint32_t>(arguments.begin(), arguments.size()));
    }
    uint32_t Call(uint32_t function, std::span<const uint32_t> arguments)
    {
        ArmContext& ctx = Current().ctx;
        const uint32_t stack = ctx.r[13], link = ctx.r[14];
        const uint32_t onStack = arguments.size() > 4 ? uint32_t(arguments.size()) - 4 : 0;
        ctx.r[13] = (stack - onStack * 4) & ~7u;
        uint32_t slot = 0;
        for (const uint32_t argument : arguments)
        {
            if (slot < 4)
                ctx.r[slot] = argument;
            else
                arm::Store<uint32_t>(g_base, ctx.r[13] + (slot - 4) * 4, argument);
            slot++;
        }
        ctx.r[14] = 0;
        arm::Target(ctx, function)(ctx, g_base);
        ctx.r[13] = stack;
        ctx.r[14] = link;
        return ctx.r[0];
    }
}

using namespace android;

extern "C" void ArmBadCall(ArmContext& __restrict ctx, uint8_t*)
{
    // Linux's helpers for ARM user code, at fixed addresses (the kernel's kuser_helpers): older compilers' atomic
    // operations call them. Each returns 0 when it stored.
    switch (ctx.r[15])
    {
    case 0xFFFF0F60: // __kuser_cmpxchg64(old, new, address), the two values by address
    {
        uint64_t expected = arm::Load<uint64_t>(g_base, ctx.r[0]);
        std::atomic_ref<uint64_t> value(*Host<uint64_t>(ctx.r[2]));
        ctx.r[0] = value.compare_exchange_strong(expected, arm::Load<uint64_t>(g_base, ctx.r[1])) ? 0 : 1;
        return;
    }
    case 0xFFFF0FA0: // __kuser_memory_barrier
        std::atomic_thread_fence(std::memory_order_seq_cst);
        return;
    case 0xFFFF0FC0: // __kuser_cmpxchg(old, new, address)
    {
        uint32_t expected = ctx.r[0];
        std::atomic_ref<uint32_t> value(*Host<uint32_t>(ctx.r[2]));
        ctx.r[0] = value.compare_exchange_strong(expected, ctx.r[1]) ? 0 : 1;
        return;
    }
    case 0xFFFF0FE0: // __kuser_get_tls
        ctx.r[0] = ctx.tls;
        return;
    default: break;
    }
    ArmFunc* replaced = nullptr;
    {
        std::lock_guard lock(g_replacedMutex);
        if (const auto it = g_replaced.find(ctx.r[15]); it != g_replaced.end())
            replaced = it->second;
    }
    if (replaced != nullptr)
    {
        replaced(ctx, g_base);
        return;
    }
    Log("a call to %08X, where there is no function (from before %08X)", ctx.r[15], ctx.r[14]);
    fflush(nullptr);
    std::_Exit(3);
}

extern "C" void ArmTrap(ArmContext& ctx, uint32_t address)
{
    Log("the game stopped itself at %08X (thread %s, r0 %08X, sp %08X)", address, Current().name.c_str(), ctx.r[0],
        ctx.r[13]);
    fflush(nullptr);
    std::_Exit(3);
}

extern "C" void ArmMissingImport(ArmContext& ctx, const char* name)
{
    static std::mutex mutex;
    static std::set<std::string> seen;
    {
        std::lock_guard lock(mutex);
        if (seen.insert(name).second)
            Log("%s is not implemented (r0 %08X r1 %08X r2 %08X, from before %08X)", name, ctx.r[0], ctx.r[1], ctx.r[2],
                ctx.r[14]);
    }
    ctx.r[0] = 0;
    ctx.r[1] = 0;
}

extern "C" jmp_buf* ArmSetjmpBuffer(ArmContext& ctx, uint32_t guest)
{
    Jump& jump = Current().jumps[guest];
    jump.ctx = ctx;
    // The registers in the guest's buffer too, as bionic keeps them: a garbage collector calls setjmp to find its
    // caller's registers in memory.
    for (uint32_t i = 4; i < 15; i++)
        arm::Store<uint32_t>(g_base, guest + i * 4, ctx.r[i]);
    return &jump.buffer;
}

namespace
{
    // The ArmResumable calls running on this thread, innermost first.
    struct ResumePoint
    {
        jmp_buf buffer;
        uint32_t begin, end, sp; // the function's symbol, and sp at its entry: its frame lies below
        uint32_t target; // where ArmResume brings it
        ResumePoint* outer;
    };
    thread_local ResumePoint* t_resumePoints;
}

extern "C" void ArmResumable(ArmContext& ctx, uint8_t* base, ArmFunc* body, uint32_t begin, uint32_t end)
{
    ResumePoint point{ {}, begin, end, ctx.r[13], 0, t_resumePoints };
    // Each resume runs on from the target, which may be resumed into again.
    if (setjmp(point.buffer) != 0)
        body = arm::Target(ctx, static_cast<volatile uint32_t&>(point.target));
    t_resumePoints = &point;
    body(ctx, base);
    t_resumePoints = point.outer;
}

extern "C" void ArmResume(ArmContext& ctx, uint8_t* base, uint32_t target)
{
    for (ResumePoint* point = t_resumePoints; point != nullptr; point = point->outer)
        if (target >= point->begin && target < point->end && point->sp > ctx.r[13])
        {
            point->target = target;
            t_resumePoints = point;
            longjmp(point->buffer, 1);
        }
    arm::Target(ctx, target)(ctx, base);
}

ARM_FUNC(imp_longjmp)
{
    (void)base;
    auto it = Current().jumps.find(ctx.r[0]);
    if (it == Current().jumps.end())
        ArmTrap(ctx, ctx.r[14]);
    const uint32_t value = ctx.r[1];
    ctx = it->second.ctx;
    longjmp(it->second.buffer, value != 0 ? int(value) : 1);
}
