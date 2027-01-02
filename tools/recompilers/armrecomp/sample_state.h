#pragma once

// The states an instruction sample starts from and the checksum of the ones it ends in. Plain C++ with no library, so
// that the same file also builds into a program for a real or emulated ARM processor: that is how the checksums of
// arm_samples.inc were recorded (docs/tools/toolchain/armrecomp.md, "Recording the samples").
#include <stdint.h>

namespace armsample
{
    constexpr uint32_t Memory = 0x00400000; // the guest address of the samples' memory
    constexpr uint32_t MemorySize = 0x2000; // a base register points at its middle
    constexpr int States = 4;

    struct State
    {
        uint32_t r[15]; // r[13], the stack pointer, is the runner's own and is not compared
        uint32_t flags; // N, Z, C, V in bits 31-28
        uint32_t vfp[64];
    };

    inline uint32_t Next(uint32_t& seed)
    {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    }

    // The registers a load or store makes its address from (16: none).
    inline void AddressRegisters(uint32_t word, uint32_t& base, uint32_t& index)
    {
        const uint32_t kind = word >> 25 & 7, rn = word >> 16 & 15, rm = word & 15;
        base = index = 16;
        if (word >> 28 == 15)
        {
            if ((word & 0xFF100000) == 0xF4000000)
                base = rn, index = rm;
        }
        else if (kind == 2 || kind == 4 || (kind == 6 && (word & 0x0FE00000) != 0x0C400000))
            base = rn;
        else if (kind == 3 && (word & 0x10) == 0)
            base = rn, index = rm;
        else if (kind == 0 && (word & 0x90) == 0x90 && (word & 0x60) != 0)
            base = rn, index = (word & 1u << 22) != 0 ? 16 : rm;
        else if ((word & 0x0F8000F0) == 0x01800090) // ldrex, strex
            base = rn;
    }

    inline void Start(int state, const uint32_t* words, int count, State& out, uint8_t* memory)
    {
        static const uint32_t edges[] = { 0, 1, 0xFFFFFFFF, 0x80000000, 0x7FFFFFFF, 31, 32, 33, 0xFF, 0x8000 };
        static const uint32_t specials[] = { 0, 0x80000000, 0x7F800000, 0xFF800000, 0x7FC00000, 0x4F000000, 0xCF000000,
            0x4F800000, 0x3F000000, 0xBFC00000 };
        uint32_t seed = 0x9E3779B9u * uint32_t(state + 1);
        for (uint32_t& r : out.r)
        {
            const uint32_t value = Next(seed);
            r = (value & 3) == 0 ? edges[(value >> 8) % 10] : value;
        }
        for (uint32_t& w : out.vfp)
        {
            // Around 1 as a float or as a double's high half; the last state adds infinities, NaN and zeros.
            const uint32_t value = Next(seed);
            w = (value & 0x807FFFFF) | (0x3C + (value >> 24 & 7)) << 24;
            if (state == States - 1 && (value >> 4 & 3) == 0)
                w = specials[(value >> 8) % 10];
        }
        out.flags = uint32_t(state * 5 + 1 & 15) << 28;
        for (uint32_t i = 0; i < MemorySize; i++)
            memory[i] = uint8_t(Next(seed) >> 11);
        for (int i = 0; i < count; i++)
        {
            uint32_t base, index;
            AddressRegisters(words[i], base, index);
            if (index < 13)
                out.r[index] = uint32_t(state) * 4;
            if (base < 15)
                out.r[base] = Memory + MemorySize / 2;
        }
    }

    // A NaN's sign and payload depend on the processor: every NaN counts as one value.
    inline void Normalize(State& state)
    {
        state.r[13] = 0;
        state.flags &= 0xF0000000;
        for (int i = 0; i < 64; i++)
            if ((state.vfp[i] & 0x7FFFFFFF) > 0x7F800000)
                state.vfp[i] = 0x7FC00000;
        for (int i = 0; i < 64; i += 2)
            if ((state.vfp[i + 1] & 0x7FFFFFFF) > 0x7FF00000 ||
                ((state.vfp[i + 1] & 0x7FFFFFFF) == 0x7FF00000 && state.vfp[i] != 0))
                state.vfp[i] = 0, state.vfp[i + 1] = 0x7FF80000;
    }

    inline uint64_t Checksum(uint64_t sum, State& state, const uint8_t* memory)
    {
        Normalize(state);
        auto add = [&](uint32_t value) { sum = (sum ^ value) * 0x100000001B3ull; };
        for (const uint32_t r : state.r)
            add(r);
        add(state.flags);
        for (const uint32_t w : state.vfp)
            add(w);
        for (uint32_t i = 0; i < MemorySize; i += 4)
            add(memory[i] | uint32_t(memory[i + 1]) << 8 | uint32_t(memory[i + 2]) << 16 |
                uint32_t(memory[i + 3]) << 24);
        return sum;
    }
    constexpr uint64_t ChecksumStart = 0xCBF29CE484222325ull;
}
