#include "gpu.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

// Four vertices at a time: each register is four vectors, one per component, a vertex in each lane. The compiler's own
// vectors, SSE2 and NEON alike.
namespace ctr::pica
{
    namespace
    {
        using Four = float __attribute__((vector_size(16)));
        using Mask = int32_t __attribute__((vector_size(16)));
        using Quad = std::array<Four, 4>;

        Four Same(float v) { return Four{ v, v, v, v }; }
        Four Choose(Mask mask, Four yes, Four no)
        {
            return std::bit_cast<Four>((mask & std::bit_cast<Mask>(yes)) | (~mask & std::bit_cast<Mask>(no)));
        }
        // The console's product: zero times anything, infinity included, is zero.
        Four Multiply(Four a, Four b)
        {
            const Four zero{};
            return std::bit_cast<Four>(std::bit_cast<Mask>(a * b) & ~((a == zero) | (b == zero)));
        }
        template <typename F>
        Four Each(Four v, F f)
        {
            return Four{ f(v[0]), f(v[1]), f(v[2]), f(v[3]) };
        }
        // A bit per lane.
        unsigned Lanes(Mask mask)
        {
            return unsigned(mask[0] & 1) | unsigned(mask[1] & 2) | unsigned(mask[2] & 4) | unsigned(mask[3] & 8);
        }
        unsigned Compare(Four a, Four b, unsigned op)
        {
            switch (op)
            {
            case 0: return Lanes(a == b);
            case 1: return Lanes(a != b);
            case 2: return Lanes(a < b);
            case 3: return Lanes(a <= b);
            case 4: return Lanes(a > b);
            case 5: return Lanes(a >= b);
            default: return 15;
            }
        }
        // Rows to columns: a register of four vertices, and back.
        Quad Turn(const Vec& a, const Vec& b, const Vec& c, const Vec& d)
        {
            const Four x = std::bit_cast<Four>(a), y = std::bit_cast<Four>(b), z = std::bit_cast<Four>(c),
                       w = std::bit_cast<Four>(d);
            const Four xy = __builtin_shufflevector(x, y, 0, 4, 1, 5),
                       xyHigh = __builtin_shufflevector(x, y, 2, 6, 3, 7),
                       zw = __builtin_shufflevector(z, w, 0, 4, 1, 5),
                       zwHigh = __builtin_shufflevector(z, w, 2, 6, 3, 7);
            return Quad{ __builtin_shufflevector(xy, zw, 0, 1, 4, 5), __builtin_shufflevector(xy, zw, 2, 3, 6, 7),
                __builtin_shufflevector(xyHigh, zwHigh, 0, 1, 4, 5),
                __builtin_shufflevector(xyHigh, zwHigh, 2, 3, 6, 7) };
        }
    }

    void Shader::SetDescriptor(unsigned index, uint32_t value)
    {
        Descriptor& d = m_descriptors[index & 127];
        d = {};
        for (unsigned slot = 0; slot < 3; ++slot)
        {
            const unsigned shift = 4 + slot * 9, select = value >> (shift + 1);
            for (unsigned i = 0; i < 4; ++i)
                d.select[slot][i] = uint8_t((select >> (6 - i * 2)) & 3);
            d.negate[slot] = (value >> shift) & 1 ? 0x80000000u : 0;
        }
        for (unsigned i = 0; i < 4; ++i)
            if (value & (8 >> i))
                d.write |= 1u << i;
    }

    void Shader::SetCode(unsigned index, uint32_t word)
    {
        Instruction& n = m_code[index & 4095];
        const uint32_t op = word >> 26;
        n = {};
        n.word = word;
        n.operation = uint8_t(op);
        if (op >= 0x20 && op < 0x2e)
            return;
        const uint8_t offset = uint8_t((word >> (op >= 0x30 ? 22 : 19)) & 3);
        if (op >= 0x30)
        {
            const bool inverted = op < 0x38;
            n.operation = MultiplyAdd;
            n.descriptor = word & 31;
            n.destination = (word >> 24) & 31;
            n.source[0] = (word >> 17) & 31;
            n.source[1] = uint8_t((word >> (inverted ? 12 : 10)) & (inverted ? 31 : 127));
            n.source[2] = uint8_t((word >> 5) & (inverted ? 127 : 31));
            n.offset[inverted ? 2 : 1] = offset;
            return;
        }
        // The same operations with the constant second.
        const bool inverted = op >= 0x18 && op <= 0x1b;
        if (inverted)
            n.operation = op == 0x18 ? 3 : op == 0x19 ? 4 : op == 0x1a ? 9 : 10;
        else if (op >= 0x2e)
            n.operation = CompareXy;
        n.descriptor = word & 127;
        n.destination = (word >> 21) & 31;
        n.source[0] = uint8_t((word >> (inverted ? 14 : 12)) & (inverted ? 31 : 127));
        n.source[1] = uint8_t((word >> 7) & (inverted ? 127 : 31));
        n.offset[inverted ? 1 : 0] = offset;
    }

    unsigned Shader::Run(
        const std::array<Vec, 16>* input, std::array<Vec, 16>* output, unsigned count, uint32_t entry) const
    {
        unsigned ran = 0;
        if (Run(input, output, count, entry, ran))
            return ran;
        // The vertices part at a branch: one at a time, in every lane, they do not.
        ran = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            unsigned alone = 0;
            Run(input + i, output + i, 1, entry, alone);
            ran |= alone << i;
        }
        return ran;
    }

    // False when the vertices do not all take the same branch. Otherwise `ran` has a bit for each, 0 if the program failed.
    bool Shader::Run(const std::array<Vec, 16>* input, std::array<Vec, 16>* output, unsigned count, uint32_t entry,
        unsigned& ran) const
    {
        // As an instruction numbers them: 16 inputs, 16 temporaries. Past them are the constants.
        std::array<Quad, 32> registers;
        std::array<Quad, 16> results{};
        // The lanes past `count` repeat a vertex.
        const unsigned lane[4] = { 0, count > 1 ? 1u : 0u, count > 2 ? 2u : 0u, count > 3 ? 3u : 0u };
        for (unsigned i = 0; i < 16; ++i)
            registers[i] = Turn(input[0][i], input[lane[1]][i], input[lane[2]][i], input[lane[3]][i]);
        std::memset(registers.data() + 16, 0, 16 * sizeof(Quad));
        struct Frame
        {
            unsigned end, resume, start, remaining;
            int increment, savedLoop;
            bool loop;
        };
        std::array<Frame, 32> stack;
        unsigned depth = 0, pc = entry;
        int address[2][4]{}, loop = 0;
        unsigned comparison[2]{}; // a bit per lane
        static constexpr Vec Ones{ 1, 1, 1, 1 };
        ran = 0;
        // Where an instruction's operand is: a register, one constant for every lane, or one for each.
        struct Operand
        {
            const Quad* registers;
            const Vec* constant[4];
            bool same;
            const uint8_t* select;
            Mask negate;
            Four operator[](unsigned i) const
            {
                const unsigned s = select[i];
                const Four v = registers ? (*registers)[s]
                               : same
                                   ? Same((*constant[0])[s])
                                   : Four{ (*constant[0])[s], (*constant[1])[s], (*constant[2])[s], (*constant[3])[s] };
                return std::bit_cast<Four>(std::bit_cast<Mask>(v) ^ negate);
            }
        };
        auto constant = [&](unsigned id, int offset) {
            if (offset < -128 || offset > 127)
                offset = 0;
            const unsigned uniform = (id - 32 + unsigned(offset)) & 127;
            return uniform < 96 ? &floats[uniform] : &Ones;
        };
        auto source = [&](const Instruction& n, const Descriptor& d, unsigned slot) {
            Operand o{ nullptr, {}, true, d.select[slot], {} };
            const int32_t sign = int32_t(d.negate[slot]);
            o.negate = Mask{ sign, sign, sign, sign };
            const unsigned id = n.source[slot], offset = n.offset[slot];
            if (id < 32)
                o.registers = &registers[id];
            else if (offset == 0 || offset == 3)
                o.constant[0] = constant(id, offset ? loop : 0);
            else
            {
                for (unsigned i = 0; i < 4; ++i)
                    o.constant[i] = constant(id, address[offset - 1][i]);
                o.same =
                    o.constant[0] == o.constant[1] && o.constant[0] == o.constant[2] && o.constant[0] == o.constant[3];
            }
            return o;
        };
        for (unsigned budget = 0; budget < 65536; ++budget)
        {
            while (depth && pc == stack[depth - 1].end)
            {
                Frame& f = stack[depth - 1];
                if (f.loop)
                {
                    loop += f.increment;
                    if (--f.remaining)
                    {
                        pc = f.start;
                        break;
                    }
                    loop = f.savedLoop;
                }
                pc = f.resume;
                --depth;
            }
            if (pc >= m_code.size())
                return true;
            const Instruction& n = m_code[pc++];
            const unsigned op = n.operation;
            if (op < 0x20 || op >= MultiplyAdd)
            {
                const Descriptor& d = m_descriptors[n.descriptor];
                const Operand a = source(n, d, 0);
                Quad result;
                // The components the instruction writes, each its own.
                auto components = [&](auto of) {
                    for (unsigned i = 0; i < 4; ++i)
                        if (d.write & (1u << i))
                            result[i] = of(i);
                };
                const Four one = Same(1), zero{};
                switch (op)
                {
                case 0:
                {
                    const Operand b = source(n, d, 1);
                    components([&](unsigned i) { return a[i] + b[i]; });
                    break;
                }
                case 1:
                case 2:
                case 3:
                {
                    const Operand b = source(n, d, 1);
                    Four sum = Multiply(a[0], b[0]) + Multiply(a[1], b[1]) + Multiply(a[2], b[2]);
                    if (op != 1)
                        sum += Multiply(op == 3 ? one : a[3], b[3]);
                    result.fill(sum);
                    break;
                }
                case 4:
                {
                    const Operand b = source(n, d, 1);
                    result = Quad{ one, Multiply(a[1], b[1]), a[2], b[3] };
                    break;
                }
                case 5: result.fill(Each(a[0], [](float v) { return std::exp2(v); })); break;
                case 6: result.fill(Each(a[0], [](float v) { return std::log2(v); })); break;
                case 7:
                {
                    const Four x = a[0], w = a[3];
                    result = Quad{ Choose(x < zero, zero, x),
                        Each(a[1], [](float v) { return std::clamp(v, -127.9961f, 127.9961f); }), zero,
                        Choose(w < zero, zero, w) };
                    comparison[0] = Lanes(x >= zero);
                    comparison[1] = Lanes(w >= zero);
                    break;
                }
                case 8:
                {
                    const Operand b = source(n, d, 1);
                    components([&](unsigned i) { return Multiply(a[i], b[i]); });
                    break;
                }
                case 9:
                {
                    const Operand b = source(n, d, 1);
                    components([&](unsigned i) { return Choose(a[i] >= b[i], one, zero); });
                    break;
                }
                case 10:
                {
                    const Operand b = source(n, d, 1);
                    components([&](unsigned i) { return Choose(a[i] < b[i], one, zero); });
                    break;
                }
                case 11:
                    components([&](unsigned i) { return Each(a[i], [](float v) { return std::floor(v); }); });
                    break;
                case 12:
                {
                    const Operand b = source(n, d, 1);
                    components([&](unsigned i) { return Choose(a[i] < b[i], b[i], a[i]); });
                    break;
                }
                case 13:
                {
                    const Operand b = source(n, d, 1);
                    components([&](unsigned i) { return Choose(b[i] < a[i], b[i], a[i]); });
                    break;
                }
                case 14: result.fill(one / a[0]); break;
                case 15: result.fill(one / Each(a[0], [](float v) { return std::sqrt(v); })); break;
                case 18:
                    for (unsigned i = 0; i < 2; ++i)
                        if (d.write & (1u << i))
                        {
                            const Four v = a[i];
                            for (unsigned l = 0; l < 4; ++l)
                                address[i][l] = std::isfinite(v[l]) ? int(std::clamp(v[l], -32768.0f, 32767.0f)) : 0;
                        }
                    continue;
                case 19: components([&](unsigned i) { return a[i]; }); break;
                case MultiplyAdd:
                {
                    const Operand b = source(n, d, 1), c = source(n, d, 2);
                    components([&](unsigned i) { return Multiply(a[i], b[i]) + c[i]; });
                    break;
                }
                case CompareXy:
                {
                    const Operand b = source(n, d, 1);
                    comparison[0] = Compare(a[0], b[0], (n.word >> 24) & 7);
                    comparison[1] = Compare(a[1], b[1], (n.word >> 21) & 7);
                    continue;
                }
                default: return true;
                }
                Quad& out = n.destination < 16 ? results[n.destination] : registers[n.destination];
                for (unsigned i = 0; i < 4; ++i)
                    if (d.write & (1u << i))
                        out[i] = result[i];
                continue;
            }
            if (op == 0x22)
            {
                for (unsigned i = 0; i < 16; ++i)
                {
                    const Quad& r = results[i];
                    const Quad rows = Turn(std::bit_cast<Vec>(r[0]), std::bit_cast<Vec>(r[1]), std::bit_cast<Vec>(r[2]),
                        std::bit_cast<Vec>(r[3]));
                    for (unsigned l = 0; l < count; ++l)
                        output[l][i] = std::bit_cast<Vec>(rows[l]);
                }
                ran = (1u << count) - 1;
                return true;
            }
            const uint32_t word = n.word;
            const unsigned target = (word >> 10) & 4095, length = word & 255;
            const unsigned cx = (word >> 25) & 1 ? comparison[0] : comparison[0] ^ 15,
                           cy = (word >> 24) & 1 ? comparison[1] : comparison[1] ^ 15;
            unsigned lanes = 0;
            switch ((word >> 22) & 3)
            {
            case 0: lanes = cx | cy; break;
            case 1: lanes = cx & cy; break;
            case 2: lanes = cx; break;
            default: lanes = cy; break;
            }
            const bool condition = lanes != 0;
            if ((op == 0x23 || op == 0x25 || op == 0x28 || op == 0x2c) && condition && lanes != 15)
                return false;
            const bool uniform = (booleans >> ((word >> 22) & 15)) & 1;
            if (op == 0x21)
                continue;
            if (op == 0x20 || op == 0x23)
            {
                if (op == 0x23 && !condition)
                    continue;
                while (depth && !stack[depth - 1].loop)
                    --depth;
                if (!depth)
                    return true;
                pc = stack[depth - 1].resume;
                loop = stack[depth - 1].savedLoop;
                --depth;
                continue;
            }
            if (op >= 0x24 && op <= 0x29)
            {
                if (depth == stack.size())
                    return true;
                if (op <= 0x26)
                {
                    if ((op == 0x25 && !condition) || (op == 0x26 && !uniform))
                        continue;
                    stack[depth++] = { target + length, pc, 0, 0, 0, 0, false };
                    pc = target;
                }
                else if (op == 0x29)
                {
                    const auto& integer = integers[(word >> 22) & 3];
                    stack[depth++] = { target + 1, target + 1, pc, unsigned(integer[0]) + 1, integer[2], loop, true };
                    loop = integer[1];
                }
                else if (op == 0x27 ? uniform : condition)
                    stack[depth++] = { target, target + length, 0, 0, 0, 0, false };
                else
                    pc = target;
                continue;
            }
            if (op == 0x2c || op == 0x2d)
            {
                if (op == 0x2c ? condition : uniform != bool(length & 1))
                    pc = target;
                continue;
            }
            return true; // 0x2a, 0x2b and the rest: not vertex shader instructions
        }
        return true;
    }
}
