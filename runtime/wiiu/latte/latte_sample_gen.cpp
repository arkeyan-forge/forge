// Writes the translation of a few invented shaders, assembled here by hand, for latte_test.cpp to run on the CPU.
// ./ArkeyanLatteSampleGen <latte_samples.inc>
#include "wiiu/latte/translate.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>

using namespace latte;

namespace
{
    enum : uint32_t
    {
        X,
        Y,
        Z,
        W
    };

    struct Src
    {
        uint32_t select = Sel::Zero, channel = X;
        bool negate = false, absolute = false, relative = false;
        float literal = 0.0f; // of select Sel::Literal: put in the slot `channel` names
    };
    Src R(uint32_t number, uint32_t channel) { return { number, channel }; }
    Src C(uint32_t number, uint32_t channel) { return { Sel::ConstantFile + number, channel }; }
    Src Pv(uint32_t channel) { return { Sel::PreviousVector, channel }; }
    const Src Ps = { Sel::PreviousScalar, X };
    const Src One = { Sel::One, X }, Zero = { Sel::Zero, X }, Half = { Sel::Half, X };
    Src Literal(float value, uint32_t slot = X) { return { Sel::Literal, slot, false, false, false, value }; }
    Src Negative(Src source)
    {
        source.negate = true;
        return source;
    }
    Src Absolute(Src source)
    {
        source.absolute = true;
        return source;
    }
    Src Indexed(Src source)
    {
        source.relative = true;
        return source;
    }

    struct Alu
    {
        uint32_t op, destination, channel;
        Src a = {}, b = {}, c = {};
        uint32_t modifier = 0;
        bool clamp = false, write = true, destinationRelative = false;
    };

    // Field layouts: AMD, "R700-Family Instruction Set Architecture", chapter 10.
    struct Assembler
    {
        std::vector<uint32_t> flow, clauses;
        std::vector<size_t> addresses; // the flow's words that count from the first clause

        void Words(uint32_t w0, uint32_t w1) { flow.insert(flow.end(), { w0, w1 }); }

        void Clause(uint32_t op, std::initializer_list<std::vector<Alu>> groups)
        {
            const size_t start = clauses.size();
            for (const std::vector<Alu>& group : groups)
            {
                float literals[4] = {};
                uint32_t literalCount = 0;
                for (const Alu& alu : group)
                {
                    const uint32_t last = &alu == &group.back() ? 1 : 0, predicate = IsPredicateSet(alu.op) ? 1 : 0;
                    for (const Src& source : { alu.a, alu.b, alu.c })
                        if (source.select == Sel::Literal)
                        {
                            literals[source.channel] = source.literal;
                            literalCount = std::max(literalCount, source.channel / 2 * 2 + 2);
                        }
                    auto source = [](const Src& from) {
                        return from.select | uint32_t(from.relative) << 9 | from.channel << 10 |
                               uint32_t(from.negate) << 12;
                    };
                    clauses.push_back(source(alu.a) | source(alu.b) << 13 | last << 31);
                    const uint32_t to = alu.destination << 21 | uint32_t(alu.destinationRelative) << 28 |
                                        alu.channel << 29 | uint32_t(alu.clamp) << 31;
                    if (alu.op >= Op::Op3Base)
                        clauses.push_back(source(alu.c) | (alu.op - Op::Op3Base) << 13 | to);
                    else
                        clauses.push_back(uint32_t(alu.a.absolute) | uint32_t(alu.b.absolute) << 1 | predicate << 2 |
                                          predicate << 3 | uint32_t(alu.write && predicate == 0) << 4 |
                                          alu.modifier << 5 | alu.op << 7 | to);
                }
                for (uint32_t i = 0; i < literalCount; i++)
                {
                    uint32_t word;
                    memcpy(&word, &literals[i], 4);
                    clauses.push_back(word);
                }
            }
            addresses.push_back(flow.size());
            Words(uint32_t(start / 2),
                uint32_t((clauses.size() - start) / 2 - 1) << 18 | (op - Cf::AluBase) << 26 | 1u << 31);
        }

        // The offset, in half texels, makes it a 2D texture's: 0 for the face.
        void Fetch(uint32_t op, uint32_t unit, uint32_t from, uint32_t to, int32_t x = 0, int32_t y = 0)
        {
            while (clauses.size() % 4 != 0)
                clauses.push_back(0);
            addresses.push_back(flow.size());
            Words(uint32_t(clauses.size() / 2), uint32_t(Cf::Tex) << 23 | 1u << 31);
            clauses.insert(
                clauses.end(), { op | unit << 8 | from << 16, to | 1u << 12 | 2u << 15 | 3u << 18 | 0xFu << 28,
                                   unit << 15 | 1u << 23 | (x != 0 || y != 0 ? 4u : 2u) << 26 | 3u << 29 |
                                       (uint32_t(x) & 31) | (uint32_t(y) & 31) << 5,
                                   0u });
        }

        void Flow(uint32_t op, uint32_t pop = 0) { Words(0, pop | op << 23 | 1u << 31); }
        void Export(uint32_t type, uint32_t base, uint32_t from, uint32_t count = 1)
        {
            Words(base | type << 13 | from << 15,
                1u << 3 | 2u << 6 | 3u << 9 | (count - 1) << 17 | uint32_t(Cf::Export) << 23);
        }

        std::vector<uint8_t> Finish()
        {
            flow.back() |= 1u << 21; // the end of the program
            while (flow.size() % 4 != 0)
                flow.push_back(0);
            for (const size_t at : addresses)
                flow[at] += uint32_t(flow.size() / 2);
            flow.insert(flow.end(), clauses.begin(), clauses.end());
            std::vector<uint8_t> bytes(flow.size() * 4);
            memcpy(bytes.data(), flow.data(), bytes.size());
            return bytes;
        }
    };

    std::vector<uint32_t> PixelRegisters(uint32_t semantic)
    {
        std::vector<uint32_t> registers(PixelRegisterCount);
        registers[0] = 16;
        registers[4] = 1;
        registers[5] = semantic;
        return registers;
    }

    bool Write(
        std::ofstream& out, const char* name, Stage stage, Assembler& assembler, const std::vector<uint32_t>& registers)
    {
        const std::vector<uint8_t> bytes = assembler.Finish();
        const Program program = Decode(bytes.data(), uint32_t(bytes.size()));
        const Translation translation = Translate(stage, program, registers);
        if (!translation.error.empty())
        {
            fprintf(stderr, "%s: %s\n%s", name, translation.error.c_str(), Disassemble(program).c_str());
            return false;
        }
        out << "namespace " << name << "\n{\n" << translation.text << "}\n";
        return true;
    }
}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 1;
    std::ofstream out(argv[1], std::ios::binary);
    bool ok = true;

    {
        // The operands of a group are read before its results are written; the next one reads them as PV and PS.
        Assembler a;
        a.Clause(
            Cf::Alu, { { { Op::Mov, 0, X, R(0, Y) }, { Op::Mov, 0, Y, R(0, X) },
                           { Op::Mov, 0, Z, Negative(Absolute(R(0, Z))) }, { Op::RecipIeee, 0, W, Literal(4.0f, Y) } },
                         { { Op::Add, 1, X, Pv(X), Pv(Y), {}, 1 }, { Op::Muladd, 1, Y, Pv(Z), Literal(3.0f), Ps },
                             { Op::Add, 1, Z, R(0, X), Literal(-8.0f, Z), {}, 0, true },
                             { Op::Mul, 1, W, R(0, W), One, {}, 3 } } });
        a.Export(0, 0, 1);
        ok &= Write(out, "groups", Stage::Pixel, a, PixelRegisters(0x85));
    }
    {
        // if (x > 0) { if (y > 0) 1 else 2 } else 3, then a loop that adds |y| until it reaches 10, and a kill below
        // -100.
        Assembler a;
        a.Clause(Cf::AluPushBefore, { { { Op::PredSetgt, 0, X, R(0, X), Zero } } });
        a.Clause(Cf::AluPushBefore, { { { Op::PredSetgt, 0, X, R(0, Y), Zero } } });
        a.Clause(Cf::AluElseAfter, { { { Op::Mov, 1, X, One } } });
        a.Clause(Cf::AluPopAfter, { { { Op::Mov, 1, X, Literal(2.0f) } } });
        a.Flow(Cf::Else, 1);
        a.Clause(Cf::AluPopAfter, { { { Op::Mov, 1, X, Literal(3.0f) } } });
        a.Flow(Cf::LoopStartDx10);
        a.Clause(Cf::AluBreak, { { { Op::PredSetgt, 0, X, Literal(10.0f), R(1, Y) } } });
        a.Clause(Cf::Alu, { { { Op::Add, 1, Y, R(1, Y), Absolute(R(0, Y)) }, { Op::Add, 1, Z, R(1, Z), One } } });
        a.Flow(Cf::LoopEnd);
        a.Clause(Cf::Alu, { { { Op::Killgt, 0, X, Literal(-100.0f), R(0, X), {}, 0, false, false } } });
        a.Export(0, 0, 1);
        ok &= Write(out, "branches", Stage::Pixel, a, PixelRegisters(0x90));
    }
    {
        // Integers kept in float registers, and an indexed destination.
        Assembler a;
        a.Clause(Cf::Alu,
            { { { Op::SetgtDx10, 1, X, R(0, X), R(0, Y) }, { Op::FltToInt, 1, Y, R(0, Z) } },
                { { Op::AndInt, 2, X, R(1, X), One }, { Op::CndeInt, 2, Y, R(1, X), Literal(5.0f), Literal(6.0f, Y) },
                    { Op::IntToFlt, 2, Z, R(1, Y) } },
                { { Op::MovaInt, 0, X, R(1, Y), {}, {}, 0, false, false } },
                { { Op::Mov, 4, W, Literal(9.0f), {}, {}, 0, false, true, true } }, { { Op::Mov, 2, W, R(6, W) } } });
        a.Export(0, 0, 2);
        ok &= Write(out, "integers", Stage::Pixel, a, PixelRegisters(0x80));
    }
    {
        // The usual cube map fetch: CUBE, the coordinates over the major axis, the level in w.
        Assembler a;
        a.Clause(Cf::Alu,
            { { { Op::Cube, 1, X, R(0, Z), R(0, Y) }, { Op::Cube, 1, Y, R(0, Z), R(0, X) },
                  { Op::Cube, 1, Z, R(0, X), R(0, Z) }, { Op::Cube, 1, W, R(0, Y), R(0, Z) } },
                { { Op::RecipIeee, 2, X, Absolute(Pv(Z)) } },
                { { Op::Muladd, 3, X, R(1, Y), Ps, Literal(1.5f) }, { Op::Muladd, 3, Y, R(1, X), Ps, Literal(1.5f) },
                    { Op::Mov, 3, Z, R(1, W) }, { Op::Mov, 3, W, R(0, W) } } });
        a.Fetch(Tex::Sample | uint32_t(Tex::LodGiven), 4, 3, 5);
        a.Export(0, 0, 5);
        ok &= Write(out, "cube", Stage::Pixel, a, PixelRegisters(0x81));
    }
    {
        // An edge filter's neighbours: the texel one to the left and two down, then the four around the one above.
        Assembler a;
        a.Fetch(Tex::Sample | uint32_t(Tex::LodZero), 3, 0, 1, -2, 4);
        a.Fetch(Tex::Fetch4, 3, 0, 2, 0, -2);
        a.Clause(Cf::Alu, { { { Op::Add, 1, X, R(1, X), R(2, X) }, { Op::Mov, 1, Z, R(2, Y) } } });
        a.Export(0, 0, 1);
        ok &= Write(out, "offsets", Stage::Pixel, a, PixelRegisters(0x82));
    }
    {
        // Inputs by semantic (3 in R1, 0 in R2), a constant indexed by an integer one, parameters by semantic.
        Assembler a;
        a.Flow(Cf::CallFs);
        a.Clause(Cf::Alu, { { { Op::MovaInt, 0, X, R(1, X), {}, {}, 0, false, false } },
                              { { Op::Mov, 3, X, Indexed(C(5, X)) }, { Op::Mov, 3, Y, C(5, Y) },
                                  { Op::Mov, 3, Z, Half }, { Op::Mov, 3, W, R(2, W) } } });
        a.Export(1, 60, 2);
        a.Export(2, 0, 2, 2);
        std::vector<uint32_t> registers(VertexRegisterCount, 0xFF);
        registers[0] = 8;
        registers[4] = 0xFFFF8591; // R2 is COLOR1, R3 is TEXCOORD5
        registers[16] = 2;
        registers[17] = 3;
        registers[18] = 0;
        ok &= Write(out, "vertex", Stage::Vertex, a, registers);
    }
    return ok && out.flush() ? 0 : 1;
}
