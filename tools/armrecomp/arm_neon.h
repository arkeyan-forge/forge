#pragma once

// The NEON operations on lanes that arm_neon.cpp writes calls to ([ARM] A7.4, A7.7, A8.8). `w` is ArmVfp::w; a register
// is a d register's number, a q register its lower one. Each reads all its sources first: registers may overlap.
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

namespace arm
{
    template <typename T, int Count>
    struct LaneArray
    {
        T at[Count];
        LaneArray(const uint32_t* w, int d) { memcpy(at, w + 2 * d, sizeof at); }
        void Put(uint32_t* w, int d) const { memcpy(w + 2 * d, at, sizeof at); }
    };

    // out[i] = op(x[i], y[i], out[i])
    template <int Count, typename Out, typename X, typename Y, typename Op>
    inline void Map(uint32_t* w, int d, int n, int m, Op op)
    {
        const LaneArray<X, Count> x(w, n);
        const LaneArray<Y, Count> y(w, m);
        LaneArray<Out, Count> out(w, d);
        for (int i = 0; i < Count; i++)
            out.at[i] = Out(op(x.at[i], y.at[i], out.at[i]));
        out.Put(w, d);
    }
    // out[i] = op(x[2i], x[2i + 1], out[i]), x being `n` then `m`, or `n` alone when that holds them all.
    template <int Count, typename Out, typename X, typename Op>
    inline void Pairs(uint32_t* w, int d, int n, int m, Op op)
    {
        X x[2 * Count];
        memcpy(x, w + 2 * n, sizeof x / 2);
        memcpy(x + Count, sizeof x > 8 ? w + 2 * m : w + 2 * n + 1, sizeof x / 2);
        LaneArray<Out, Count> out(w, d);
        for (int i = 0; i < Count; i++)
            out.at[i] = Out(op(x[2 * i], x[2 * i + 1], out.at[i]));
        out.Put(w, d);
    }

    template <typename T>
    inline T GetLane(const uint32_t* w, int d, int lane)
    {
        T value;
        memcpy(&value, reinterpret_cast<const uint8_t*>(w + 2 * d) + size_t(lane) * sizeof(T), sizeof(T));
        return value;
    }
    template <typename T>
    inline void SetLane(uint32_t* w, int d, int lane, T value)
    {
        memcpy(reinterpret_cast<uint8_t*>(w + 2 * d) + size_t(lane) * sizeof(T), &value, sizeof(T));
    }

    template <typename Out, typename T>
    inline Out Saturate(T value)
    {
        using Limits = std::numeric_limits<Out>;
        if constexpr (std::is_signed_v<T>)
            if (value < 0 && (std::is_unsigned_v<Out> || int64_t(value) < int64_t(Limits::min())))
                return Limits::min();
        return value > 0 && uint64_t(value) > uint64_t(Limits::max()) ? Limits::max() : Out(value);
    }
    template <typename T>
    inline T AddSaturated(T a, T b)
    {
        T sum;
        if (!__builtin_add_overflow(a, b, &sum))
            return sum;
        return std::is_signed_v<T> && a < 0 ? std::numeric_limits<T>::min() : std::numeric_limits<T>::max();
    }
    template <typename T>
    inline T SubSaturated(T a, T b)
    {
        T difference;
        if (!__builtin_sub_overflow(a, b, &difference))
            return difference;
        return std::is_unsigned_v<T> || a < 0 ? std::numeric_limits<T>::min() : std::numeric_limits<T>::max();
    }
    // To the right by 1 to the lane's width, rounded to nearest or not.
    template <int By, bool Round, typename T>
    inline T Right(T value)
    {
        constexpr int Bits = int(sizeof(T) * 8);
        const T rounding = Round ? T(value >> (By - 1) & 1) : T(0);
        if constexpr (By == Bits)
            return T((std::is_signed_v<T> && value < 0 ? T(-1) : T(0)) + rounding);
        else
            return T(T(value >> By) + rounding);
    }

    // NaN wins, and +0 is above -0 ([ARM] A2.7.8, FPMax and FPMin).
    inline float Max(float a, float b)
    {
        if (a == b)
            return std::bit_cast<float>(std::bit_cast<uint32_t>(a) & std::bit_cast<uint32_t>(b));
        return a > b || std::isnan(a) ? a : b;
    }
    inline float Min(float a, float b)
    {
        if (a == b)
            return std::bit_cast<float>(std::bit_cast<uint32_t>(a) | std::bit_cast<uint32_t>(b));
        return a < b || std::isnan(a) ? a : b;
    }

    // The estimates and their Newton-Raphson steps, to the bit ([ARM] A2.7.8: FPRecipEstimate, FPRSqrtEstimate...).
    // An operand too small for a normal float counts as zero.
    inline float RecipEstimate(float value)
    {
        const uint32_t bits = std::bit_cast<uint32_t>(value), exponent = bits >> 23 & 0xFF;
        if (std::isnan(value))
            return value;
        if (exponent == 0)
            return std::copysign(std::numeric_limits<float>::infinity(), value);
        if (exponent >= 253)
            return std::copysign(0.0f, value);
        const int scaled = int(256 | (bits >> 15 & 0xFF)); // the fraction, from 0.5 to 1, in 512ths
        const int estimate = int(256.0 * (512.0 / (scaled + 0.5)) + 0.5);
        return std::copysign(float(std::ldexp(estimate / 256.0, 126 - int(exponent))), value);
    }
    inline float RSqrtEstimate(float value)
    {
        const uint32_t bits = std::bit_cast<uint32_t>(value), exponent = bits >> 23 & 0xFF;
        if (std::isnan(value))
            return value;
        if (exponent == 0)
            return std::copysign(std::numeric_limits<float>::infinity(), value);
        if (value < 0)
            return std::numeric_limits<float>::quiet_NaN();
        if (std::isinf(value))
            return 0.0f;
        const int scaled = int(256 | (bits >> 15 & 0xFF));
        // From 0.5 to 1 in 256ths for an even exponent, from 0.25 to 0.5 in 512ths for an odd one.
        const double middle = (exponent & 1) == 0 ? ((scaled >> 1) + 0.5) / 256.0 : ((scaled >> 1) + 0.5) / 512.0;
        const int estimate = int(256.0 / std::sqrt(middle) + 0.5);
        return float(std::ldexp(estimate / 256.0, (380 - int(exponent)) / 2 - 127));
    }
    inline bool ZeroTimesInfinity(float a, float b) { return (a == 0 && std::isinf(b)) || (b == 0 && std::isinf(a)); }
    inline float RecipStep(float a, float b) { return ZeroTimesInfinity(a, b) ? 2.0f : 2.0f - a * b; }
    inline float RSqrtStep(float a, float b) { return ZeroTimesInfinity(a, b) ? 1.5f : (3.0f - a * b) / 2.0f; }

    // ---- Permutations
    enum Permutation
    {
        Transpose, // vtrn
        Unzip, // vuzp
        Zip // vzip
    };
    template <Permutation Kind, typename T, int Count>
    inline void Permute(uint32_t* w, int d, int m)
    {
        const LaneArray<T, Count> a(w, d), b(w, m);
        LaneArray<T, Count> x = a, y = b;
        for (int i = 0; i < Count; i++)
        {
            if constexpr (Kind == Transpose)
                (i & 1 ? x : y).at[i] = (i & 1) != 0 ? b.at[i - 1] : a.at[i + 1];
            else if constexpr (Kind == Unzip)
            {
                const LaneArray<T, Count>& from = i < Count / 2 ? a : b;
                x.at[i] = from.at[2 * i % Count];
                y.at[i] = from.at[2 * i % Count + 1];
            }
            else
            {
                T& out = i < Count / 2 ? x.at[2 * i] : y.at[2 * i - Count];
                out = a.at[i];
                (&out)[1] = b.at[i];
            }
        }
        x.Put(w, d);
        y.Put(w, m);
    }
    // vrev: the lanes of each group of `Group` in the opposite order.
    template <typename T, int Group, int Count>
    inline void Reverse(uint32_t* w, int d, int m)
    {
        const LaneArray<T, Count> x(w, m);
        LaneArray<T, Count> out = x;
        for (int i = 0; i < Count; i++)
            out.at[i] = x.at[i ^ (Group - 1)];
        out.Put(w, d);
    }
    // vext: `Count` bytes from byte `from` of n followed by m.
    template <int Count>
    inline void Extract(uint32_t* w, int d, int n, int m, int from)
    {
        uint8_t both[2 * Count];
        memcpy(both, w + 2 * n, Count);
        memcpy(both + Count, w + 2 * m, Count);
        memcpy(w + 2 * d, both + from, Count);
    }
    // vtbl, vtbx: each byte of m chooses one of the table's; out of it, 0 or the byte already there.
    template <int Registers, bool Keep>
    inline void Table(uint32_t* w, int d, int n, int m)
    {
        const LaneArray<uint8_t, 8 * Registers> table(w, n);
        const LaneArray<uint8_t, 8> index(w, m);
        LaneArray<uint8_t, 8> out(w, d);
        for (int i = 0; i < 8; i++)
            if (index.at[i] < 8 * Registers)
                out.at[i] = table.at[index.at[i]];
            else if (!Keep)
                out.at[i] = 0;
        out.Put(w, d);
    }
}
