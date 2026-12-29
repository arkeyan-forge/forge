#pragma once

// What the C++ written by ArkeyanArmRecomp (arm_translate.cpp) compiles against: the guest's registers, its memory and
// the arithmetic C++ has no operator for. The guest is a little-endian 32-bit ARMv7-A process with the soft-float
// calling convention: guest address A lives at base + A, arguments and results are in r0-r3 and on the stack.
// "[ARM]" is the ARM Architecture Reference Manual, ARMv7-A and ARMv7-R edition (DDI 0406C).
#include "arm_lanes.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <csetjmp>
#include <cstdint>
#include <cstring>
#include <type_traits>

static_assert(std::endian::native == std::endian::little);

// s0-s31 are w[0..31], d0-d31 are w[2n], w[2n+1], q0-q15 are w[4n]..w[4n+3] ([ARM] A2.6.2).
struct ArmVfp
{
    uint32_t w[64];

    float S(int n) const { return std::bit_cast<float>(w[n]); }
    void S(int n, float value) { w[n] = std::bit_cast<uint32_t>(value); }
    uint64_t U(int n) const { return w[2 * n] | uint64_t(w[2 * n + 1]) << 32; }
    void U(int n, uint64_t value)
    {
        w[2 * n] = uint32_t(value);
        w[2 * n + 1] = uint32_t(value >> 32);
    }
    double D(int n) const { return std::bit_cast<double>(U(n)); }
    void D(int n, double value) { U(n, std::bit_cast<uint64_t>(value)); }
};

struct ArmContext
{
    uint32_t r[16]; // r[15] is not kept: translated code knows its own address
    ArmVfp vfp;
    uint32_t fpscr; // without its N, Z, C and V, which a compare sets and the same function reads
    uint32_t tls; // TPIDRURO, the thread pointer
    uint32_t exclusiveAddress; // ldrex's address, 1 when no exclusive access is open
    uint64_t exclusiveValue; // ... and what it read
    uint32_t
        flags; // N, Z, C and V in bits 3-0, handed on by a jump: its target may be translated as a function of its own
    uint32_t preempt; // set by a console's kernel from another thread: a higher priority one waits for the core
    // A console's calls: the return address each host frame waits for, innermost last, and the one a return past
    // several frames goes to (0: none).
    uint32_t depth, unwind;
    uint32_t returns[64];
};

using ArmFunc = void(ArmContext& __restrict ctx, uint8_t* base);
#define ARM_FUNC(name) extern "C" void name(ArmContext& __restrict ctx, uint8_t* base)
// The game's function `name`, and the weak name its callers use: a host function of that name replaces it, and calls the
// original through __imp__name.
#define ARM_FUNC_IMPL(name) extern "C" void name(ArmContext& __restrict ctx, [[maybe_unused]] uint8_t* base)
#define ARM_WEAK_FUNC(name)                                                                                            \
    extern "C" __attribute__((weak, noinline)) void name(ArmContext& __restrict ctx, [[maybe_unused]] uint8_t* base)

struct ArmFuncMapping
{
    uint32_t guest;
    ArmFunc* host;
};

struct ArmImport
{
    const char* name;
    uint32_t guest; // the address the game holds for it
    bool data; // an object of the system library (1 KB is set aside for it), not a function
};

struct ArmExport
{
    const char* name;
    uint32_t guest;
    const char* library; // its file name, the one dlopen is given
};

// Where the loaded image and its code are.
struct ArmLayout
{
    uint32_t imageBase, imageSize; // the bytes of image.bin
    uint32_t imageEnd; // with the zeroed memory after them
    uint32_t codeBase, codeSize;
};

// The translation's side (its arm_func_mapping.cpp), so that the host is built without it.
extern const ArmLayout g_armLayout;
extern const ArmFuncMapping g_armFunctions[]; // ends with { 0, nullptr }
extern const ArmImport g_armImports[]; // ends with a null name
extern const uint32_t g_armInitializers[]; // ends with 0
extern const ArmExport g_armExports[]; // the C functions and data; ends with a null name

// The host's side. A slot of the table holds the host function of each 2 bytes from g_armCodeBase on, or ArmBadCall.
extern ArmFunc** g_armFuncTable;
extern uint32_t g_armCodeBase, g_armCodeSize; // g_armLayout's, or wider: a host adds its own functions
extern "C" void ArmBadCall(ArmContext& __restrict ctx, uint8_t* base); // the target is in ctx.r[15]
extern "C" void ArmMissingImport(ArmContext& ctx, const char* name);
// Where a guest jmp_buf's host one is, with the registers its longjmp brings back copied from ctx.
extern "C" jmp_buf* ArmSetjmpBuffer(ArmContext& ctx, uint32_t guest);
extern "C" [[noreturn]] void ArmTrap(ArmContext& ctx, uint32_t address); // an instruction the game never means to reach
// svc #number on a console's program (Image::systemCalls): the host's kernel reads and writes the registers in ctx.
extern "C" void ArmSystemCall(ArmContext& ctx, uint32_t number);
// What a loop of a console's program checks at each turn: the kernel preempts a thread that makes no system call by
// asking it to yield (ArmSystemCall with this number, past svc's 24 bits).
constexpr uint32_t ArmYield = 0x1000000;
// A function whose code a runtime resumes into: runs `body`, and keeps its place for ArmResume while it runs.
extern "C" void ArmResumable(ArmContext& ctx, uint8_t* base, ArmFunc* body, uint32_t begin, uint32_t end);
// ctx restored whole, sp and pc with it: back to the innermost ArmResumable that holds `target` and whose frame is
// above ctx's sp, its host frames in between dropped, to run on from `target`. Without one, a call there.
extern "C" void ArmResume(ArmContext& ctx, uint8_t* base, uint32_t target);

namespace arm
{
    // Guest accesses may be unaligned, and are volatile: the game's threads poll memory. A single host access each, so
    // that an aligned one stays atomic, as on the guest.
    template <typename T>
    struct __attribute__((packed, may_alias)) Cell
    {
        T value;
    };

    template <typename T>
    inline T Load(const uint8_t* base, uint32_t address)
    {
        return reinterpret_cast<const volatile Cell<T>*>(base + address)->value;
    }
    template <typename T>
    inline void Store(uint8_t* base, uint32_t address, T value)
    {
        reinterpret_cast<volatile Cell<T>*>(base + address)->value = value;
    }

    inline uint32_t PackFlags(bool n, bool z, bool c, bool v)
    {
        return uint32_t(n) << 3 | uint32_t(z) << 2 | uint32_t(c) << 1 | uint32_t(v);
    }

    // ---- Shifts by a register's low byte, with the carry out ([ARM] A8.4.3, A2.2.1).
    enum ShiftType
    {
        Lsl,
        Lsr,
        Asr,
        Ror
    };
    template <ShiftType Type>
    inline uint32_t Shift(uint32_t value, uint32_t amount)
    {
        amount &= 0xFF;
        if constexpr (Type == Lsl)
            return amount < 32 ? value << amount : 0;
        else if constexpr (Type == Lsr)
            return amount < 32 ? value >> amount : 0;
        else if constexpr (Type == Asr)
            return uint32_t(int32_t(value) >> (amount < 32 ? amount : 31));
        else
            return std::rotr(value, int(amount & 31));
    }
    template <ShiftType Type>
    inline bool ShiftCarry(uint32_t value, uint32_t amount, bool carry)
    {
        amount &= 0xFF;
        if (amount == 0)
            return carry;
        if constexpr (Type == Lsl)
            return amount <= 32 && (value >> (32 - amount) & 1);
        else if constexpr (Type == Lsr)
            return amount <= 32 && (uint64_t(value) >> (amount - 1) & 1);
        else if constexpr (Type == Asr)
            return value >> (amount < 32 ? amount - 1 : 31) & 1;
        else
            return value >> ((amount - 1) & 31) & 1;
    }

    // AddWithCarry's carry and overflow ([ARM] A2.2.1); a subtraction adds the complement.
    inline bool Carry(uint32_t a, uint32_t b, uint32_t carry) { return (uint64_t(a) + b + carry) >> 32; }
    inline bool Overflow(uint32_t a, uint32_t b, uint32_t carry)
    {
        const uint32_t sum = a + b + carry;
        return ((a ^ sum) & (b ^ sum)) >> 31;
    }

    inline uint32_t Clz(uint32_t value) { return uint32_t(std::countl_zero(value)); }
    inline uint32_t Rbit(uint32_t value) { return __builtin_bitreverse32(value); }
    inline uint32_t Rev16(uint32_t value) { return std::rotr(__builtin_bswap32(value), 16); }
    // The parallel adds and subtracts ([ARM] A5.4.1). kind: 1 signed, 2 saturating, 3 halving, 5 to 7 the same
    // unsigned; lanes: 0 add16, 1 asx, 2 sax, 3 sub16, 4 add8, 7 sub8. Only kinds 1 and 5 set the GE bits.
    inline uint32_t Parallel(uint32_t kind, uint32_t lanes, uint32_t a, uint32_t b, uint32_t& ge)
    {
        const bool isUnsigned = kind >= 4;
        const int width = lanes >= 4 ? 8 : 16, count = 32 / width;
        const int64_t mask = (int64_t(1) << width) - 1, top = int64_t(1) << (width - 1);
        uint32_t out = 0, flags = 0;
        for (int i = 0; i < count; i++)
        {
            // asx and sax pair each half of a with the other half of b, subtracting in one, adding in the other.
            const int j = lanes == 1 || lanes == 2 ? 1 - i : i;
            const bool subtract = lanes == 3 || lanes == 7 || (lanes == 1 && i == 0) || (lanes == 2 && i == 1);
            int64_t x = a >> (i * width) & mask, y = b >> (j * width) & mask;
            if (!isUnsigned)
            {
                x = (x ^ top) - top;
                y = (y ^ top) - top;
            }
            const int64_t sum = subtract ? x - y : x + y;
            int64_t value = sum;
            if ((kind & 3) == 2)
                value = std::clamp<int64_t>(sum, isUnsigned ? 0 : -top, isUnsigned ? mask : top - 1);
            else if ((kind & 3) == 3)
                value = sum >> 1;
            out |= uint32_t(value & mask) << (i * width);
            const bool set = isUnsigned && !subtract ? sum > mask : sum >= 0;
            if (set)
                flags |= (width == 8 ? 1u : 3u) << (i * (width / 8));
        }
        if ((kind & 3) == 1)
            ge = flags;
        return out;
    }
    inline uint32_t Select(uint32_t a, uint32_t b, uint32_t ge) // sel: each byte from a where its GE bit is set
    {
        uint32_t out = 0;
        for (int i = 0; i < 4; i++)
            out |= ((ge >> i & 1) != 0 ? a : b) & 0xFFu << (i * 8);
        return out;
    }
    // sxtb16, uxtb16: bytes 0 and 2 widened to halves, added half by half to rn in the adding forms.
    inline uint32_t Bytes16(uint32_t value, bool isSigned)
    {
        if (!isSigned)
            return value & 0x00FF00FFu;
        return uint32_t(uint16_t(int8_t(value))) | uint32_t(uint16_t(int8_t(value >> 16))) << 16;
    }
    inline uint32_t Add16(uint32_t a, uint32_t b) { return ((a + b) & 0xFFFFu) | ((a >> 16) + (b >> 16)) << 16; }

    // Exclusive accesses: the store is a compare-and-swap with what the load read. It also succeeds when another thread
    // wrote the same value back, which the guest's monitor would refuse; code that retries a value is correct either way.
    inline void Fence() { std::atomic_thread_fence(std::memory_order_seq_cst); }

    // Around a console's call: its return address, lr, kept while the callee runs. After it, false when a return
    // past this frame goes on to an outer one: this frame returns at once.
    inline void PushReturn(ArmContext& ctx)
    {
        if (ctx.depth < 64)
            ctx.returns[ctx.depth] = ctx.r[14];
        ctx.depth++;
    }
    inline bool PopReturn(ArmContext& ctx)
    {
        const uint32_t depth = --ctx.depth;
        if (__builtin_expect(ctx.unwind == 0, 1))
            return true;
        if (depth >= 64 || ctx.returns[depth] != ctx.unwind)
            return false;
        ctx.unwind = 0;
        return true;
    }
    // A loaded pc: true when it is a waiting frame's return address. Hand-written code pops its caller's caller's
    // (Racing's video decoder): the frames between are left, as the hardware's stack is.
    inline bool ReturnsTo(ArmContext& ctx, uint32_t address)
    {
        if (ctx.depth == 0 || ctx.depth > 64)
            return false;
        if (ctx.returns[ctx.depth - 1] == address)
            return true;
        for (uint32_t i = ctx.depth - 1; i-- > 0;)
            if (ctx.returns[i] == address)
            {
                ctx.unwind = address;
                return true;
            }
        return false;
    }
    // Exclusives acquire and release: a console's locks are ldrex and strex with no barrier (the 3DS SDK's), and the
    // host's weaker ordering would move the plain accesses they guard out of them.
    template <typename T>
    inline T LoadExclusive(ArmContext& ctx, uint8_t* base, uint32_t address)
    {
        const T value = __atomic_load_n(reinterpret_cast<T*>(base + address), __ATOMIC_ACQUIRE);
        ctx.exclusiveAddress = address;
        ctx.exclusiveValue = value;
        return value;
    }
    template <typename T>
    inline uint32_t StoreExclusive(ArmContext& ctx, uint8_t* base, uint32_t address, T value)
    {
        T expected = T(ctx.exclusiveValue);
        const bool open = ctx.exclusiveAddress == address;
        ctx.exclusiveAddress = 1;
        return open && __atomic_compare_exchange_n(reinterpret_cast<T*>(base + address), &expected, value, false,
                           __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)
                   ? 0
                   : 1;
    }

    template <typename T>
    inline uint32_t Swap(uint8_t* base, uint32_t address, uint32_t value)
    {
        return __atomic_exchange_n(reinterpret_cast<T*>(base + address), T(value), __ATOMIC_ACQ_REL);
    }

    // ---- VFP
    // To an integer, towards zero: out of range saturates, NaN gives 0 ([ARM] A2.7.8).
    template <typename Int, typename Float>
    inline uint32_t ToInt(Float value)
    {
        if (std::isnan(value))
            return 0;
        constexpr double Low = std::is_signed_v<Int> ? -2147483648.0 : 0.0;
        constexpr double High = std::is_signed_v<Int> ? 2147483647.0 : 4294967295.0;
        const double wide = value;
        return uint32_t(Int(wide <= Low ? Low : wide >= High ? High : wide));
    }
    // A VFP compare's flags as N, Z, C, V in bits 31-28 ([ARM] A2.7.7, FPCompare).
    template <typename Float>
    inline uint32_t Compare(Float a, Float b)
    {
        return a == b ? 0x60000000u : a < b ? 0x80000000u : a > b ? 0x20000000u : 0x30000000u;
    }

    // ---- NEON, on a 64-bit register at a time.
    template <typename T, typename Op>
    inline uint64_t Lanes(uint64_t a, uint64_t b, Op op)
    {
        constexpr int Count = int(8 / sizeof(T));
        T x[Count], y[Count];
        memcpy(x, &a, 8);
        memcpy(y, &b, 8);
        for (int i = 0; i < Count; i++)
            x[i] = T(op(x[i], y[i]));
        memcpy(&a, x, 8);
        return a;
    }
    // VSHL by a register: the low byte of each lane is a signed amount, negative to the right ([ARM] A8.8.396).
    template <typename T>
    inline uint64_t ShiftLanes(uint64_t value, uint64_t amounts)
    {
        constexpr int Bits = int(sizeof(T) * 8);
        return Lanes<T>(value, amounts, [](T x, T amount) -> T {
            const int by = int8_t(amount);
            if (by >= 0)
                return by < Bits ? T(uint64_t(x) << by) : T(0);
            if (-by >= Bits)
                return std::is_signed_v<T> && x < 0 ? T(-1) : T(0);
            return T(x >> -by);
        });
    }
    template <typename T>
    inline uint64_t PairwiseAdd(uint64_t a, uint64_t b)
    {
        constexpr int Count = int(8 / sizeof(T));
        T in[2 * Count], out[Count];
        memcpy(in, &a, 8);
        memcpy(in + Count, &b, 8);
        for (int i = 0; i < Count; i++)
            out[i] = T(in[2 * i] + in[2 * i + 1]);
        memcpy(&a, out, 8);
        return a;
    }
    // VMOVN: each lane's low half.
    template <typename Narrow, typename Wide>
    inline uint64_t NarrowLanes(uint64_t low, uint64_t high)
    {
        constexpr int Count = int(8 / sizeof(Wide));
        Wide in[2 * Count];
        Narrow out[2 * Count];
        memcpy(in, &low, 8);
        memcpy(in + Count, &high, 8);
        for (int i = 0; i < 2 * Count; i++)
            out[i] = Narrow(in[i]);
        memcpy(&low, out, 8);
        return low;
    }
    // VMOVL: each lane extended to twice its width.
    template <typename Wide, typename Narrow>
    inline void WidenLanes(uint64_t value, uint64_t& low, uint64_t& high)
    {
        constexpr int Count = int(8 / sizeof(Wide));
        Narrow in[2 * Count];
        Wide out[2 * Count];
        memcpy(in, &value, 8);
        for (int i = 0; i < 2 * Count; i++)
            out[i] = Wide(in[i]);
        memcpy(&low, out, 8);
        memcpy(&high, out + Count, 8);
    }
    template <typename T>
    inline uint64_t Splat(T value)
    {
        uint64_t out = 0;
        for (size_t i = 0; i < 8; i += sizeof(T))
            memcpy(reinterpret_cast<uint8_t*>(&out) + i, &value, sizeof(T));
        return out;
    }

    inline ArmFunc* Target(ArmContext& ctx, uint32_t target)
    {
        ctx.r[15] = target;
        const uint32_t offset = (target & ~1u) - g_armCodeBase;
        return offset < g_armCodeSize ? g_armFuncTable[offset >> 1] : ArmBadCall;
    }
}
