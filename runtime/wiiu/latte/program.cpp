#include "wiiu/latte/program.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>

namespace latte
{
    namespace
    {
        uint32_t Bits(uint32_t word, uint32_t first, uint32_t count) { return word >> first & ((1u << count) - 1); }
        bool Bit(uint32_t word, uint32_t bit) { return word >> bit & 1; }

        struct Reader
        {
            const uint8_t* bytes;
            uint32_t size;
            bool Has(uint64_t offset, uint32_t count) const { return offset + count <= size; }
            uint32_t Word(uint32_t offset) const
            {
                uint32_t word;
                memcpy(&word, bytes + offset, 4);
                return word;
            }
        };

        AluSource Source(uint32_t select, uint32_t relative, uint32_t channel, uint32_t negate)
        {
            AluSource source;
            source.select = select;
            source.relative = relative != 0;
            source.channel = channel;
            source.negate = negate != 0;
            return source;
        }

        // An ALU clause: `count` 64-bit slots, each an instruction or two of the literals that follow a group.
        bool DecodeAlu(const Reader& in, uint32_t offset, uint32_t count, ControlFlow& clause, std::string& error)
        {
            const uint32_t end = offset + count * 8;
            if (!in.Has(offset, count * 8))
            {
                error = "ALU clause outside the program";
                return false;
            }
            while (offset < end)
            {
                AluGroup group;
                uint32_t taken = 0, literals = 0;
                for (bool last = false; !last;)
                {
                    if (offset >= end || group.size() == 5)
                    {
                        error = "ALU group without an end";
                        return false;
                    }
                    const uint32_t w0 = in.Word(offset), w1 = in.Word(offset + 4);
                    offset += 8;
                    AluInstruction alu;
                    alu.source[0] = Source(Bits(w0, 0, 9), Bits(w0, 9, 1), Bits(w0, 10, 2), Bits(w0, 12, 1));
                    alu.source[1] = Source(Bits(w0, 13, 9), Bits(w0, 22, 1), Bits(w0, 23, 2), Bits(w0, 25, 1));
                    alu.indexMode = Bits(w0, 26, 3);
                    alu.predicateSelect = Bits(w0, 29, 2);
                    last = Bit(w0, 31);
                    alu.destination = Bits(w1, 21, 7);
                    alu.destinationRelative = Bit(w1, 28);
                    alu.destinationChannel = Bits(w1, 29, 2);
                    alu.clamp = Bit(w1, 31);
                    if (Bits(w1, 15, 3) != 0)
                    {
                        alu.op = Op::Op3Base + Bits(w1, 13, 5);
                        alu.sourceCount = 3;
                        alu.source[2] = Source(Bits(w1, 0, 9), Bits(w1, 9, 1), Bits(w1, 10, 2), Bits(w1, 12, 1));
                        alu.write = true;
                    }
                    else
                    {
                        alu.op = Bits(w1, 7, 11);
                        alu.sourceCount = 2;
                        alu.source[0].absolute = Bit(w1, 0);
                        alu.source[1].absolute = Bit(w1, 1);
                        alu.updateExecuteMask = Bit(w1, 2);
                        alu.updatePredicate = Bit(w1, 3);
                        alu.write = Bit(w1, 4);
                        alu.outputModifier = Bits(w1, 5, 2);
                    }
                    // ALU_INST_PREFER_VECTOR: an instruction goes to its channel's vector unit unless it is taken.
                    alu.slot = ScalarOnly(alu.op) || (taken >> alu.destinationChannel & 1) ? 4 : alu.destinationChannel;
                    if (taken >> alu.slot & 1)
                    {
                        error = "two instructions of an ALU group in one unit";
                        return false;
                    }
                    taken |= 1u << alu.slot;
                    for (uint32_t i = 0; i < alu.sourceCount; i++)
                        if (alu.source[i].select == Sel::Literal)
                            literals = std::max(literals, alu.source[i].channel + 1);
                    group.push_back(alu);
                }
                literals = (literals + 1) & ~1u;
                if (offset + literals * 4 > end)
                {
                    error = "ALU literals outside the clause";
                    return false;
                }
                for (AluInstruction& alu : group)
                    for (AluSource& source : alu.source)
                        if (source.select == Sel::Literal)
                            source.literal = in.Word(offset + source.channel * 4);
                offset += literals * 4;
                clause.groups.push_back(std::move(group));
            }
            return true;
        }

        TexInstruction DecodeTex(const Reader& in, uint32_t offset)
        {
            const uint32_t w0 = in.Word(offset), w1 = in.Word(offset + 4), w2 = in.Word(offset + 8);
            auto fixed = [](uint32_t value, uint32_t bits, float unit) {
                return float(int32_t(value << (32 - bits)) >> (32 - bits)) * unit;
            };
            TexInstruction tex;
            tex.op = Bits(w0, 0, 5);
            tex.wholeQuad = Bit(w0, 7);
            tex.resource = Bits(w0, 8, 8);
            tex.source = Bits(w0, 16, 7);
            tex.sourceRelative = Bit(w0, 23);
            tex.destination = Bits(w1, 0, 7);
            tex.destinationRelative = Bit(w1, 7);
            tex.lodBias = fixed(Bits(w1, 21, 7), 7, 1.0f / 16.0f);
            for (uint32_t i = 0; i < 4; i++)
            {
                tex.destinationSelect[i] = Bits(w1, 9 + 3 * i, 3);
                tex.normalized[i] = Bit(w1, 28 + i);
                tex.sourceSelect[i] = Bits(w2, 20 + 3 * i, 3);
            }
            for (uint32_t i = 0; i < 3; i++)
                tex.offset[i] = fixed(Bits(w2, 5 * i, 5), 5, 0.5f);
            tex.sampler = Bits(w2, 15, 5);
            return tex;
        }
    }

    bool ScalarOnly(uint32_t op)
    {
        return (op >= Op::ExpIeee && op <= Op::Cos) || (op >= Op::MulloInt && op <= Op::FltToUint) ||
               (op >= Op::MulLit && op <= Op::MulLitD2);
    }

    Program Decode(const uint8_t* microcode, uint32_t size)
    {
        Program program;
        const Reader in{ microcode, size };
        for (uint32_t index = 0;; index++)
        {
            if (!in.Has(uint64_t(index) * 8, 8))
            {
                program.error = "control flow without an end";
                return program;
            }
            const uint32_t w0 = in.Word(index * 8), w1 = in.Word(index * 8 + 4);
            ControlFlow flow;
            flow.wholeQuad = Bit(w1, 30);
            flow.barrier = Bit(w1, 31);
            bool end = false;
            if (Bits(w1, 28, 2) >= 2) // CF_INST's top bits: an ALU clause
            {
                flow.op = Cf::AluBase + Bits(w1, 26, 4);
                flow.kcache[0] = { Bits(w0, 22, 4), Bits(w0, 30, 2), Bits(w1, 2, 8) };
                flow.kcache[1] = { Bits(w0, 26, 4), Bits(w1, 0, 2), Bits(w1, 10, 8) };
                if (!DecodeAlu(in, Bits(w0, 0, 22) * 8, Bits(w1, 18, 7) + 1, flow, program.error))
                    return program;
            }
            else
            {
                flow.op = Bits(w1, 23, 7);
                end = Bit(w1, 21);
                flow.validPixel = Bit(w1, 22);
                if (flow.op == Cf::Export || flow.op == Cf::ExportDone)
                {
                    flow.exportBase = Bits(w0, 0, 13);
                    flow.exportType = Bits(w0, 13, 2);
                    flow.exportRegister = Bits(w0, 15, 7);
                    flow.exportRelative = Bit(w0, 22);
                    flow.exportCount = Bits(w1, 17, 4) + 1;
                    for (uint32_t i = 0; i < 4; i++)
                        flow.exportSelect[i] = Bits(w1, 3 * i, 3);
                }
                else
                {
                    flow.address = w0;
                    flow.popCount = Bits(w1, 0, 3);
                    flow.constant = Bits(w1, 3, 5);
                    flow.condition = Bits(w1, 8, 2);
                    if (flow.op == Cf::Tex)
                    {
                        const uint32_t count = (Bits(w1, 10, 3) | Bits(w1, 19, 1) << 3) + 1;
                        if (!in.Has(uint64_t(w0) * 8, count * 16))
                        {
                            program.error = "texture clause outside the program";
                            return program;
                        }
                        for (uint32_t i = 0; i < count; i++)
                            flow.fetches.push_back(DecodeTex(in, w0 * 8 + i * 16));
                    }
                }
            }
            program.flow.push_back(std::move(flow));
            if (end)
                return program;
        }
    }

    std::string AluName(uint32_t op)
    {
        static const char* const op2[] = { "ADD", "MUL", "MUL_IEEE", "MAX", "MIN", "MAX_DX10", "MIN_DX10", nullptr,
            "SETE", "SETGT", "SETGE", "SETNE", "SETE_DX10", "SETGT_DX10", "SETGE_DX10", "SETNE_DX10", "FRACT", "TRUNC",
            "CEIL", "RNDNE", "FLOOR", "MOVA", "MOVA_FLOOR", nullptr, "MOVA_INT", "MOV", "NOP", nullptr, nullptr,
            nullptr, "PRED_SETGT_UINT", "PRED_SETGE_UINT", "PRED_SETE", "PRED_SETGT", "PRED_SETGE", "PRED_SETNE",
            "PRED_SET_INV", "PRED_SET_POP", "PRED_SET_CLR", "PRED_SET_RESTORE", "PRED_SETE_PUSH", "PRED_SETGT_PUSH",
            "PRED_SETGE_PUSH", "PRED_SETNE_PUSH", "KILLE", "KILLGT", "KILLGE", "KILLNE", "AND_INT", "OR_INT", "XOR_INT",
            "NOT_INT", "ADD_INT", "SUB_INT", "MAX_INT", "MIN_INT", "MAX_UINT", "MIN_UINT", "SETE_INT", "SETGT_INT",
            "SETGE_INT", "SETNE_INT", "SETGT_UINT", "SETGE_UINT", "KILLGT_UINT", "KILLGE_UINT", "PRED_SETE_INT",
            "PRED_SETGT_INT", "PRED_SETGE_INT", "PRED_SETNE_INT", "KILLE_INT", "KILLGT_INT", "KILLGE_INT", "KILLNE_INT",
            "PRED_SETE_PUSH_INT", "PRED_SETGT_PUSH_INT", "PRED_SETGE_PUSH_INT", "PRED_SETNE_PUSH_INT",
            "PRED_SETLT_PUSH_INT", "PRED_SETLE_PUSH_INT", "DOT4", "DOT4_IEEE", "CUBE", "MAX4", nullptr, nullptr,
            nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, "MOVA_GPR_INT",
            "EXP_IEEE", "LOG_CLAMPED", "LOG_IEEE", "RECIP_CLAMPED", "RECIP_FF", "RECIP_IEEE", "RECIPSQRT_CLAMPED",
            "RECIPSQRT_FF", "RECIPSQRT_IEEE", "SQRT_IEEE", "FLT_TO_INT", "INT_TO_FLT", "UINT_TO_FLT", "SIN", "COS",
            "ASHR_INT", "LSHR_INT", "LSHL_INT", "MULLO_INT", "MULHI_INT", "MULLO_UINT", "MULHI_UINT", "RECIP_INT",
            "RECIP_UINT", "FLT_TO_UINT" };
        static const char* const op3[] = { "MUL_LIT", "MUL_LIT_M2", "MUL_LIT_M4", "MUL_LIT_D2", "MULADD", "MULADD_M2",
            "MULADD_M4", "MULADD_D2", "MULADD_IEEE", "MULADD_IEEE_M2", "MULADD_IEEE_M4", "MULADD_IEEE_D2", "CNDE",
            "CNDGT", "CNDGE", nullptr, "CNDE_INT", "CNDGT_INT", "CNDGE_INT" };
        const char* name = nullptr;
        if (op < std::size(op2))
            name = op2[op];
        else if (op >= Op::MulLit && op - Op::MulLit < std::size(op3))
            name = op3[op - Op::MulLit];
        return name != nullptr ? name : "ALU_" + std::to_string(op);
    }

    std::string TexName(uint32_t op)
    {
        static const char* const names[] = { "LD", "GET_TEXTURE_INFO", "GET_SAMPLE_COUNT", "GET_LOD", "GET_GRADIENTS_H",
            "GET_GRADIENTS_V", nullptr, nullptr, "SET_GRADIENTS_H", "SET_GRADIENTS_V", "PASS", "SET_CUBEMAP_INDEX",
            "FETCH4" };
        static const char* const lods[] = { "", "_L", "_LB", "_LZ" };
        if (op >= Tex::Sample)
            return std::string(op & Tex::Compare ? "SAMPLE_C" : "SAMPLE") + (op & Tex::Gradients ? "_G" : "") +
                   lods[op & 3];
        if (op >= Tex::Load && names[op - Tex::Load] != nullptr)
            return names[op - Tex::Load];
        return "TEX_" + std::to_string(op);
    }

    std::string FlowName(uint32_t op)
    {
        static const char* const names[] = { "NOP", "TEX", "VTX", "VTX_TC", "LOOP_START", "LOOP_END", "LOOP_START_DX10",
            "LOOP_START_NO_AL", "LOOP_CONTINUE", "LOOP_BREAK", "JUMP", "PUSH", "PUSH_ELSE", "ELSE", "POP", "POP_JUMP",
            "POP_PUSH", "POP_PUSH_ELSE", "CALL", "CALL_FS", "RETURN", "EMIT_VERTEX", "EMIT_CUT_VERTEX", "CUT_VERTEX",
            "KILL" };
        static const char* const alu[] = { "ALU", "ALU_PUSH_BEFORE", "ALU_POP_AFTER", "ALU_POP2_AFTER", nullptr,
            "ALU_CONTINUE", "ALU_BREAK", "ALU_ELSE_AFTER" };
        if (op < std::size(names))
            return names[op];
        if (op == Cf::Export)
            return "EXPORT";
        if (op == Cf::ExportDone)
            return "EXPORT_DONE";
        if (op >= Cf::Alu && op - Cf::Alu < std::size(alu) && alu[op - Cf::Alu] != nullptr)
            return alu[op - Cf::Alu];
        return "CF_" + std::to_string(op);
    }

    std::string Disassemble(const Program& program)
    {
        static const char channels[] = "xyzw";
        static const char selects[] = "xyzw01?_";
        static const char units[] = "xyzwt";
        std::string out;
        auto operand = [&](const AluSource& source) {
            char text[48];
            const char channel = channels[source.channel];
            const char* index = source.relative ? "+a" : "";
            if (source.select < Sel::KcacheBank0)
                snprintf(text, sizeof(text), "R%u%s.%c", source.select, index, channel);
            else if (source.select < 192)
                snprintf(text, sizeof(text), "KC%u[%u%s].%c", (source.select - 128) / 32, (source.select - 128) % 32,
                    index, channel);
            else if (source.select >= Sel::ConstantFile)
                snprintf(text, sizeof(text), "C%u%s.%c", source.select - 256, index, channel);
            else if (source.select == Sel::Literal)
                snprintf(text, sizeof(text), "(0x%08X %.6g)", source.literal, std::bit_cast<float>(source.literal));
            else if (source.select == Sel::PreviousVector)
                snprintf(text, sizeof(text), "PV.%c", channel);
            else
            {
                const char* name = source.select == Sel::Zero             ? "0.0"
                                   : source.select == Sel::One            ? "1.0"
                                   : source.select == Sel::OneInt         ? "1"
                                   : source.select == Sel::MinusOneInt    ? "-1"
                                   : source.select == Sel::Half           ? "0.5"
                                   : source.select == Sel::PreviousScalar ? "PS"
                                                                          : nullptr;
                if (name != nullptr)
                    snprintf(text, sizeof(text), "%s", name);
                else
                    snprintf(text, sizeof(text), "SRC%u.%c", source.select, channel);
            }
            std::string result = text;
            if (source.absolute)
                result = "|" + result + "|";
            return source.negate ? "-" + result : result;
        };
        char line[160];
        uint32_t index = 0, group = 0;
        for (const ControlFlow& flow : program.flow)
        {
            snprintf(line, sizeof(line), "%02u %s", index++, FlowName(flow.op).c_str());
            out += line;
            if (flow.op == Cf::Export || flow.op == Cf::ExportDone)
            {
                static const char* const types[] = { "PIX", "POS", "PARAM", "?" };
                snprintf(line, sizeof(line), " %s%u R%u.%c%c%c%c x%u%s", types[flow.exportType], flow.exportBase,
                    flow.exportRegister, selects[flow.exportSelect[0]], selects[flow.exportSelect[1]],
                    selects[flow.exportSelect[2]], selects[flow.exportSelect[3]], flow.exportCount,
                    flow.exportRelative ? " relative" : "");
                out += line;
            }
            else if (!IsAluClause(flow.op) && flow.op != Cf::Tex)
            {
                snprintf(line, sizeof(line), " addr %u pop %u cond %u const %u", flow.address, flow.popCount,
                    flow.condition, flow.constant);
                out += line;
            }
            for (const ControlFlow::Kcache& kcache : flow.kcache)
                if (kcache.mode != 0)
                {
                    snprintf(line, sizeof(line), " kcache(bank %u, mode %u, at %u)", kcache.bank, kcache.mode,
                        kcache.address * 16);
                    out += line;
                }
            if (flow.wholeQuad)
                out += " WQM";
            if (flow.validPixel)
                out += " VPM";
            out += '\n';
            for (const AluGroup& instructions : flow.groups)
            {
                bool first = true;
                for (const AluInstruction& alu : instructions)
                {
                    out += first ? "  " + std::to_string(group) + "\t" : "\t";
                    first = false;
                    out += std::string(1, units[alu.slot]) + ": " + AluName(alu.op);
                    static const char* const modifiers[] = { "", "*2", "*4", "/2" };
                    out += modifiers[alu.outputModifier];
                    if (alu.clamp)
                        out += "_sat";
                    out += alu.write
                               ? " R" + std::to_string(alu.destination) + (alu.destinationRelative ? "+a" : "") + "."
                               : std::string(" __.");
                    out += channels[alu.destinationChannel];
                    for (uint32_t i = 0; i < alu.sourceCount; i++)
                        out += ", " + operand(alu.source[i]);
                    if (alu.updateExecuteMask)
                        out += " EXEC";
                    if (alu.updatePredicate)
                        out += " PRED";
                    if (alu.predicateSelect != 0)
                        out += " P" + std::to_string(alu.predicateSelect);
                    if (alu.indexMode != 0)
                        out += " index" + std::to_string(alu.indexMode);
                    out += '\n';
                }
                group++;
            }
            for (const TexInstruction& tex : flow.fetches)
            {
                out += "\t" + TexName(tex.op) + " R" + std::to_string(tex.destination) + ".";
                for (uint32_t select : tex.destinationSelect)
                    out += selects[select];
                out += ", R" + std::to_string(tex.source) + ".";
                for (uint32_t select : tex.sourceSelect)
                    out += selects[select];
                out += ", t" + std::to_string(tex.resource) + ", s" + std::to_string(tex.sampler);
                if (tex.lodBias != 0.0f || tex.offset[0] != 0.0f || tex.offset[1] != 0.0f || tex.offset[2] != 0.0f)
                {
                    snprintf(line, sizeof(line), " bias %g offset %g,%g,%g", tex.lodBias, tex.offset[0], tex.offset[1],
                        tex.offset[2]);
                    out += line;
                }
                out += tex.normalized[0] && tex.normalized[1] ? "" : " unnormalized";
                out += tex.sourceRelative || tex.destinationRelative ? " relative\n" : "\n";
            }
        }
        if (!program.error.empty())
            out += "error: " + program.error + "\n";
        return out;
    }
}
