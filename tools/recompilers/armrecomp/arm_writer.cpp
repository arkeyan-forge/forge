#include "arm_writer.h"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <fmt/format.h>

using fmt::format;

namespace armrecomp
{
    namespace
    {
        uint32_t Bits(uint32_t word, int high, int low) { return word >> low & ((1u << (high - low + 1)) - 1); }
        bool Bit(uint32_t word, int at) { return (word >> at & 1) != 0; }
        std::string Hex(uint32_t value) { return format("0x{:X}u", value); }
        std::string Hex64(uint64_t value) { return format("0x{:X}ull", value); }
        constexpr uint32_t Always = 14;
        constexpr const char* ShiftNames[] = { "arm::Lsl", "arm::Lsr", "arm::Asr", "arm::Ror" };

        // A VFP or NEON register number: the extra bit is the top one for d registers, the bottom one for s registers.
        uint32_t DReg(uint32_t word, int low, int extra)
        {
            return Bits(word, low + 3, low) | uint32_t(Bit(word, extra)) << 4;
        }
        uint32_t SReg(uint32_t word, int low, int extra)
        {
            return Bits(word, low + 3, low) << 1 | uint32_t(Bit(word, extra));
        }
        std::string LaneType(uint32_t size, bool isUnsigned)
        {
            return format("{}int{}_t", isUnsigned ? "u" : "", 8u << size);
        }
        // VFPExpandImm ([ARM] A7.5.1): a sign, three bits of exponent, four of fraction.
        uint32_t ExpandFloat(uint32_t imm)
        {
            return (imm & 0x80) << 24 | ((imm & 0x40) != 0 ? 0x3E000000u : 0x40000000u) | (imm & 0x3F) << 19;
        }
        uint64_t ExpandDouble(uint32_t imm)
        {
            return uint64_t(imm & 0x80) << 56 | ((imm & 0x40) != 0 ? 0x3FC0000000000000ull : 0x4000000000000000ull) |
                   uint64_t(imm & 0x3F) << 48;
        }
        // Loads and stores of iWMMXt registers, which no ARMv7 processor has: GCC's unwinder holds them, and never gets
        // to them.
        bool Iwmmxt(uint32_t word) { return (word & 0x0E000E00) == 0x0C000000 && (word & 0x01200000) != 0; }
        void ReplaceAll(std::string& text, std::string_view from, const std::string& to)
        {
            for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size())
                text.replace(at, from.size(), to);
        }
    }

    Writer::Writer(Translator& translator, const Function& function)
        : m_translator(&translator), m_image(&translator.m_image), m_function(&function)
    {}

    bool Writer::Known(uint32_t word)
    {
        if (word >> 28 < 15 && (word & 0x0E000000) == 0x0A000000)
            return true; // b, bl
        static const Image noImage;
        static Translator noTranslator(noImage);
        static const Function noFunction;
        Writer writer(noTranslator, noFunction);
        writer.m_word = word;
        return writer.Instruction();
    }

    std::string Writer::R(uint32_t index)
    {
        if (index == 15)
            return Hex(VisiblePc());
        return Set(index);
    }

    std::string Writer::Set(uint32_t index)
    {
        m_used.set(index);
        return format("r{}", index);
    }

    void Writer::Line(const std::string& text) { m_out += "    " + text + "\n"; }

    // ---- Conditions and flags

    std::string Writer::Condition(uint32_t condition) const
    {
        static constexpr const char* FromFlags[] = { "z", "!z", "c", "!c", "n", "!n", "v", "!v", "(c && !z)",
            "(!c || z)", "n == v", "n != v", "(!z && n == v)", "(z || n != v)" };
        static constexpr const char* FromCompare[] = { "ca == cb", "ca != cb", "ca >= cb", "ca < cb", "n", "!n", "v",
            "!v", "ca > cb", "ca <= cb", "int32_t(ca) >= int32_t(cb)", "int32_t(ca) < int32_t(cb)",
            "int32_t(ca) > int32_t(cb)", "int32_t(ca) <= int32_t(cb)" };
        return m_compared ? FromCompare[condition] : FromFlags[condition];
    }

    void Writer::Subtract(const std::string& a, const std::string& b)
    {
        // ca and cb keep the operands: a condition that follows compares them, which the compiler handles better.
        Line(format("ca = {}; cb = {};", a, b));
        Line("x = ca - cb; n = x >> 31; z = x == 0; c = ca >= cb; v = ((ca ^ cb) & (ca ^ x)) >> 31;");
        m_compared = true;
    }

    // ---- Operands

    Writer::Operand Writer::Shifter()
    {
        if (Bit(m_word, 25))
        {
            const uint32_t rotation = Bits(m_word, 11, 8) * 2;
            const uint32_t value = std::rotr(m_word & 0xFF, int(rotation));
            return { Hex(value), rotation == 0 ? "" : (value >> 31) != 0 ? "true" : "false" };
        }
        const std::string rm = R(m_word & 15);
        const uint32_t type = Bits(m_word, 6, 5);
        if (Bit(m_word, 4))
        {
            const std::string amount = R(Bits(m_word, 11, 8));
            return { format("arm::Shift<{}>({}, {})", ShiftNames[type], rm, amount),
                format("arm::ShiftCarry<{}>({}, {}, c)", ShiftNames[type], rm, amount) };
        }
        return ImmediateShift(rm, type, Bits(m_word, 11, 7));
    }

    Writer::Operand Writer::ImmediateShift(const std::string& rm, uint32_t type, uint32_t amount)
    {
        const std::string last = format("({} >> {} & 1)", rm, (amount == 0 ? 32 : amount) - 1);
        switch (type)
        {
        case 0:
            if (amount == 0)
                return { rm, "" };
            return { format("({} << {})", rm, amount), format("({} >> {} & 1)", rm, 32 - amount) };
        case 1: return { amount == 0 ? "0u" : format("({} >> {})", rm, amount), last };
        case 2: return { format("uint32_t(int32_t({}) >> {})", rm, amount == 0 ? 31 : amount), last };
        default:
            if (amount == 0) // rrx
                return { format("(uint32_t(c) << 31 | {} >> 1)", rm), format("({} & 1)", rm) };
            return { format("std::rotr({}, {})", rm, amount), last };
        }
    }

    // ---- Control flow

    void Writer::Return() { Line("@R return;"); }

    // A loaded pc returns to the caller when it is the lr the function came with. Another function's start (a thunk
    // that pops the method it found) is a jump there; anything else, a return address the function's own entry did
    // not see (a function cut in two), is still a return.
    void Writer::ReturnTo(const std::string& address)
    {
        Line(format("x = {};", address));
        if (m_image->systemCalls) // a waiting frame's return address, the innermost or an outer one
        {
            Line("if (arm::ReturnsTo(ctx, x)) {");
            Return();
            Line("}");
        }
        // No frame waits for a console's own lr when hand-written code set it before a jump: a jump there.
        Line(m_image->systemCalls ? "if (arm::Target(ctx, x) != ArmBadCall) {"
                                  : "if (x != entry && arm::Target(ctx, x) != ArmBadCall) {");
        Line("@A [[clang::musttail]] return arm::Target(ctx, x)(ctx, base); }");
        Return();
    }

    void Writer::Trap(uint32_t address) { Line(format("@A ArmTrap(ctx, {});", Hex(address))); }

    void Writer::Jump(uint32_t target)
    {
        if (m_function->labels.contains(target))
        {
            if (target <= m_pc && m_image->systemCalls) // a loop: the kernel's chance to preempt
                Line("if (__builtin_expect(__atomic_load_n(&ctx.preempt, __ATOMIC_RELAXED), 0)) "
                     "ArmSystemCall(ctx, ArmYield);");
            Line(format("goto loc_{:X};", target));
        }
        else if (const Import* import = m_image->FindImport(target))
            Line(format("@O imp_{}(ctx, base); return;", import->name));
        else if (m_translator->IsFunction(target))
            Line(format("@A [[clang::musttail]] return {}(ctx, base);", Translator::Name(target)));
        else
            Trap(m_pc);
    }

    void Writer::JumpRegister(const std::string& target)
    {
        if (const uint32_t returns = m_translator->LinkedJump(m_pc); returns != 0)
        {
            Line(format("x = {}; @O ctx.r[14] = {}; @P arm::Target(ctx, x)(ctx, base); @I", target, Hex(returns)));
            if (returns != m_pc + 4)
                Jump(returns); // past the words the callee reads
        }
        else if (m_image->InsideSymbolOf(m_function->begin, m_function->begin))
        {
            // A subroutine inside its caller's symbol (a finally block) returns through the register it kept lr in:
            // to no function, but back to its caller's call, every register with it.
            Line(format("x = {}; @A if (arm::Target(ctx, x) == ArmBadCall) return; "
                        "[[clang::musttail]] return arm::Target(ctx, x)(ctx, base);",
                target));
        }
        else if (m_image->systemCalls) // "mov r6, lr; ...; mov pc, r6" returns
        {
            Line(format("x = {}; if (arm::ReturnsTo(ctx, x)) {{", target));
            Return();
            Line("}");
            Line("@A [[clang::musttail]] return arm::Target(ctx, x)(ctx, base);");
        }
        else
            Line(format("x = {}; @A [[clang::musttail]] return arm::Target(ctx, x)(ctx, base);", target));
    }

    void Writer::Call(uint32_t target)
    {
        const Import* import = m_image->FindImport(target);
        // libgcc's compares that answer in the flags, which a translated call does not carry back: compared here,
        // as vcmp sets them (unordered: C and V). r0-r3 are kept.
        static const std::map<std::string, std::pair<bool, bool>> flagCompares = { // double, reversed
            { "__aeabi_cdcmple", { true, false } }, { "__aeabi_cdcmpeq", { true, false } },
            { "__aeabi_cdrcmple", { true, true } }, { "__aeabi_cfcmple", { false, false } },
            { "__aeabi_cfcmpeq", { false, false } }, { "__aeabi_cfrcmple", { false, true } }
        };
        const auto compare = std::find_if(flagCompares.begin(), flagCompares.end(), [&](const auto& entry) {
            if (import != nullptr)
                return import->name == entry.first;
            const auto exported = m_image->exports.find(entry.first);
            return exported != m_image->exports.end() && exported->second == target;
        });
        if (compare != flagCompares.end())
        {
            const auto [wide, reversed] = compare->second;
            const std::string a = wide ? format("std::bit_cast<double>(uint64_t({}) << 32 | {})", R(1), R(0))
                                       : format("std::bit_cast<float>({})", R(0));
            const std::string b = wide ? format("std::bit_cast<double>(uint64_t({}) << 32 | {})", R(3), R(2))
                                       : format("std::bit_cast<float>({})", R(1));
            Line(format("{{ const auto fa = {}, fb = {};", reversed ? b : a, reversed ? a : b));
            Line("n = fa < fb; z = fa == fb; c = !(fa < fb); v = fa != fa || fb != fb; }");
            m_compared = false;
            return;
        }
        if (import != nullptr && (import->name == "setjmp" || import->name == "_setjmp"))
        {
            Set(0);
            Line("@A ctx.r[0] = uint32_t(setjmp(*ArmSetjmpBuffer(ctx, r0))); @B");
        }
        else if (import == nullptr && !m_translator->IsFunction(target))
            Trap(m_pc);
        else if (m_image->InsideSymbolOf(target, m_pc))
        {
            // A subroutine inside the caller's own symbol, as a finally block is: it shares the caller's frame and
            // reads any register, r11 included.
            Line(format("@A ctx.r[14] = {}; {}(ctx, base); @B", Hex(ReturnAddress()), Translator::Name(target)));
        }
        else
            Line(format("@O ctx.r[14] = {}; @P {}(ctx, base); @I", Hex(ReturnAddress()),
                import != nullptr ? "imp_" + import->name : Translator::Name(target)));
        if (import == nullptr && m_translator->ReadsWordAfterCall(target))
            Jump(m_pc + 8);
    }

    uint32_t Writer::VisiblePc() const
    {
        if (!m_function->thumb)
            return m_pc + 8;
        return m_translator->ThumbAt(m_pc).alignedPc ? (m_pc + 4) & ~3u : m_pc + 4;
    }

    uint32_t Writer::ReturnAddress() const
    {
        return m_function->thumb ? (m_pc + m_translator->ThumbAt(m_pc).size) | 1 : m_pc + 4;
    }

    bool Writer::Thumb()
    {
        const auto instruction = m_translator->ThumbAt(m_pc);
        switch (instruction.kind)
        {
        case ThumbInstruction::Common: m_word = instruction.word; return Instruction();
        case ThumbInstruction::Branch: Jump(instruction.target); return true;
        case ThumbInstruction::Call: Call(instruction.target & ~1u); return true;
        case ThumbInstruction::Exchange:
            if (instruction.target)
                Line(format("x = {}; @O ctx.r[14] = {}; @P arm::Target(ctx, x)(ctx, base); @I", R(instruction.word),
                    Hex(ReturnAddress())));
            else if (instruction.word == 14)
                Return();
            else
                ReturnTo(R(instruction.word)); // "pop {r3}; bx r3" returns as often as it calls
            return true;
        case ThumbInstruction::AddPc:
            if (!instruction.target && instruction.word == 14)
            {
                Return();
                return true;
            }
            if (instruction.target)
                Line(format("x = {} + {}; @A [[clang::musttail]] return arm::Target(ctx, x)(ctx, base);", R(15),
                    R(instruction.word)));
            else
                ReturnTo(R(instruction.word));
            return true;
        default: return false;
        }
    }

    bool Writer::Branch()
    {
        if (m_image->bytes.empty())
            return true; // Known
        const uint32_t word = m_word;
        if ((word & 0x0E000000) == 0x0A000000)
        {
            const uint32_t target = m_translator->Resolve(m_pc + 8 + uint32_t(int32_t(word << 8) >> 6));
            if (Bit(word, 24))
                Call(target);
            else
                Jump(target);
            return true;
        }
        if ((word & 0x0FFFFFF0) == 0x012FFF30) // blx rX
        {
            Line(format("x = {}; @O ctx.r[14] = {}; @P arm::Target(ctx, x)(ctx, base); @I", R(word & 15),
                Hex(ReturnAddress())));
            return true;
        }
        if ((word & 0x0FFFFFF0) != 0x008FF100 && (word & 0x0FFFFFF0) != 0x079FF100) // bx rX, mov pc, rX
        {
            if ((word & 15) == 14 && m_image->systemCalls)
                ReturnTo(R(14)); // an lr hand-written code set before a jump: "add lr, pc, #128; add lr, lr, #56"
            else if ((word & 15) == 14)
                Return();
            else if (const auto cases = m_function->tables.find(m_pc); cases != m_function->tables.end())
            {
                Line(format("switch ({})", R(word & 15))); // Mono's switch: by the case's address
                Line("{");
                for (const uint32_t target : cases->second)
                {
                    Line(format("case {}:", Hex(target)));
                    Jump(target);
                }
                Line("default:");
                JumpRegister(R(word & 15));
                Line("}");
            }
            else
                JumpRegister(R(word & 15));
            return true;
        }
        const auto table = m_function->tables.find(m_pc); // add pc, pc, rX, lsl #2; ldr pc, [pc, rX, lsl #2]
        if (table == m_function->tables.end() || table->second.empty())
            return false;
        Line(format("switch ({})", R(word & 15)));
        Line("{");
        for (size_t i = 0; i < table->second.size(); i++)
        {
            Line(format("case {}:", i));
            Jump(table->second[i]);
        }
        Line("default:");
        Trap(m_pc);
        Line("}");
        return true;
    }

    // ---- The instructions

    bool Writer::Instruction()
    {
        if ((m_word & 0xFE000000) == 0xFA000000)
        {
            if (!m_image->bytes.empty())
                Call((m_pc + 8 + uint32_t(int32_t(m_word << 8) >> 6) + ((m_word >> 23) & 2)) & ~1u);
            return true;
        }
        if (m_word >> 28 == 15)
            return Unconditional();
        if (Undefined(m_word))
        {
            Trap(m_pc);
            return true;
        }
        if ((m_word & 0x0F000000) == 0x0F000000 && m_image->systemCalls) // svc: the host's kernel, every register
        {
            Line(format("@A ArmSystemCall(ctx, {}); @B", Hex(m_word & 0xFFFFFF)));
            return true;
        }
        if ((m_word & 0x0FFFFFFF) == 0x0F000000) // svc #0: cacheflush alone, which translated code has no use for
        {
            const std::string number = R(7);
            Line(format("if ({} != 0xF0002u)", number));
            Line("{");
            Trap(m_pc);
            Line("}");
            Line(format("{} = 0;", Set(0)));
            return true;
        }
        switch (Bits(m_word, 27, 25))
        {
        case 0:
            if ((m_word & 0x0FE0FFF0) == 0x0080F000) // add pc, rA, rB: a call or a switch by the case's address
            {
                if (m_image->bytes.empty())
                    return true; // Known
                const std::string target = format("{} + {}", R(Bits(m_word, 19, 16)), R(m_word & 15));
                const auto cases = m_function->tables.find(m_pc);
                if (cases == m_function->tables.end())
                {
                    JumpRegister(target);
                    return true;
                }
                Line(format("x = {};", target));
                Line("switch (x)");
                Line("{");
                for (const uint32_t to : std::set<uint32_t>(cases->second.begin(), cases->second.end()))
                {
                    Line(format("case {}:", Hex(to)));
                    Jump(to);
                }
                Line("default:");
                JumpRegister("x");
                Line("}");
                return true;
            }
            if ((m_word & 0x0FFFFFD0) == 0x012FFF10 || (m_word & 0x0FFFFFF0) == 0x01A0F000 ||
                (m_word & 0x0FFFFFF0) == 0x008FF100)
                return Branch();
            if ((m_word & 0x90) == 0x90)
            {
                if (Bits(m_word, 6, 5) != 0)
                    return ExtraLoadStore();
                return Bit(m_word, 24) ? Synchronization() : Multiply();
            }
            if ((m_word & 0x01900000) == 0x01000000)
                return Miscellaneous();
            return DataProcessing();
        case 1:
            if ((m_word & 0x0FB00000) == 0x03000000) // movw, movt
            {
                const uint32_t value = Bits(m_word, 19, 16) << 12 | (m_word & 0xFFF);
                const uint32_t rd = Bits(m_word, 15, 12);
                if (rd == 15)
                    return false;
                if (Bit(m_word, 22))
                    Line(format("{0} = ({0} & 0xFFFFu) | {1};", Set(rd), Hex(value << 16)));
                else
                    Line(format("{} = {};", Set(rd), Hex(value)));
                return true;
            }
            if ((m_word & 0x0FFFFF00) == 0x0320F000) // nop, yield...
                return true;
            return (m_word & 0x01900000) != 0x01000000 && DataProcessing();
        case 2: return LoadStore();
        case 3:
            if ((m_word & 0x0FFFFFF0) == 0x079FF100 && m_function->tables.contains(m_pc))
                return Branch();
            return Bit(m_word, 4) ? Media() : LoadStore();
        case 4: return LoadStoreMultiple();
        case 5: return Branch();
        default: return Vfp();
        }
    }

    bool Writer::DataProcessing()
    {
        const uint32_t operation = Bits(m_word, 24, 21);
        const bool flags = Bit(m_word, 20);
        const uint32_t rd = Bits(m_word, 15, 12);
        const bool test = operation >= 8 && operation <= 11;
        if (!test && rd == 15)
            return false;
        const std::string rn = operation == 13 || operation == 15 ? "" : R(Bits(m_word, 19, 16));
        const Operand operand = Shifter();
        const std::string& m = operand.value;

        std::string a, b, carry; // an addition's terms
        std::string value; // a logical operation's result
        switch (operation)
        {
        case 0:
        case 8: value = format("{} & {}", rn, m); break;
        case 1:
        case 9: value = format("{} ^ {}", rn, m); break;
        case 2:
        case 3:
        case 10:
        {
            const bool reversed = operation == 3;
            const std::string &left = reversed ? m : rn, &right = reversed ? rn : m;
            if (flags)
            {
                Subtract(left, right);
                if (!test)
                    Line(format("{} = x;", Set(rd)));
                return true;
            }
            value = format("{} - {}", left, right);
            break;
        }
        case 4:
        case 11: a = rn, b = m, carry = "0u"; break;
        case 5: a = rn, b = m, carry = "uint32_t(c)"; break;
        case 6: a = rn, b = format("~{}", m), carry = "uint32_t(c)"; break;
        case 7: a = m, b = format("~{}", rn), carry = "uint32_t(c)"; break;
        case 12: value = format("{} | {}", rn, m); break;
        case 13: value = m; break;
        case 14: value = format("{} & ~{}", rn, m); break;
        default: value = format("~{}", m); break;
        }
        if (!flags)
        {
            if (value.empty())
                value = carry == "0u" ? format("{} + {}", a, b) : format("{} + {} + {}", a, b, carry);
            Line(format("{} = {};", Set(rd), value));
            return true;
        }
        m_compared = false;
        if (value.empty())
        {
            Line(format("{{ const uint32_t a = {}, b = {}, k = {};", a, b, carry));
            Line("x = a + b + k; n = x >> 31; z = x == 0; c = arm::Carry(a, b, k); v = arm::Overflow(a, b, k); }");
        }
        else
        {
            // The result first: it may read the old carry.
            Line(format("x = {};", value));
            if (!operand.carry.empty())
                Line(format("c = {};", operand.carry));
            Line("n = x >> 31; z = x == 0;");
        }
        if (!test)
            Line(format("{} = x;", Set(rd)));
        return true;
    }

    bool Writer::Multiply()
    {
        const uint32_t operation = Bits(m_word, 23, 21);
        const uint32_t high = Bits(m_word, 19, 16), low = Bits(m_word, 15, 12);
        const bool flags = Bit(m_word, 20);
        if (high == 15 || (operation != 0 && low == 15) || (flags && (operation == 2 || operation == 3)))
            return false;
        const std::string n = R(m_word & 15), m = R(Bits(m_word, 11, 8));
        if (operation <= 1 || operation == 3) // mul, mla, mls
        {
            if (operation == 0)
                Line(format("{} = {} * {};", Set(high), n, m));
            else
                Line(format("{} = {} {} {} * {};", Set(high), R(low), operation == 1 ? "+" : "-", n, m));
            if (flags)
            {
                Line(format("n = {0} >> 31; z = {0} == 0;", R(high)));
                m_compared = false;
            }
            return true;
        }
        if (operation == 2) // umaal
            Line(format("{{ const uint64_t p = uint64_t({}) * {} + {} + {};", n, m, R(low), R(high)));
        else
        {
            const std::string type = Bit(m_word, 22) ? "int" : "uint"; // smull and smlal, or umull and umlal
            const std::string product = format("uint64_t({0}64_t({0}32_t({1})) * {0}32_t({2}))", type, n, m);
            if (Bit(m_word, 21))
                Line(format("{{ const uint64_t p = {} + (uint64_t({}) << 32 | {});", product, R(high), R(low)));
            else
                Line(format("{{ const uint64_t p = {};", product));
        }
        Line(format("{} = uint32_t(p); {} = uint32_t(p >> 32);", Set(low), Set(high)));
        if (flags)
        {
            Line("n = p >> 63; z = p == 0;");
            m_compared = false;
        }
        Line("}");
        return true;
    }

    bool Writer::Synchronization()
    {
        static constexpr const char* Types[] = { "uint32_t", "uint64_t", "uint8_t", "uint16_t" };
        const uint32_t size = Bits(m_word, 22, 21);
        const uint32_t rd = Bits(m_word, 15, 12);
        const std::string address = R(Bits(m_word, 19, 16));
        if (!Bit(m_word, 23)) // swp, swpb
        {
            if ((m_word & 0x00300000) != 0 || rd == 15 || (m_word & 15) == 15)
                return false;
            Line(format("{} = arm::Swap<{}>(base, {}, {});", Set(rd), size == 0 ? "uint32_t" : "uint8_t", address,
                R(m_word & 15)));
            return true;
        }
        if (Bit(m_word, 20))
        {
            if (rd == 15 || (size == 1 && rd >= 13))
                return false;
            Line(format("{{ const auto value = arm::LoadExclusive<{}>(ctx, base, {});", Types[size], address));
            Line(format("{} = uint32_t(value);", Set(rd)));
            if (size == 1)
                Line(format("{} = uint32_t(value >> 32);", Set(rd + 1)));
            Line("}");
            return true;
        }
        const uint32_t rt = m_word & 15;
        if (rd == 15 || rt == 15 || (size == 1 && rt >= 13))
            return false;
        const std::string value =
            size == 1 ? format("uint64_t({}) << 32 | {}", R(rt + 1), R(rt)) : format("{}({})", Types[size], R(rt));
        Line(format("{} = arm::StoreExclusive<{}>(ctx, base, {}, {});", Set(rd), Types[size], address, value));
        return true;
    }

    bool Writer::Miscellaneous()
    {
        const uint32_t rd = Bits(m_word, 15, 12);
        // The status register as user mode sees it: the flags, and the mode. Q and GE are not kept.
        if ((m_word & 0x0FFF0FFF) == 0x010F0000 && rd != 15) // mrs rd, cpsr
        {
            Line(format("{} = uint32_t(n) << 31 | uint32_t(z) << 30 | uint32_t(c) << 29 | uint32_t(v) << 28 | 0x10u;",
                Set(rd)));
            return true;
        }
        if ((m_word & 0x0FF0FFF0) == 0x0120F000) // msr cpsr_<fields>, rm: user mode writes the flags alone
        {
            if (Bit(m_word, 19))
            {
                const std::string rm = R(m_word & 15);
                Line(format("n = {0} >> 31; z = ({0} >> 30 & 1) != 0; c = ({0} >> 29 & 1) != 0; v = ({0} >> 28 & 1) "
                            "!= 0;",
                    rm));
                m_compared = false;
            }
            return true;
        }
        if ((m_word & 0x0FFF0FF0) == 0x016F0F10 && rd != 15)
        {
            Line(format("{} = arm::Clz({});", Set(rd), R(m_word & 15)));
            return true;
        }
        if ((m_word & 0x90) != 0x80)
            return false;
        // smla<x><y> and smul<x><y>: the product of two signed halves.
        const uint32_t operation = Bits(m_word, 22, 21);
        const uint32_t to = Bits(m_word, 19, 16);
        if ((operation != 0 && operation != 3) || to == 15)
            return false;
        auto half = [&](uint32_t index, int top) {
            return format("int16_t({}{})", R(index), Bit(m_word, top) ? " >> 16" : "");
        };
        const std::string product = format("uint32_t({} * {})", half(m_word & 15, 5), half(Bits(m_word, 11, 8), 6));
        Line(format("{} = {};", Set(to), operation == 0 ? product + " + " + R(rd) : product));
        return true;
    }

    bool Writer::Media()
    {
        const uint32_t rd = Bits(m_word, 15, 12), rn = Bits(m_word, 19, 16), rm = m_word & 15;
        if (rd == 15)
            return false;
        if ((m_word & 0x0F800F10) == 0x06000F10) // the parallel adds and subtracts
        {
            const uint32_t kind = Bits(m_word, 22, 20), lanes = Bits(m_word, 7, 5);
            if ((kind & 3) == 0 || lanes == 5 || lanes == 6)
                return false;
            Line(format("{} = arm::Parallel({}, {}, {}, {}, ge);", Set(rd), kind, lanes, R(rn), R(rm)));
            return true;
        }
        if ((m_word & 0x0FF00FF0) == 0x06800FB0) // sel
        {
            Line(format("{} = arm::Select({}, {}, ge);", Set(rd), R(rn), R(rm)));
            return true;
        }
        if ((m_word & 0x0F8003F0) == 0x06800070) // sxtb, sxth, uxtb, uxth, their forms on two halves, and their adds
        {
            const uint32_t kind = Bits(m_word, 22, 20);
            const uint32_t rotation = Bits(m_word, 11, 10) * 8;
            const std::string from = rotation == 0 ? R(rm) : format("std::rotr({}, {})", R(rm), rotation);
            if ((kind & 3) == 1)
                return false;
            if ((kind & 3) == 0)
            {
                const std::string value = format("arm::Bytes16({}, {})", from, (kind & 4) == 0);
                Line(format("{} = {};", Set(rd), rn == 15 ? value : format("arm::Add16({}, {})", R(rn), value)));
                return true;
            }
            const std::string type = format("{}int{}_t", (kind & 4) != 0 ? "u" : "", (kind & 1) != 0 ? 16 : 8);
            const std::string value = format("uint32_t({}({}))", type, from);
            Line(format("{} = {};", Set(rd), rn == 15 ? value : R(rn) + " + " + value));
            return true;
        }
        if ((m_word & 0x0FA00030) == 0x06A00010) // ssat, usat; nothing reads the Q flag they also set
        {
            const uint32_t to = Bits(m_word, 20, 16);
            const bool right = Bit(m_word, 6);
            const uint32_t amount = Bits(m_word, 11, 7);
            const Operand operand = ImmediateShift(R(rm), right ? 2 : 0, amount);
            const bool isUnsigned = Bit(m_word, 22);
            const int64_t high = (int64_t(1) << to) - 1, low = isUnsigned ? 0 : -high - 1;
            Line(format("{} = uint32_t(std::clamp<int64_t>(int32_t({}), {}, {}));", Set(rd), operand.value, low, high));
            return true;
        }
        if ((m_word & 0x0FFF0FF0) == 0x06FF0FB0)
        {
            Line(format("{} = uint32_t(int32_t(int16_t(__builtin_bswap16(uint16_t({})))));", Set(rd), R(rm)));
            return true;
        }
        static constexpr struct
        {
            uint32_t bits;
            const char* function;
        } Reversals[] = { { 0x06BF0F30, "__builtin_bswap32" }, { 0x06BF0FB0, "arm::Rev16" },
            { 0x06FF0F30, "arm::Rbit" } };
        for (const auto& reversal : Reversals)
            if ((m_word & 0x0FFF0FF0) == reversal.bits)
            {
                Line(format("{} = {}({});", Set(rd), reversal.function, R(rm)));
                return true;
            }
        if ((m_word & 0x0FF00030) == 0x06800010) // pkhbt, pkhtb: a half of each
        {
            const uint32_t amount = Bits(m_word, 11, 7);
            if (Bit(m_word, 6))
                Line(format("{} = ({} & 0xFFFF0000u) | (uint32_t(int32_t({}) >> {}) & 0xFFFFu);", Set(rd), R(rn), R(rm),
                    amount == 0 ? 31 : amount));
            else
                Line(format("{} = ({} & 0xFFFFu) | ({} << {} & 0xFFFF0000u);", Set(rd), R(rn), R(rm), amount));
            return true;
        }
        const uint32_t low = Bits(m_word, 11, 7), top = Bits(m_word, 20, 16);
        if ((m_word & 0x0FA00070) == 0x07A00050) // sbfx, ubfx
        {
            const uint32_t width = top + 1;
            if (low + width > 32)
                return false;
            Line(format("{} = uint32_t({}({} << {}) >> {});", Set(rd), Bit(m_word, 22) ? "uint32_t" : "int32_t", R(rm),
                32 - low - width, 32 - width));
            return true;
        }
        if ((m_word & 0x0FE00070) == 0x07C00010) // bfi, bfc
        {
            if (top < low)
                return false;
            const uint32_t mask = uint32_t(((1ull << (top - low + 1)) - 1) << low);
            const std::string kept = format("({} & {})", R(rd), Hex(~mask));
            Line(format(
                "{} = {};", Set(rd), rm == 15 ? kept : format("{} | ({} << {} & {})", kept, R(rm), low, Hex(mask))));
            return true;
        }
        return false;
    }

    bool Writer::LoadStore()
    {
        const bool load = Bit(m_word, 20), byte = Bit(m_word, 22), add = Bit(m_word, 23), before = Bit(m_word, 24);
        const bool writeBack = !before || Bit(m_word, 21);
        const uint32_t rn = Bits(m_word, 19, 16), rt = Bits(m_word, 15, 12);
        if ((writeBack && rn == 15) || (byte && rt == 15))
            return false;
        if (!Bit(m_word, 25) && rn == 15 && load && !byte && rt != 15)
        {
            const uint32_t from = add ? VisiblePc() + (m_word & 0xFFF) : VisiblePc() - (m_word & 0xFFF);
            if (m_image->Contains(from, 4) && from + 4 <= m_image->readOnlyEnd)
            {
                Line(format("{} = {};", Set(rt), Hex(m_image->Word(from))));
                return true;
            }
        }
        const std::string offset = Bit(m_word, 25)
                                       ? ImmediateShift(R(m_word & 15), Bits(m_word, 6, 5), Bits(m_word, 11, 7)).value
                                       : Hex(m_word & 0xFFF);
        const std::string moved = format("{} {} {}", R(rn), add ? "+" : "-", offset);
        Line(format("{{ const uint32_t a = {};", before ? moved : R(rn)));
        const char* type = byte ? "uint8_t" : "uint32_t";
        if (!load)
            Line(format("const uint32_t value = {};", R(rt)));
        if (writeBack)
            Line(format("{} = {};", Set(rn), before ? "a" : moved));
        if (!load)
            Line(format("arm::Store<{0}>(base, a, {0}(value)); }}", type));
        else if (rt != 15)
            Line(format("{} = arm::Load<{}>(base, a); }}", Set(rt), type));
        else
        {
            if (rn == 13 && !before) // pop {pc}
                ReturnTo("arm::Load<uint32_t>(base, a)");
            else
                JumpRegister("arm::Load<uint32_t>(base, a)");
            Line("}");
        }
        return true;
    }

    bool Writer::ExtraLoadStore()
    {
        const uint32_t kind = Bits(m_word, 6, 5); // 1: halfword, 2: signed byte or ldrd, 3: signed halfword or strd
        const bool add = Bit(m_word, 23), before = Bit(m_word, 24);
        const bool writeBack = !before || Bit(m_word, 21);
        const uint32_t rn = Bits(m_word, 19, 16), rt = Bits(m_word, 15, 12);
        const bool pair = !Bit(m_word, 20) && kind != 1;
        const bool load = Bit(m_word, 20) || kind == 2;
        if (rt == 15 || (writeBack && rn == 15) || (pair && ((rt & 1) != 0 || rt == 14)) ||
            (!Bit(m_word, 22) && Bits(m_word, 11, 8) != 0))
            return false;
        const std::string offset = Bit(m_word, 22) ? Hex(Bits(m_word, 11, 8) << 4 | (m_word & 15)) : R(m_word & 15);
        const std::string moved = format("{} {} {}", R(rn), add ? "+" : "-", offset);
        Line(format("{{ const uint32_t a = {};", before ? moved : R(rn)));
        if (!load)
            Line(pair ? format("const uint32_t value = {}, second = {};", R(rt), R(rt + 1))
                      : format("const uint32_t value = {};", R(rt)));
        if (writeBack)
            Line(format("{} = {};", Set(rn), before ? "a" : moved));
        if (pair && load)
            Line(format(
                "{} = arm::Load<uint32_t>(base, a); {} = arm::Load<uint32_t>(base, a + 4); }}", Set(rt), Set(rt + 1)));
        else if (pair)
            Line("arm::Store<uint32_t>(base, a, value); arm::Store<uint32_t>(base, a + 4, second); "
                 "}");
        else if (load)
            Line(format("{} = uint32_t(arm::Load<{}>(base, a)); }}", Set(rt),
                kind == 1   ? "uint16_t"
                : kind == 2 ? "int8_t"
                            : "int16_t"));
        else
            Line("arm::Store<uint16_t>(base, a, uint16_t(value)); }");
        return true;
    }

    bool Writer::LoadStoreMultiple()
    {
        const bool load = Bit(m_word, 20), up = Bit(m_word, 23), before = Bit(m_word, 24);
        const uint32_t rn = Bits(m_word, 19, 16), list = m_word & 0xFFFF;
        if (rn == 15 || list == 0 || Bit(m_word, 22))
            return false;
        const uint32_t size = uint32_t(std::popcount(list)) * 4;
        Line(format("{{ const uint32_t start = {0}, end = start {1} {2}, a = {3};", R(rn), up ? "+" : "-", size,
            up ? (before ? "start + 4" : "start") : (before ? "end" : "end + 4")));
        uint32_t at = 0;
        for (uint32_t i = 0; i < (load ? 15u : 16u); i++) // a stored pc is its constant
            if (Bit(list, int(i)))
            {
                if (load)
                    Line(format("{} = arm::Load<uint32_t>(base, a + {});", Set(i), at));
                else
                    Line(format("arm::Store<uint32_t>(base, a + {}, {});", at, R(i)));
                at += 4;
            }
        // A loaded base keeps the loaded value; a stored one was stored before it moved.
        if (Bit(m_word, 21) && !(load && Bit(list, int(rn))))
            Line(format("{} = end;", Set(rn)));
        if (load && Bit(list, 15) && Bit(list, 13) && rn != 13)
        {
            // Every register at once, sp with pc: a runtime restores a saved context (Mono's restore_context), back
            // to a frame still on the host's stack.
            Line(format("x = arm::Load<uint32_t>(base, a + {}); @A ArmResume(ctx, base, x); return;", at));
        }
        else if (load && Bit(list, 15))
            ReturnTo(format("arm::Load<uint32_t>(base, a + {})", at));
        Line("}");
        return true;
    }

    // ---- VFP ([ARM] A7.5 to A7.9). FPSCR's rounding mode and flush-to-zero are kept but not applied: the host's
    // defaults are the ones a process starts with.

    bool Writer::Vfp()
    {
        if ((m_word & 0x0FFF0FFF) == 0x0E1D0F70 && Bits(m_word, 15, 12) != 15) // mrc: the thread pointer
        {
            Line(format("{} = ctx.tls;", Set(Bits(m_word, 15, 12))));
            return true;
        }
        if ((m_word & 0x0FFF0FFF) == 0x0E070FBA || (m_word & 0x0FFF0FFF) == 0x0E070F9A) // ARMv6's dmb and dsb
        {
            Line("arm::Fence();");
            return true;
        }
        if ((m_word & 0x0FFF0FFF) == 0x0E070F95) // ... and isb
            return true;
        if (Iwmmxt(m_word))
        {
            Trap(m_pc);
            return true;
        }
        if ((m_word & 0x0E00) != 0x0A00 || Bits(m_word, 27, 24) == 15)
            return false;
        m_vfp = true;
        if (!Bit(m_word, 25))
            return VfpLoadStore();
        return Bit(m_word, 4) ? VfpMove() : VfpArithmetic();
    }

    bool Writer::VfpLoadStore()
    {
        const bool isDouble = Bit(m_word, 8), load = Bit(m_word, 20), up = Bit(m_word, 23);
        const uint32_t rn = Bits(m_word, 19, 16), imm = (m_word & 0xFF) * 4;
        if ((m_word & 0x0FE00000) == 0x0C400000) // vmov between two core registers and a d or two s
        {
            const uint32_t rt = Bits(m_word, 15, 12);
            const uint32_t w = isDouble ? DReg(m_word, 0, 5) * 2 : SReg(m_word, 0, 5);
            if ((m_word & 0xD0) != 0x10 || rt == 15 || rn == 15 || (!isDouble && w == 31))
                return false;
            if (load)
                Line(format("{} = f.w[{}]; {} = f.w[{}];", Set(rt), w, Set(rn), w + 1));
            else
                Line(format("f.w[{}] = {}; f.w[{}] = {};", w, R(rt), w + 1, R(rn)));
            return true;
        }
        const uint32_t w = isDouble ? DReg(m_word, 12, 22) * 2 : SReg(m_word, 12, 22);
        const bool before = Bit(m_word, 24), writeBack = Bit(m_word, 21);
        if (before && !writeBack) // vldr, vstr
        {
            const uint32_t from = up ? m_pc + 8 + imm : m_pc + 8 - imm;
            const uint32_t words = isDouble ? 2 : 1;
            if (load && rn == 15 && m_image->Contains(from, words * 4) && from + words * 4 <= m_image->readOnlyEnd)
            {
                for (uint32_t i = 0; i < words; i++)
                    Line(format("f.w[{}] = {};", w + i, Hex(m_image->Word(from + i * 4))));
                return true;
            }
            const std::string address = format("{} {} {}", R(rn), up ? "+" : "-", imm);
            if (isDouble)
                Line(load ? format("f.U({}, arm::Load<uint64_t>(base, {}));", w / 2, address)
                          : format("arm::Store<uint64_t>(base, {}, f.U({}));", address, w / 2));
            else
                Line(load ? format("f.w[{}] = arm::Load<uint32_t>(base, {});", w, address)
                          : format("arm::Store<uint32_t>(base, {}, f.w[{}]);", address, w));
            return true;
        }
        // vldm, vstm, vpush, vpop: up from the base, or down to it with the base moved first.
        const uint32_t count = m_word & (isDouble ? 0xFE : 0xFF); // an odd one for d registers: fldmx, fstmx
        if (before == up || rn == 15 || count == 0 || w + count > (isDouble ? 64u : 32u))
            return false;
        Line(format("{{ const uint32_t a = {}{};", R(rn), before ? format(" - {}", imm) : ""));
        if (writeBack)
            Line(format("{} = a{};", Set(rn), before ? "" : format(" + {}", imm)));
        for (uint32_t i = 0; i < count; i++)
            Line(load ? format("f.w[{}] = arm::Load<uint32_t>(base, a + {});", w + i, i * 4)
                      : format("arm::Store<uint32_t>(base, a + {}, f.w[{}]);", i * 4, w + i));
        Line("}");
        return true;
    }

    bool Writer::VfpMove()
    {
        const uint32_t rt = Bits(m_word, 15, 12);
        if ((m_word & 0x0FFF0FFF) == 0x0EF10A10) // vmrs
        {
            if (rt == 15)
            {
                Line("n = fp >> 31; z = fp >> 30 & 1; c = fp >> 29 & 1; v = fp >> 28 & 1;");
                m_compared = false;
            }
            else
                Line(format("{} = ctx.fpscr | fp;", Set(rt)));
            return true;
        }
        if (rt == 15)
            return false;
        if ((m_word & 0x0FFF0FFF) == 0x0EE10A10) // vmsr
        {
            Line(format("ctx.fpscr = {0} & 0x0FFFFFFFu; fp = {0} & 0xF0000000u;", R(rt)));
            return true;
        }
        const bool toCore = Bit(m_word, 20);
        if ((m_word & 0x0FE00F7F) == 0x0E000A10 || (m_word & 0x0FC00F7F) == 0x0E000B10)
        {
            // Between a core register and an s, or half a d.
            const uint32_t w = Bit(m_word, 8) ? DReg(m_word, 16, 7) * 2 + Bits(m_word, 21, 21) : SReg(m_word, 16, 7);
            Line(toCore ? format("{} = f.w[{}];", Set(rt), w) : format("f.w[{}] = {};", w, R(rt)));
            return true;
        }
        if ((m_word & 0x0F000F1F) == 0x0E000B10 && (toCore || !Bit(m_word, 23)) && (m_word & 0x00400020) != 0)
        {
            // A lane of 8 or 16 bits.
            const uint32_t d = DReg(m_word, 16, 7), low = Bits(m_word, 6, 5), high = Bits(m_word, 21, 21);
            const bool bytes = Bit(m_word, 22);
            const uint32_t lane = bytes ? high << 2 | low : high << 1 | low >> 1;
            const std::string type = LaneType(bytes ? 0 : 1, Bit(m_word, 23) || !toCore);
            Line(toCore ? format("{} = uint32_t(arm::GetLane<{}>(f.w, {}, {}));", Set(rt), type, d, lane)
                        : format("arm::SetLane(f.w, {}, {}, {}({}));", d, lane, type, R(rt)));
            return true;
        }
        if ((m_word & 0x0F900F5F) == 0x0E800B10 && (m_word & 0x00400020) != 0x00400020) // vdup from a core register
        {
            const uint32_t size = Bit(m_word, 22) ? 0 : Bit(m_word, 5) ? 1 : 2;
            for (uint32_t i = 0; i <= Bits(m_word, 21, 21); i++)
                Line(format("f.U({}, arm::Splat({}({})));", DReg(m_word, 16, 7) + i, LaneType(size, true), R(rt)));
            return true;
        }
        return false;
    }

    bool Writer::VfpArithmetic()
    {
        const bool isDouble = Bit(m_word, 8);
        const uint32_t d = isDouble ? DReg(m_word, 12, 22) : SReg(m_word, 12, 22);
        const uint32_t n = isDouble ? DReg(m_word, 16, 7) : SReg(m_word, 16, 7);
        const uint32_t m = isDouble ? DReg(m_word, 0, 5) : SReg(m_word, 0, 5);
        const char* bank = isDouble ? "D" : "S";
        const char* type = isDouble ? "double" : "float";
        auto get = [&](uint32_t index) { return format("f.{}({})", bank, index); };
        auto set = [&](const std::string& value) { Line(format("f.{}({}, {});", bank, d, value)); };
        // The sign alone changes, on a NaN too: no arithmetic on the value.
        auto sign = [&](const char* change) {
            if (isDouble)
                Line(format("f.w[{}] = f.w[{}]; f.w[{}] = f.w[{}]{};", d * 2, m * 2, d * 2 + 1, m * 2 + 1, change));
            else
                Line(format("f.w[{}] = f.w[{}]{};", d, m, change));
        };
        const bool second = Bit(m_word, 6);
        // Each product is rounded before the sum ([ARM] A8.8.337): never a fused multiply-add (-ffp-contract=off).
        const std::string product = format("{} * {}", get(n), get(m));
        switch (uint32_t(Bit(m_word, 23)) << 2 | Bits(m_word, 21, 20))
        {
        case 0: set(format("{} {} {}", get(d), second ? "-" : "+", product)); return true;
        case 1: set(second ? format("-{} - {}", get(d), product) : format("{} - {}", product, get(d))); return true;
        case 2: set(second ? format("-({})", product) : product); return true;
        case 3: set(format("{} {} {}", get(n), second ? "-" : "+", get(m))); return true;
        case 4:
            if (second)
                return false;
            set(format("{} / {}", get(n), get(m)));
            return true;
        case 7: break;
        default: return false; // the fused forms, VFPv4's
        }
        if (!second)
        {
            const uint32_t imm = Bits(m_word, 19, 16) << 4 | (m_word & 15);
            if (Bit(m_word, 7) || Bit(m_word, 5))
                return false;
            if (isDouble)
                Line(format("f.U({}, {});", d, Hex64(ExpandDouble(imm))));
            else
                Line(format("f.w[{}] = {};", d, Hex(ExpandFloat(imm))));
            return true;
        }
        const bool top = Bit(m_word, 7);
        switch (Bits(m_word, 19, 16))
        {
        case 0: sign(top ? " & 0x7FFFFFFFu" : ""); return true;
        case 1:
            if (top)
                set(format("std::sqrt({})", get(m)));
            else
                sign(" ^ 0x80000000u");
            return true;
        case 4: Line(format("fp = arm::Compare({}, {});", get(d), get(m))); return true;
        case 5: Line(format("fp = arm::Compare({}, {}(0));", get(d), type)); return true;
        case 7:
            if (!top)
                return false;
            if (isDouble)
                Line(format("f.S({}, float(f.D({})));", SReg(m_word, 12, 22), m));
            else
                Line(format("f.D({}, double(f.S({})));", DReg(m_word, 12, 22), m));
            return true;
        case 8: // from an integer, which is in an s register
            set(format("{}({}(f.w[{}]))", type, top ? "int32_t" : "uint32_t", SReg(m_word, 0, 5)));
            return true;
        case 10:
        case 11:
        case 14:
        case 15: // between a float and a fixed-point number, in place
        {
            const uint32_t size = (m_word & 15) << 1 | Bits(m_word, 5, 5);
            if (isDouble || !top || size > 32)
                return false;
            const char* integer = Bit(m_word, 16) ? "uint32_t" : "int32_t";
            const std::string scale = format("{}.0", 1ull << (32 - size));
            if (Bit(m_word, 18))
                Line(format("f.w[{0}] = arm::ToInt<{1}>(double(f.S({0})) * {2});", d, integer, scale));
            else
                set(format("float(double({}(f.w[{}])) / {})", integer, d, scale));
            return true;
        }
        case 12:
        case 13:
            if (!top)
                return false; // in FPSCR's rounding mode
            Line(format("f.w[{}] = arm::ToInt<{}>({});", SReg(m_word, 12, 22), Bit(m_word, 16) ? "int32_t" : "uint32_t",
                get(m)));
            return true;
        default: return false;
        }
    }

    // ---- NEON ([ARM] A7.4, A7.7)
    // shortcut: its arithmetic flushes denormals to zero on the guest and not here, add it if a value is seen to differ.

    bool Writer::Unconditional()
    {
        if ((m_word & 0xFFFFFFF0) == 0xF57FF050 || (m_word & 0xFFFFFFF0) == 0xF57FF040) // dmb, dsb
        {
            Line("arm::Fence();");
            return true;
        }
        if ((m_word & 0xFFFFFFF0) == 0xF57FF060 || (m_word & 0xFD30F000) == 0xF510F000) // isb; pld, pldw
            return true;
        if ((m_word & 0xFFF1FE20) == 0xF1000000) // cps: nothing in user mode
            return true;
        if (m_word == 0xF57FF01F) // clrex
        {
            Line("ctx.exclusiveAddress = 1;");
            return true;
        }
        if (Iwmmxt(m_word))
        {
            Trap(m_pc);
            return true;
        }
        m_vfp = true;
        if ((m_word & 0xFE000000) == 0xF2000000)
            return (Bit(m_word, 23) ? NeonOther() : NeonSameLength()) || NeonLanes();
        return (m_word & 0xFF100000) == 0xF4000000 && (NeonLoadStore() || NeonElements());
    }

    bool Writer::NeonSameLength()
    {
        const bool u = Bit(m_word, 24), quad = Bit(m_word, 6);
        const uint32_t size = Bits(m_word, 21, 20);
        const uint32_t d = DReg(m_word, 12, 22), n = DReg(m_word, 16, 7), m = DReg(m_word, 0, 5);
        if (quad && ((d | n | m) & 1) != 0)
            return false;
        // `body` with {d}, {n} and {m} standing for each 64-bit register, or each float.
        auto each = [&](const char* body, const char* accessor, uint32_t perRegister) {
            for (uint32_t i = 0; i < (quad ? 2 : 1) * perRegister; i++)
            {
                auto name = [&](uint32_t index) { return format("f.{}({})", accessor, index * perRegister + i); };
                Line(format("f.{}({}, {});", accessor, d * perRegister + i,
                    format(
                        fmt::runtime(body), fmt::arg("d", name(d)), fmt::arg("n", name(n)), fmt::arg("m", name(m)))));
            }
            return true;
        };
        // `body` on the lanes x of Vn and y of Vm.
        const std::string type = LaneType(size, true);
        auto lanes = [&](const char* body) {
            const std::string call =
                "arm::Lanes<" + type + ">({n}, {m}, [](auto x, auto y) {{ return " + body + "; }})";
            return each(call.c_str(), "U", 1);
        };
        switch (Bits(m_word, 11, 8) << 1 | Bits(m_word, 4, 4))
        {
        case 0x03:
        {
            static constexpr const char* Bitwise[] = { "{n} & {m}", "{n} & ~{m}", "{n} | {m}", "{n} | ~{m}",
                "{n} ^ {m}", "({n} & {d}) | ({m} & ~{d})", "({n} & {m}) | ({d} & ~{m})", "({d} & {m}) | ({n} & ~{m})" };
            return each(Bitwise[uint32_t(u) << 2 | size], "U", 1);
        }
        case 0x08: // vshl: Vm's lanes by Vn's
            return each(("arm::ShiftLanes<" + LaneType(size, u) + ">({m}, {n})").c_str(), "U", 1);
        case 0x10: return lanes(u ? "uint64_t(x) - y" : "uint64_t(x) + y");
        case 0x11: return size != 3 && u && lanes("x == y ? -1 : 0");
        case 0x12: // vmla, vmls
        {
            const std::string lanesOf = "arm::Lanes<" + type + ">(";
            const std::string body = lanesOf + "{d}, " + lanesOf +
                                     "{n}, {m}, [](auto x, auto y) {{ return uint64_t(x) * y; }}), [](auto x, auto y) "
                                     "{{ return uint64_t(x) " +
                                     (u ? "-" : "+") + " y; }})";
            return size != 3 && each(body.c_str(), "U", 1);
        }
        case 0x13: return size != 3 && !u && lanes("uint64_t(x) * y");
        case 0x17:
            return size != 3 && !u && !quad && each(("arm::PairwiseAdd<" + type + ">({n}, {m})").c_str(), "U", 1);
        case 0x1A: return !u && (size & 1) == 0 && each(size == 0 ? "{n} + {m}" : "{n} - {m}", "S", 2);
        case 0x1B:
            if (u)
                return size == 0 && each("{n} * {m}", "S", 2);
            return (size & 1) == 0 && each(size == 0 ? "{d} + {n} * {m}" : "{d} - {n} * {m}", "S", 2);
        default: return false;
        }
    }

    bool Writer::NeonImmediate()
    {
        const uint32_t d = DReg(m_word, 12, 22), mode = Bits(m_word, 11, 8);
        const bool quad = Bit(m_word, 6), invert = Bit(m_word, 5);
        const uint64_t imm = Bits(m_word, 24, 24) << 7 | Bits(m_word, 18, 16) << 4 | (m_word & 15);
        constexpr uint64_t Words = 0x0000000100000001ull, Halves = 0x0001000100010001ull;
        if (quad && (d & 1) != 0)
            return false;
        uint64_t value = 0;
        if (mode < 8)
            value = (imm << (mode >> 1) * 8) * Words;
        else if (mode < 12)
            value = (imm << (mode >> 1 & 1) * 8) * Halves;
        else if (mode < 14)
            value = (mode == 12 ? imm << 8 | 0xFF : imm << 16 | 0xFFFF) * Words;
        else if (mode == 14 && invert) // each bit a byte
            for (int i = 0; i < 8; i++)
                value |= (imm >> i & 1) != 0 ? 0xFFull << i * 8 : 0;
        else if (mode == 14)
            value = imm * 0x0101010101010101ull;
        else if (!invert)
            value = ExpandFloat(uint32_t(imm)) * Words;
        else
            return false;
        if (invert && mode < 14)
            value = ~value;
        const bool combine = mode < 12 && (mode & 1) != 0; // vorr, vbic
        for (uint32_t i = 0; i <= uint32_t(quad); i++)
            Line(format("f.U({}, {}{});", d + i, combine ? format("f.U({}) {} ", d + i, invert ? "&" : "|") : "",
                Hex64(value)));
        return true;
    }

    bool Writer::NeonOther()
    {
        const bool u = Bit(m_word, 24), quad = Bit(m_word, 6);
        const uint32_t d = DReg(m_word, 12, 22), m = DReg(m_word, 0, 5);
        if (Bit(m_word, 4))
        {
            if (Bits(m_word, 21, 19) == 0 && !Bit(m_word, 7))
                return NeonImmediate();
            // vmovl: vshll by 0.
            const uint32_t imm = Bits(m_word, 21, 16);
            if (Bits(m_word, 11, 6) != 0x28 || (imm != 8 && imm != 16 && imm != 32) || (d & 1) != 0)
                return false;
            const uint32_t size = imm >> 4; // 0, 1, 2
            Line(format("{{ uint64_t low, high; arm::WidenLanes<{}, {}>(f.U({}), low, high);", LaneType(size + 1, u),
                LaneType(size, u), m));
            Line(format("f.U({}, low); f.U({}, high); }}", d, d + 1));
            return true;
        }
        if (Bits(m_word, 21, 20) != 3)
        {
            // Two registers and a scalar: vmla.f32 and vmul.f32 only, where bit 24 says quad.
            const uint32_t operation = Bits(m_word, 11, 8), n = DReg(m_word, 16, 7);
            if (!quad || Bits(m_word, 21, 20) != 2 || (operation != 1 && operation != 9) || (u && ((d | n) & 1) != 0))
                return false;
            Line(format("{{ const float scalar = f.S({});", (m_word & 15) * 2 + Bits(m_word, 5, 5)));
            for (uint32_t i = 0; i < (u ? 4u : 2u); i++)
                Line(format("f.S({}, {}f.S({}) * scalar);", d * 2 + i,
                    operation == 1 ? format("f.S({}) + ", d * 2 + i) : "", n * 2 + i));
            Line("}");
            return true;
        }
        if (!u || (quad && (d & 1) != 0))
            return false; // vext
        if (Bits(m_word, 11, 7) == 0x18) // vdup from a lane
        {
            const uint32_t imm = Bits(m_word, 19, 16);
            if ((imm & 7) == 0)
                return false;
            const uint32_t size = uint32_t(std::countr_zero(imm)), lane = imm >> (size + 1);
            Line(format("{{ const uint64_t value = arm::Splat({}(f.U({}) >> {}));", LaneType(size, true), m,
                lane * (8u << size)));
            for (uint32_t i = 0; i <= uint32_t(quad); i++)
                Line(format("f.U({}, value);", d + i));
            Line("}");
            return true;
        }
        if (Bit(m_word, 11))
            return false; // vtbl
        const uint32_t group = Bits(m_word, 17, 16), size = Bits(m_word, 19, 18), operation = Bits(m_word, 10, 7);
        if (group == 2 && operation == 4 && !quad && size != 3 && (m & 1) == 0) // vmovn
        {
            Line(format("f.U({}, arm::NarrowLanes<{}, {}>(f.U({}), f.U({})));", d, LaneType(size, true),
                LaneType(size + 1, true), m, m + 1));
            return true;
        }
        if (quad && (m & 1) != 0)
            return false;
        const uint32_t count = quad ? 4 : 2;
        const uint32_t kind = operation & 7;
        if (group == 0 && operation == 11 && size == 0) // vmvn
            for (uint32_t i = 0; i < count / 2; i++)
                Line(format("f.U({}, ~f.U({}));", d + i, m + i));
        else if (group == 1 && Bit(m_word, 10) && size == 2 && kind >= 6) // vabs.f32, vneg.f32
            for (uint32_t i = 0; i < count; i++)
                Line(format(
                    "f.w[{}] = f.w[{}] {};", d * 2 + i, m * 2 + i, kind == 6 ? "& 0x7FFFFFFFu" : "^ 0x80000000u"));
        else if (group == 1 && !Bit(m_word, 10) && size != 3 && (kind == 2 || kind == 7)) // vceq #0, vneg
            for (uint32_t i = 0; i < count / 2; i++)
                Line(format("f.U({}, arm::Lanes<{}>(f.U({}), 0, [](auto x, auto) {{ return {}; }}));", d + i,
                    LaneType(size, true), m + i, kind == 2 ? "x == 0 ? -1 : 0" : "0 - uint64_t(x)"));
        else if (group == 3 && size == 2 && operation >= 12) // vcvt between f32 and a 32-bit integer
        {
            const char* type = Bit(m_word, 7) ? "uint32_t" : "int32_t";
            for (uint32_t i = 0; i < count; i++)
                Line(Bit(m_word, 8) ? format("f.w[{}] = arm::ToInt<{}>(f.S({}));", d * 2 + i, type, m * 2 + i)
                                    : format("f.S({}, float({}(f.w[{}])));", d * 2 + i, type, m * 2 + i));
        }
        else
            return false;
        return true;
    }

    bool Writer::NeonLoadStore()
    {
        const bool load = Bit(m_word, 21);
        const uint32_t d = DReg(m_word, 12, 22), type = Bits(m_word, 11, 8);
        const uint32_t rn = Bits(m_word, 19, 16), rm = m_word & 15;
        const bool pairs = type == 8 || type == 3; // vld2, vst2: the elements of two registers alternate
        const uint32_t registers = type == 7                 ? 1
                                   : type == 10 || type == 8 ? 2
                                   : type == 6               ? 3
                                   : type == 2 || type == 3  ? 4
                                                             : 0;
        if (Bit(m_word, 23) || registers == 0 || (pairs && Bits(m_word, 7, 6) != 2) || rn == 15 || d + registers > 32)
            return false;
        Line(format("{{ const uint32_t a = {};", R(rn)));
        if (rm != 15)
            Line(format("{} = a + {};", Set(rn), rm == 13 ? std::to_string(registers * 8) : R(rm)));
        for (uint32_t i = 0; i < registers * 2; i++)
        {
            const uint32_t w = d * 2 + (pairs ? i / 2 + (i & 1) * registers : i);
            Line(load ? format("f.w[{}] = arm::Load<uint32_t>(base, a + {});", w, i * 4)
                      : format("arm::Store<uint32_t>(base, a + {}, f.w[{}]);", i * 4, w));
        }
        Line("}");
        return true;
    }

    // ---- The function

    std::string Writer::Write()
    {
        std::string body;
        const std::vector<uint32_t>& reached = m_function->reached;
        for (size_t i = 0; i < reached.size(); i++)
        {
            m_pc = reached[i];
            m_word = m_function->thumb ? 0 : m_image->Word(m_pc);
            if (m_function->labels.contains(m_pc))
            {
                body += format("loc_{:X}:;\n", m_pc);
                m_compared = false;
            }
            const uint32_t condition = m_function->thumb ? m_translator->ThumbAt(m_pc).condition : m_word >> 28;
            const bool compared = m_compared;
            const std::string test = condition < Always ? Condition(condition) : "";
            m_out.clear();
            if (!(m_function->thumb ? Thumb() : Instruction()))
            {
                m_translator->m_problems.push_back({ m_pc, m_word, "unknown instruction" });
                m_out.clear();
                Trap(m_pc);
            }
            if (condition < Always)
            {
                // Flags set on one path only: n, z, c and v are right on both, ca and cb are not.
                m_compared = compared && m_out.find("z = ") == std::string::npos;
                m_out = format("    if ({})\n    {{\n{}    }}\n", test, m_out);
            }

            const Translator::Flow flow = m_translator->FlowOf(m_pc, m_function->begin);
            const uint32_t next = m_pc + m_translator->Step(m_pc, m_function->begin);
            if (!flow.next)
            {
                if (flow.call && flow.past == 0)
                    Trap(next);
            }
            // Data after a call through a register, at the function's end or not: a runtime's stub, whose callee
            // reads its argument there through lr, then goes on to where the stub's caller returns. Translated, the
            // callee comes back here: the stub returns too.
            else if (flow.call && flow.targets.empty() &&
                     (next >= m_function->end || i + 1 == reached.size() || reached[i + 1] != next) &&
                     m_translator->DataAfterCall(next, m_function->begin))
            {
                m_translator->m_noReturnCalls++;
                Return();
            }
            else if (next >= m_function->end && !(flow.call && m_image->functions.contains(next)))
                Jump(next);
            else if (i + 1 == reached.size() || reached[i + 1] != next)
            {
                m_translator->m_noReturnCalls++;
                Trap(next); // after a direct call: a callee that was thought never to return
            }
            body += m_out;
        }

        // Around a call: the arguments, r4-r11 and the stack pointer go out, the results come back. r4-r11, sp and
        // d8-d15 are the callee's to preserve (IHI 0042, 5.1), so they stay in this function's locals; the context
        // still holds r4-r11 at each call and return, where a garbage collector reads a stopped thread's registers.
        // A jump hands everything on, the flags too: code a branch reaches is a function of its own when something
        // else calls it. A callee leaves its own sp in the context: a function that calls keeps its sp
        // in a local even when it never names it (a part of a function cut in two).
        if (body.find("@O ") != std::string::npos)
            m_used.set(13);
        std::string out, in, results, all = "ctx.flags = arm::PackFlags(n, z, c, v); ", reload;
        for (uint32_t i = 0; i < 15; i++)
        {
            if (!m_used[i])
                continue;
            const std::string save = format("ctx.r[{0}] = r{0}; ", i), restore = format("r{0} = ctx.r[{0}]; ", i);
            if (i < 14) // r12 too: a runtime's trampoline reads the register its caller jumped through
                out += save;
            // A console's hand-written code (Racing's movie decoder) keeps its state in r4-r12 across its calls: there
            // every register comes back, as on the hardware.
            if (i < 4 || (m_image->systemCalls && i < 13))
                in += restore;
            if (i < 12 || (m_image->systemCalls && i == 12))
                results += save;
            all += save;
            reload += restore;
        }
        // The VFP registers go out and come back at every call too: a library built for softfp still hands floats
        // over in s0-s3 between its own functions, and gets them back in s0.
        if (m_vfp)
        {
            out += "ctx.vfp = f; ", in += "f = ctx.vfp; ", results += "ctx.vfp = f; ";
            all += "ctx.vfp = f; ", reload += "f = ctx.vfp; ";
        }
        if (m_function->thumb && m_used[14])
            ReplaceAll(body, "ctx.r[14] = ", "ctx.r[14] = r14 = ");
        if (m_image->systemCalls)
            in = "if (!arm::PopReturn(ctx)) return; " + in;
        ReplaceAll(body, "@P ", m_image->systemCalls ? "arm::PushReturn(ctx); " : "");
        ReplaceAll(body, "@O ", out);
        ReplaceAll(body, "@I", in);
        ReplaceAll(body, "@R ", results);
        ReplaceAll(body, "@A ", all);
        ReplaceAll(body, "@B", reload);

        const std::string name = Translator::Name(m_function->begin);
        std::string text;
        if (auto it = m_image->functions.find(m_function->begin); it != m_image->functions.end() && !it->second.empty())
            text += format("// {}\n", it->second);
        text += format("ARM_FUNC_IMPL(__imp__{})\n{{\n", name);
        text += "    [[maybe_unused]] bool n = ctx.flags >> 3 & 1, z = ctx.flags >> 2 & 1, c = ctx.flags >> 1 & 1, "
                "v = ctx.flags & 1;\n"
                "    [[maybe_unused]] uint32_t x = 0, ca = 0, cb = 0, fp = 0;\n"
                // shortcut: GE is not handed on to another function; sel follows its uadd8 in the same code
                "    [[maybe_unused]] uint32_t ge = 0;\n"
                "    [[maybe_unused]] const uint32_t entry = ctx.r[14];\n";
        for (uint32_t i = 0; i < 15; i++)
            if (m_used[i])
                text += format("    uint32_t r{0} = ctx.r[{0}];\n", i);
        if (m_vfp)
            text += "    ArmVfp f = ctx.vfp;\n";
        text += body + "}\n";
        // A function a runtime resumes into (ArmResume) keeps the place to come back to.
        if (const uint32_t end = m_translator->ResumableEnd(m_function->begin); end != 0)
            return text + format("ARM_WEAK_FUNC({0}) {{ ArmResumable(ctx, base, __imp__{0}, {1}, {2}); }}\n\n", name,
                              Hex(m_function->begin), Hex(end));
        return text + format("ARM_WEAK_FUNC({0}) {{ __imp__{0}(ctx, base); }}\n\n", name);
    }
}
