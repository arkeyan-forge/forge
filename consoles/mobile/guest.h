#pragma once

// The process an Android game's translated ARM code (tools/recompilers/armrecomp) runs in: its memory, its threads and the calls
// between it and the host. The guest is little-endian, as every host, so its structures are read in place.
#include "arm_context.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>

struct ArmFuncMapping;

namespace android
{
    extern uint8_t* g_base;

    template <typename T>
    T* Host(uint32_t guest)
    {
        return guest != 0 ? reinterpret_cast<T*>(g_base + guest) : nullptr;
    }
    inline uint32_t Guest(const void* host)
    {
        return host != nullptr ? uint32_t(static_cast<const uint8_t*>(host) - g_base) : 0;
    }

    // Reserves the address space, copies the image in and fills the function table.
    void StartProcess(const std::filesystem::path& imagePath);
    void RunInitializers();

    // ---- The guest's heap
    uint32_t Allocate(uint32_t size); // 0 when full
    uint32_t AllocateAligned(uint32_t alignment, uint32_t size); // alignment: a power of two
    void Free(uint32_t address);
    uint32_t AllocationSize(uint32_t address);
    uint32_t Reallocate(uint32_t address, uint32_t size);
    uint32_t AllocateZeroed(uint32_t size);
    uint32_t CopyString(const std::string& text);

    // ---- Threads
    struct Jump
    {
        jmp_buf buffer;
        ArmContext ctx;
    };
    struct Thread
    {
        ArmContext ctx{};
        uint32_t id = 0;
        uint32_t errorNumber = 0; // the address of its errno
        uint32_t result = 0; // pthread_exit's
        std::array<uint32_t, 128> specific{}; // pthread_setspecific
        std::unordered_map<uint32_t, Jump> jumps; // by the guest jmp_buf's address
        jmp_buf exit;
        std::string name;
        uint32_t stack = 0; // the lowest address of its DefaultStack bytes

        // Its signals (signals.cpp), under signalMutex: by number - 1.
        std::mutex signalMutex;
        std::condition_variable signalChanged;
        uint64_t pending = 0, mask = 0;
        enum class Waiting
        {
            No,
            Blocked, // in a host wait (Blocking)
            StoodFor, // ... while another host thread runs its handlers
            Suspended, // in sigsuspend
        } waiting = Waiting::No;
    };
    constexpr uint32_t DefaultStack = 1 << 20;
    // The calling thread, which becomes a guest one with a stack of its own if it was not.
    Thread& Current();
    Thread* FindThread(uint32_t id); // null if there was never one
    void StandFor(Thread* thread); // the calling host thread becomes `thread` for Current()
    void LogThreads(); // where each thread made its last call
    void SetErrno(int value);

    // Around a host wait in an import: a signal sent to the thread meanwhile has its handler run at once, by another host
    // thread standing for it, as a phone's kernel interrupts the wait. The others are handled as an import returns.
    class Blocking
    {
    public:
        Blocking();
        ~Blocking();
        Blocking(const Blocking&) = delete;
        Blocking& operator=(const Blocking&) = delete;

    private:
        bool m_outer;
    };
    inline std::atomic<uint32_t> g_signalThreads; // how many threads have a signal pending
    void TakeSignals(); // runs the calling thread's pending handlers

    // Calls a guest function and returns its r0.
    uint32_t Call(uint32_t function, std::initializer_list<uint32_t> arguments);
    uint32_t Call(uint32_t function, std::span<const uint32_t> arguments);

    // A translated library's export, by its file name ("libgame.so"); 0 if it has none such.
    uint32_t Export(const char* library, const char* name);

    // A host function in place of a library's own at `address`: one the translation has not, such as Thumb code (an
    // odd address). Returns the function it replaces, which the new one may call; null for none.
    ArmFunc* ReplaceFunction(uint32_t address, ArmFunc* function);

    // A library the host makes, with no file of the game: dlopen finds it by its name ("libname.so", "name.so" or
    // "name"), dlsym asks `symbol`, which gives 0 for a name it has not.
    void AddHostLibrary(const char* name, uint32_t (*symbol)(const char* name));

    // A guest address for a host function, to store where the game looks for one.
    uint32_t AddFunction(ArmFunc* function);

    void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));

    // ---- A host function's arguments and result, by the soft-float convention (IHI 0042, 6.5): words in r0-r3, then
    // on the stack; a 64-bit value starts on an even one.
    class Arguments
    {
    public:
        explicit Arguments(const ArmContext& ctx) : m_ctx(ctx) {}

        uint32_t Word()
        {
            const uint32_t slot = m_slot++;
            return slot < 4 ? m_ctx.r[slot] : arm::Load<uint32_t>(g_base, m_ctx.r[13] + (slot - 4) * 4);
        }
        uint64_t Pair()
        {
            m_slot = (m_slot + 1) & ~1u;
            const uint32_t low = Word();
            return low | uint64_t(Word()) << 32;
        }
        template <typename T>
        T Next()
        {
            if constexpr (std::is_pointer_v<T>)
                return Host<std::remove_pointer_t<T>>(Word());
            else if constexpr (std::is_same_v<T, float>)
                return std::bit_cast<float>(Word());
            else if constexpr (std::is_same_v<T, double>)
                return std::bit_cast<double>(Pair());
            else if constexpr (sizeof(T) == 8)
                return T(Pair());
            else
                return T(Word());
        }

    private:
        const ArmContext& m_ctx;
        uint32_t m_slot = 0;
    };

    // The arguments after a "...", or a va_list (a pointer to them on the stack).
    class VarArgs
    {
    public:
        explicit VarArgs(const Arguments& registers) : m_registers(registers) {}
        VarArgs(const Arguments& registers, uint32_t list) : m_registers(registers), m_list(list) {}
        // An array of JNI's jvalue: 8 bytes for each argument, whatever its size.
        static VarArgs Values(const Arguments& registers, uint32_t values)
        {
            VarArgs arguments(registers, values);
            arguments.m_stride = 8;
            return arguments;
        }

        uint32_t Word()
        {
            if (m_list == 0)
                return m_registers.Word();
            m_list += m_stride;
            return arm::Load<uint32_t>(g_base, m_list - m_stride);
        }
        uint64_t Pair()
        {
            if (m_list == 0)
                return m_registers.Pair();
            if (m_stride == 4)
                m_list = (m_list + 7) & ~7u;
            m_list += 8;
            return arm::Load<uint64_t>(g_base, m_list - 8);
        }

    private:
        Arguments m_registers;
        uint32_t m_list = 0, m_stride = 4;
    };

    template <typename R>
    void Return(ArmContext& ctx, R value)
    {
        if constexpr (std::is_pointer_v<R>)
            ctx.r[0] = Guest(value);
        else if constexpr (std::is_same_v<R, float>)
            ctx.r[0] = std::bit_cast<uint32_t>(value);
        else if constexpr (sizeof(R) == 8)
        {
            uint64_t bits;
            memcpy(&bits, &value, 8);
            ctx.r[0] = uint32_t(bits);
            ctx.r[1] = uint32_t(bits >> 32);
        }
        else
            ctx.r[0] = uint32_t(value);
    }

    template <typename R, typename... A>
    void Bridge(ArmContext& ctx, R (*function)(A...))
    {
        Arguments arguments(ctx);
        auto next = [&]<typename T>(std::type_identity<T>) {
            if constexpr (std::is_same_v<T, VarArgs>)
                return VarArgs(arguments);
            else
                return arguments.Next<T>();
        };
        // The braces order the reads.
        std::tuple<A...> values{ next(std::type_identity<A>{})... };
        if constexpr (std::is_void_v<R>)
            std::apply(function, std::move(values));
        else
            Return(ctx, std::apply(function, std::move(values)));
        if (g_signalThreads.load(std::memory_order_relaxed) != 0)
            TakeSignals();
    }

    // ---- The tables of functions a C interface gives
    template <auto Function>
    void Entry(ArmContext& __restrict ctx, uint8_t*)
    {
        Bridge(ctx, +Function);
    }
    // A pointer to a pointer to the table, which `fill` writes.
    template <typename Fill>
    uint32_t MakeTable(uint32_t entries, const Fill& fill)
    {
        const uint32_t table = AllocateZeroed(entries * 4), pointer = AllocateZeroed(4);
        *Host<uint32_t>(pointer) = table;
        fill(Host<uint32_t>(table));
        return pointer;
    }
}

// ANDROID_IMPORT(strlen, [](const char* text) { ... }): the system function the game imports under that name.
#define ANDROID_IMPORT(name, ...)                                                                                      \
    ARM_FUNC(imp_##name)                                                                                               \
    {                                                                                                                  \
        (void)base;                                                                                                    \
        android::Bridge(ctx, +__VA_ARGS__);                                                                            \
    }
