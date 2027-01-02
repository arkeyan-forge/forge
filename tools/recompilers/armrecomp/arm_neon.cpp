// The NEON instructions written as calls to arm_lanes.h: the ones on lanes that arm_writer.cpp does not write out itself.
// Encodings: [ARM] A7.4 (data processing), A7.7 (element and structure loads and stores).
#include "arm_writer.h"
#include <bit>
#include <fmt/format.h>

using fmt::format;

namespace armrecomp
{
    namespace
    {
        uint32_t Bits(uint32_t word, int high, int low) { return word >> low & ((1u << (high - low + 1)) - 1); }
        bool Bit(uint32_t word, int at) { return (word >> at & 1) != 0; }
        uint32_t DReg(uint32_t word, int low, int extra)
        {
            return Bits(word, low + 3, low) | uint32_t(Bit(word, extra)) << 4;
        }
        std::string Lane(uint32_t size, bool isUnsigned)
        {
            return format("{}int{}_t", isUnsigned ? "u" : "", 8u << size);
        }
    }

    // `body` on the lanes x of Vn, y of Vm and o of Vd.
    void Writer::Map(uint32_t count, const std::string& out, const std::string& x, const std::string& y, uint32_t d,
        uint32_t n, uint32_t m, const std::string& body)
    {
        Line(format("arm::Map<{}, {}, {}, {}>(f.w, {}, {}, {}, [&]([[maybe_unused]] auto x, [[maybe_unused]] auto y, "
                    "[[maybe_unused]] auto o) {{ return {}; }});",
            count, out, x, y, d, n, m, body));
    }

    bool Writer::NeonLanes()
    {
        const bool u = Bit(m_word, 24), quad = Bit(m_word, 6);
        if (!Bit(m_word, 23))
            return NeonThreeSame();
        if (Bit(m_word, 4))
            return (Bits(m_word, 21, 19) != 0 || Bit(m_word, 7)) && NeonShift();
        if (Bits(m_word, 21, 20) != 3)
            return quad ? NeonScalar() : NeonLong();
        const uint32_t d = DReg(m_word, 12, 22), n = DReg(m_word, 16, 7), m = DReg(m_word, 0, 5);
        if (!u)
        {
            const uint32_t from = Bits(m_word, 11, 8);
            if (quad ? ((d | n | m) & 1) != 0 : from > 7)
                return false;
            Line(format("arm::Extract<{}>(f.w, {}, {}, {}, {});", quad ? 16 : 8, d, n, m, from));
            return true;
        }
        if (Bits(m_word, 11, 10) == 2)
        {
            const uint32_t registers = Bits(m_word, 9, 8) + 1;
            if (n + registers > 32)
                return false;
            Line(format("arm::Table<{}, {}>(f.w, {}, {}, {});", registers, quad, d, n, m));
            return true;
        }
        return !Bit(m_word, 11) && NeonTwoRegisters();
    }

    bool Writer::NeonThreeSame()
    {
        const bool u = Bit(m_word, 24), quad = Bit(m_word, 6);
        const uint32_t size = Bits(m_word, 21, 20);
        const uint32_t d = DReg(m_word, 12, 22), n = DReg(m_word, 16, 7), m = DReg(m_word, 0, 5);
        if (quad && ((d | n | m) & 1) != 0)
            return false;
        const uint32_t operation = Bits(m_word, 11, 8) << 1 | Bits(m_word, 4, 4);
        const uint32_t bytes = quad ? 16 : 8;
        if (operation >= 0x1A)
        {
            const bool second = Bit(m_word, 21);
            auto floats = [&](const char* out, const char* body) {
                Map(bytes / 4, out, "float", "float", d, n, m, body);
                return true;
            };
            auto pairs = [&](const char* body) {
                if (!quad)
                    Line(
                        format("arm::Pairs<2, float, float>(f.w, {}, {}, {}, [](float x, float y, float) {{ return {}; "
                               "}});",
                            d, n, m, body));
                return !quad;
            };
            if (Bit(m_word, 20))
                return false;
            switch (operation << 1 | uint32_t(u))
            {
            case 0x35: return second ? floats("float", "std::fabs(x - y)") : pairs("x + y");
            case 0x38: return !second && floats("uint32_t", "x == y ? -1 : 0");
            case 0x39: return floats("uint32_t", second ? "x > y ? -1 : 0" : "x >= y ? -1 : 0");
            case 0x3B:
                return floats("uint32_t",
                    second ? "std::fabs(x) > std::fabs(y) ? -1 : 0" : "std::fabs(x) >= std::fabs(y) ? -1 : 0");
            case 0x3C: return floats("float", second ? "arm::Min(x, y)" : "arm::Max(x, y)");
            case 0x3D: return pairs(second ? "arm::Min(x, y)" : "arm::Max(x, y)");
            case 0x3E: return floats("float", second ? "arm::RSqrtStep(x, y)" : "arm::RecipStep(x, y)");
            default: return false;
            }
        }
        const std::string type = Lane(size, u);
        auto lanes = [&](const char* body) {
            Map(bytes >> size, type, type, type, d, n, m, body);
            return true;
        };
        if (operation == 0x01)
            return lanes("arm::AddSaturated(x, y)");
        if (operation == 0x05)
            return lanes("arm::SubSaturated(x, y)");
        if (size == 3)
            return false;
        switch (operation)
        {
        case 0x00: return lanes("(int64_t(x) + y) >> 1");
        case 0x02: return lanes("(int64_t(x) + y + 1) >> 1");
        case 0x04: return lanes("(int64_t(x) - y) >> 1");
        case 0x06: return lanes("x > y ? -1 : 0");
        case 0x07: return lanes("x >= y ? -1 : 0");
        case 0x0C: return lanes("x > y ? x : y");
        case 0x0D: return lanes("x < y ? x : y");
        case 0x0E: return lanes("x > y ? int64_t(x) - y : int64_t(y) - x");
        case 0x0F: return lanes("o + (x > y ? int64_t(x) - y : int64_t(y) - x)");
        case 0x11: return !u && lanes("(x & y) != 0 ? -1 : 0");
        case 0x14:
        case 0x15: // vpmax, vpmin
            if (quad)
                return false;
            Line(
                format("arm::Pairs<{0}, {1}, {1}>(f.w, {2}, {3}, {4}, [](auto x, auto y, auto) {{ return x {5} y ? x : "
                       "y; }});",
                    8 >> size, type, d, n, m, operation == 0x14 ? ">" : "<"));
            return true;
        default: return false;
        }
    }

    // Two registers and a shift by a constant.
    bool Writer::NeonShift()
    {
        const bool u = Bit(m_word, 24), quad = Bit(m_word, 6), wide = Bit(m_word, 7);
        const uint32_t operation = Bits(m_word, 11, 8), imm = Bits(m_word, 21, 16);
        if (!wide && imm < 8)
            return false; // an immediate operand, not a shift
        const uint32_t d = DReg(m_word, 12, 22), m = DReg(m_word, 0, 5);
        const uint32_t size = wide ? 3 : uint32_t(std::bit_width(imm)) - 4;
        const uint32_t bits = 8u << size;
        const uint32_t left = wide ? imm : imm - bits, right = bits - left;
        if (operation < 8)
        {
            if (quad && ((d | m) & 1) != 0)
                return false;
            const std::string type = Lane(size, u), raw = Lane(size, true);
            auto lanes = [&](const std::string& lane, const std::string& body) {
                Map((quad ? 16 : 8) >> size, lane, lane, lane, d, m, m, body);
                return true;
            };
            switch (operation)
            {
            case 0:
            case 2: return lanes(type, format("arm::Right<{}, {}>(x)", right, operation == 2));
            case 1:
            case 3: return lanes(type, format("uint64_t(o) + arm::Right<{}, {}>(x)", right, operation == 3));
            case 4: // vsri: the bits shifted in are Vd's
                return u &&
                       lanes(raw, right == bits ? "o" : format("x >> {0} | (o & ~({1}(~{1}(0)) >> {0}))", right, raw));
            case 5: // vshl, vsli
                return lanes(raw, u ? format("uint64_t(x) << {0} | (o & ((uint64_t(1) << {0}) - 1))", left)
                                    : format("uint64_t(x) << {}", left));
            default: return false; // the saturating ones
            }
        }
        if (operation >= 14) // vcvt with a fixed-point number
        {
            if (wide || size != 2 || (quad && ((d | m) & 1) != 0))
                return false;
            const std::string type = Lane(2, u), scale = format("{}.0", 1ull << right);
            if (operation == 14)
                Map(quad ? 4 : 2, "float", type, type, d, m, m, format("float(double(x) / {})", scale));
            else
                Map(quad ? 4 : 2, "uint32_t", "float", "float", d, m, m,
                    format("arm::ToInt<{}>(double(x) * {})", type, scale));
            return true;
        }
        if (wide || size == 3)
            return false;
        const uint32_t count = 8 >> size;
        if (operation == 10) // vshll
        {
            if (quad || (d & 1) != 0)
                return false;
            Map(count, Lane(size + 1, u), Lane(size, u), Lane(size, u), d, m, m,
                format("uint64_t(int64_t(x)) << {}", left));
            return true;
        }
        if (operation > 9 || (m & 1) != 0)
            return false;
        // To half the width: cut (vshrn), or saturated from a signed or unsigned lane.
        const bool saturate = operation == 9 || u;
        const std::string from = Lane(size + 1, operation == 9 && u), to = Lane(size, u || !saturate);
        const std::string value = format("arm::Right<{}, {}>(x)", right, quad);
        Map(count, to, from, from, d, m, m, saturate ? format("arm::Saturate<{}>({})", to, value) : value);
        return true;
    }

    // Three registers of different lengths.
    bool Writer::NeonLong()
    {
        const bool u = Bit(m_word, 24);
        const uint32_t size = Bits(m_word, 21, 20), operation = Bits(m_word, 11, 8), count = 8 >> size;
        const uint32_t d = DReg(m_word, 12, 22), n = DReg(m_word, 16, 7), m = DReg(m_word, 0, 5);
        const std::string narrow = Lane(size, u), wide = Lane(size + 1, u);
        if (operation == 4 || operation == 6) // vaddhn, vsubhn and their rounded forms: the high halves
        {
            if (((n | m) & 1) != 0)
                return false;
            const std::string type = Lane(size + 1, true);
            Map(count, Lane(size, true), type, type, d, n, m,
                format("{}(uint64_t(x) {} y + {}) >> {}", type, operation == 4 ? "+" : "-",
                    u ? 1ull << ((8u << size) - 1) : 0ull, 8u << size));
            return true;
        }
        if ((d & 1) != 0)
            return false;
        auto lanes = [&](const std::string& x, const char* body) {
            Map(count, wide, x, narrow, d, n, m, body);
            return true;
        };
        switch (operation)
        {
        case 0: return lanes(narrow, "int64_t(x) + y");
        case 1: return (n & 1) == 0 && lanes(wide, "uint64_t(x) + y");
        case 2: return lanes(narrow, "int64_t(x) - y");
        case 3: return (n & 1) == 0 && lanes(wide, "uint64_t(x) - y");
        case 5: return lanes(narrow, "uint64_t(o) + (x > y ? int64_t(x) - y : int64_t(y) - x)");
        case 7: return lanes(narrow, "x > y ? int64_t(x) - y : int64_t(y) - x");
        case 8: return lanes(narrow, "uint64_t(o) + uint64_t(x) * y");
        case 10: return lanes(narrow, "uint64_t(o) - uint64_t(x) * y");
        case 12: return lanes(narrow, "uint64_t(x) * y");
        default: return false; // the doubling and the polynomial ones
        }
    }

    // Two registers and a lane.
    bool Writer::NeonScalar()
    {
        const bool u = Bit(m_word, 24);
        const uint32_t size = Bits(m_word, 21, 20), operation = Bits(m_word, 11, 8);
        const uint32_t d = DReg(m_word, 12, 22), n = DReg(m_word, 16, 7);
        const uint32_t m = size == 1 ? m_word & 7 : m_word & 15;
        const uint32_t lane = size == 1 ? Bits(m_word, 5, 5) << 1 | Bits(m_word, 3, 3) : Bits(m_word, 5, 5);
        if (size == 0)
            return false;
        const uint32_t kind = operation & 3;
        if (operation > 10 || kind == 3 || (kind == 1 && size != 2))
            return false;
        const bool isLong = kind == 2; // bit 24: unsigned, else quad
        if (isLong ? (d & 1) != 0 : u && ((d | n) & 1) != 0)
            return false;
        const std::string type = kind == 1 ? "float" : Lane(size, !isLong || u);
        const std::string out = isLong ? Lane(size + 1, u) : type;
        const std::string product = kind == 1 ? "x * scalar" : "uint64_t(x) * scalar";
        const std::string sum = kind == 1 ? "o" : "uint64_t(o)";
        Line(format("{{ const auto scalar = arm::GetLane<{}>(f.w, {}, {});", type, m, lane));
        Map((isLong || !u ? 8 : 16) >> size, out, type, type, d, n, n,
            operation >= 8 ? product : sum + (operation >= 4 ? " - " : " + ") + product);
        Line("}");
        return true;
    }

    bool Writer::NeonTwoRegisters()
    {
        const bool quad = Bit(m_word, 6);
        const uint32_t size = Bits(m_word, 19, 18), group = Bits(m_word, 17, 16), operation = Bits(m_word, 10, 7);
        const uint32_t d = DReg(m_word, 12, 22), m = DReg(m_word, 0, 5);
        const uint32_t bytes = quad ? 16 : 8;
        if (group == 2 && (operation == 4 || operation == 5)) // vqmovun, vqmovn
        {
            if (size == 3 || (m & 1) != 0 || (operation == 4 && !quad))
                return false;
            const std::string to = Lane(size, quad), from = Lane(size + 1, operation == 5 && quad);
            Map(8 >> size, to, from, from, d, m, m, format("arm::Saturate<{}>(x)", to));
            return true;
        }
        if (quad && ((d | m) & 1) != 0)
            return false;
        if (group == 0 && operation < 3) // vrev64, vrev32, vrev16
        {
            if (size + operation >= 3)
                return false;
            Line(format("arm::Reverse<{}, {}, {}>(f.w, {}, {});", Lane(size, true), 8u >> operation >> size,
                bytes >> size, d, m));
            return true;
        }
        if (group == 0 && (operation & 14) == 4 && size != 3) // vpaddl
        {
            Line(format(
                "arm::Pairs<{}, {}, {}>(f.w, {}, {}, {}, [](auto x, auto y, auto) {{ return int64_t(x) + y; }});",
                bytes >> (size + 1), Lane(size + 1, Bit(m_word, 7)), Lane(size, Bit(m_word, 7)), d, m, m + quad));
            return true;
        }
        if (group == 0 && (operation & 14) == 12 && size != 3) // vpadal
        {
            Line(
                format("arm::Pairs<{}, {}, {}>(f.w, {}, {}, {}, [](auto x, auto y, auto o) {{ return uint64_t(o) + x + "
                       "y; }});",
                    bytes >> (size + 1), Lane(size + 1, Bit(m_word, 7)), Lane(size, Bit(m_word, 7)), d, m, m + quad));
            return true;
        }
        if (group == 1 && size != 3) // against zero
        {
            static constexpr const char* Bodies[] = { "x > 0 ? -1 : 0", "x >= 0 ? -1 : 0", "x == 0 ? -1 : 0",
                "x <= 0 ? -1 : 0", "x < 0 ? -1 : 0" };
            const bool floats = Bit(m_word, 10);
            const uint32_t kind = operation & 7;
            if (floats && size != 2)
                return false;
            const std::string type = floats ? "float" : Lane(size, false);
            if (kind < 5)
                Map(bytes >> size, Lane(size, true), type, type, d, m, m, Bodies[kind]);
            else if (kind == 6 && !floats)
                Map(bytes >> size, Lane(size, true), type, type, d, m, m, "x < 0 ? -int64_t(x) : x");
            else
                return false;
            return true;
        }
        if (group == 2 && operation == 0 && size == 0) // vswp
        {
            for (uint32_t i = 0; i < bytes / 8; i++)
                Line(format(
                    "{{ const uint64_t value = f.U({0}); f.U({0}, f.U({1})); f.U({1}, value); }}", d + i, m + i));
            return true;
        }
        if (group == 2 && operation >= 1 && operation <= 3)
        {
            // Two lanes a register: vuzp and vzip are vtrn's encoding there.
            if (size == 3 || d == m || (operation != 1 && !quad && size == 2))
                return false;
            static constexpr const char* Kinds[] = { "Transpose", "Unzip", "Zip" };
            Line(format("arm::Permute<arm::{}, {}, {}>(f.w, {}, {});", Kinds[operation - 1], Lane(size, true),
                bytes >> size, d, m));
            return true;
        }
        if (group == 3 && size == 2 && (operation == 10 || operation == 11))
        {
            Map(bytes / 4, "float", "float", "float", d, m, m,
                operation == 10 ? "arm::RecipEstimate(x)" : "arm::RSqrtEstimate(x)");
            return true;
        }
        return false;
    }

    // Loads and stores of elements and structures: the lanes of `structure` registers alternate in memory.
    bool Writer::NeonElements()
    {
        const bool load = Bit(m_word, 21);
        const uint32_t d = DReg(m_word, 12, 22), rn = Bits(m_word, 19, 16), rm = m_word & 15;
        uint32_t size = 0, structure = 0, step = 1, repeat = 1, first = 0, lanes = 0;
        bool all = false;
        if (!Bit(m_word, 23))
        {
            size = Bits(m_word, 7, 6);
            lanes = 8 >> size;
            switch (Bits(m_word, 11, 8))
            {
            case 0: structure = 4; break;
            case 1: structure = 4, step = 2; break;
            case 3: structure = 2, step = 2, repeat = 2; break;
            case 4: structure = 3; break;
            case 5: structure = 3, step = 2; break;
            case 8: structure = 2; break;
            case 9: structure = 2, step = 2; break;
            default: return false;
            }
            if (size == 3)
                return false;
        }
        else
        {
            structure = Bits(m_word, 9, 8) + 1;
            size = Bits(m_word, 11, 10);
            lanes = 1;
            if (size == 3) // one element to every lane
            {
                all = true;
                size = Bits(m_word, 7, 6);
                if (!load || size == 3)
                    return false;
                (structure == 1 ? repeat : step) = Bits(m_word, 5, 5) + 1;
            }
            else
            {
                first = Bits(m_word, 7, 5) >> size;
                step = structure > 1 && size > 0 && Bit(m_word, 4 + int(size)) ? 2 : 1;
            }
        }
        if (rn == 15 || d + (structure - 1) * step + (repeat - 1) > 31)
            return false;
        const std::string type = Lane(size, true);
        const uint32_t elements = all ? structure : structure * repeat * lanes;
        Line(format("{{ const uint32_t a = {};", R(rn)));
        if (rm != 15)
            Line(format("{} = a + {};", Set(rn), rm == 13 ? std::to_string(elements << size) : R(rm)));
        for (uint32_t i = 0; i < elements; i++)
        {
            const uint32_t at = i << size, lane = first + i / structure % lanes;
            const uint32_t to = d + i % structure * step + i / structure / lanes;
            if (all)
                for (uint32_t r = 0; r < repeat; r++)
                    Line(format("f.U({}, arm::Splat(arm::Load<{}>(base, a + {})));", to + r, type, at));
            else if (load)
                Line(format("arm::SetLane(f.w, {}, {}, arm::Load<{}>(base, a + {}));", to, lane, type, at));
            else
                Line(format("arm::Store(base, a + {}, arm::GetLane<{}>(f.w, {}, {}));", at, type, to, lane));
        }
        Line("}");
        return true;
    }
}
