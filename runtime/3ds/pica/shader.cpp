#include "gpu.h"
#include <algorithm>
#include <cmath>

namespace ctr::pica
{
    namespace
    {
        bool Compare(float a, float b, unsigned op)
        {
            switch (op)
            {
            case 0: return a == b;
            case 1: return a != b;
            case 2: return a < b;
            case 3: return a <= b;
            case 4: return a > b;
            case 5: return a >= b;
            default: return true;
            }
        }
        float Multiply(float a, float b) { return a == 0 || b == 0 ? 0 : a * b; }
    }
    bool Shader::Run(const std::array<Vec, 16>& input, std::array<Vec, 16>& output, uint32_t entry) const
    {
        std::array<Vec, 16> temporary{};
        struct Frame
        {
            unsigned end, resume, start, remaining;
            int increment, savedLoop;
            bool loop;
        };
        std::array<Frame, 32> stack{};
        unsigned depth = 0, pc = entry;
        int address[3]{};
        bool comparison[2]{};
        output = {};
        static constexpr Vec Ones{ 1, 1, 1, 1 };
        auto source = [&](unsigned id, unsigned index, uint32_t descriptor, unsigned slot) {
            const Vec* v;
            if (id >= 32)
            {
                int offset = index ? address[index - 1] : 0;
                if (offset < -128 || offset > 127)
                    offset = 0;
                const unsigned uniform = (id - 32 + unsigned(offset)) & 127;
                v = uniform < 96 ? &floats[uniform] : &Ones;
            }
            else
                v = id < 16 ? &input[id] : &temporary[id - 16];
            const unsigned shift = 4 + slot * 9, select = descriptor >> (shift + 1);
            const float sign = (descriptor >> shift) & 1 ? -1.0f : 1.0f;
            return Vec{ (*v)[(select >> 6) & 3] * sign, (*v)[(select >> 4) & 3] * sign, (*v)[(select >> 2) & 3] * sign,
                (*v)[select & 3] * sign };
        };
        auto Arithmetic = [&](uint32_t word, uint32_t op) {
            const bool mad = op >= 0x30, inverse = op == 0x18 || op == 0x19 || op == 0x1a || op == 0x1b;
            const uint32_t descriptor = descriptors[word & (mad ? 31 : 127)];
            const unsigned index = (word >> (mad ? 22 : 19)) & 3;
            Vec a{}, b{}, c{}, result{};
            unsigned destination = (word >> 21) & 31;
            if (mad)
            {
                const bool inverted = op < 0x38;
                destination = (word >> 24) & 31;
                a = source((word >> 17) & 31, 0, descriptor, 0);
                b = source((word >> (inverted ? 12 : 10)) & (inverted ? 31 : 127), inverted ? 0 : index, descriptor, 1);
                c = source((word >> 5) & (inverted ? 127 : 31), inverted ? index : 0, descriptor, 2);
                for (unsigned i = 0; i < 4; ++i)
                    result[i] = Multiply(a[i], b[i]) + c[i];
            }
            else
            {
                a = source((word >> (inverse ? 14 : 12)) & (inverse ? 31 : 127), inverse ? 0 : index, descriptor, 0);
                b = source((word >> 7) & (inverse ? 127 : 31), inverse ? index : 0, descriptor, 1);
                if (op >= 0x2e)
                {
                    comparison[0] = Compare(a[0], b[0], (word >> 24) & 7);
                    comparison[1] = Compare(a[1], b[1], (word >> 21) & 7);
                    return true;
                }
                unsigned arithmetic = op;
                if (inverse)
                    arithmetic = op == 0x18 ? 3 : op == 0x19 ? 4 : op == 0x1a ? 9 : 10;
                float dot = 0;
                if (arithmetic >= 1 && arithmetic <= 3)
                {
                    const unsigned n = arithmetic == 1 ? 3 : 4;
                    for (unsigned i = 0; i < n; ++i)
                        dot += Multiply(arithmetic == 3 && i == 3 ? 1 : a[i], b[i]);
                }
                switch (arithmetic)
                {
                case 0:
                    for (unsigned i = 0; i < 4; ++i)
                        result[i] = a[i] + b[i];
                    break;
                case 1:
                case 2:
                case 3: result.fill(dot); break;
                case 4: result = { 1, Multiply(a[1], b[1]), a[2], b[3] }; break;
                case 5: result.fill(std::exp2(a[0])); break;
                case 6: result.fill(std::log2(a[0])); break;
                case 7:
                    result = { std::max(a[0], 0.0f), std::clamp(a[1], -127.9961f, 127.9961f), 0, std::max(a[3], 0.0f) };
                    comparison[0] = a[0] >= 0;
                    comparison[1] = a[3] >= 0;
                    break;
                case 8:
                    for (unsigned i = 0; i < 4; ++i)
                        result[i] = Multiply(a[i], b[i]);
                    break;
                case 9:
                    for (unsigned i = 0; i < 4; ++i)
                        result[i] = a[i] >= b[i] ? 1 : 0;
                    break;
                case 10:
                    for (unsigned i = 0; i < 4; ++i)
                        result[i] = a[i] < b[i] ? 1 : 0;
                    break;
                case 11:
                    for (unsigned i = 0; i < 4; ++i)
                        result[i] = std::floor(a[i]);
                    break;
                case 12:
                    for (unsigned i = 0; i < 4; ++i)
                        result[i] = std::max(a[i], b[i]);
                    break;
                case 13:
                    for (unsigned i = 0; i < 4; ++i)
                        result[i] = std::min(a[i], b[i]);
                    break;
                case 14: result.fill(1 / a[0]); break;
                case 15: result.fill(1 / std::sqrt(a[0])); break;
                case 18:
                case 19: result = a; break;
                default: return false;
                }
            }
            if (op == 0x12)
            {
                for (unsigned i = 0; i < 2; ++i)
                    if (descriptor & (8 >> i))
                        address[i] = std::isfinite(a[i]) ? int(std::clamp(a[i], -32768.0f, 32767.0f)) : 0;
            }
            else
            {
                Vec& out = destination < 16 ? output[destination] : temporary[destination - 16];
                for (unsigned i = 0; i < 4; ++i)
                    if (descriptor & (8 >> i))
                        out[i] = result[i];
            }
            return true;
        };
        for (unsigned budget = 0; budget < 65536; ++budget)
        {
            while (depth && pc == stack[depth - 1].end)
            {
                Frame& f = stack[depth - 1];
                if (f.loop)
                {
                    address[2] += f.increment;
                    if (--f.remaining)
                    {
                        pc = f.start;
                        break;
                    }
                    address[2] = f.savedLoop;
                }
                pc = f.resume;
                --depth;
            }
            if (pc >= code.size())
                return false;
            const uint32_t word = code[pc++], op = word >> 26;
            if (op == 0x22)
                return true;
            if (op < 0x20 || op >= 0x2e)
            {
                if (!Arithmetic(word, op))
                    return false;
                continue;
            }
            const unsigned target = (word >> 10) & 4095, count = word & 255;
            const bool cx = comparison[0] == bool((word >> 25) & 1), cy = comparison[1] == bool((word >> 24) & 1);
            bool condition = false;
            switch ((word >> 22) & 3)
            {
            case 0: condition = cx || cy; break;
            case 1: condition = cx && cy; break;
            case 2: condition = cx; break;
            case 3: condition = cy; break;
            }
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
                    return false;
                pc = stack[depth - 1].resume;
                address[2] = stack[depth - 1].savedLoop;
                --depth;
                continue;
            }
            if (op >= 0x24 && op <= 0x29)
            {
                if (depth == stack.size())
                    return false;
                if (op <= 0x26)
                {
                    if ((op == 0x25 && !condition) || (op == 0x26 && !uniform))
                        continue;
                    stack[depth++] = { target + count, pc, 0, 0, 0, 0, false };
                    pc = target;
                }
                else if (op == 0x29)
                {
                    const auto& integer = integers[(word >> 22) & 3];
                    stack[depth++] = { target + 1, target + 1, pc, unsigned(integer[0]) + 1, integer[2], address[2],
                        true };
                    address[2] = integer[1];
                }
                else if (op == 0x27 ? uniform : condition)
                    stack[depth++] = { target, target + count, 0, 0, 0, 0, false };
                else
                    pc = target;
                continue;
            }
            if (op == 0x2c || op == 0x2d)
            {
                if (op == 0x2c ? condition : uniform != bool(count & 1))
                    pc = target;
                continue;
            }
            return false; // 0x2a, 0x2b and the rest: not vertex shader instructions
        }
        return false;
    }
}
