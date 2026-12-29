// Checks which texture fetch constants a pixel shader's microcode is found to read (d3d/shader_samplers.h), on
// hand-made microcode. usage: ArkeyanShaderSamplersTest
#include "d3d/shader_samplers.h"
#include <cstdio>
#include <vector>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    constexpr uint64_t Exec = 1, ExecEnd = 2, CondExecPredCleanEnd = 14, Alloc = 12, CondJump = 11;

    // A clause that runs `count` instructions from `address`; bit i of `fetches`: instruction i is a fetch.
    uint64_t Clause(uint64_t opcode, uint32_t address, uint32_t count, uint32_t fetches)
    {
        uint64_t clause = opcode << 44 | address | count << 12;
        for (uint32_t i = 0; i < count; i++)
            clause |= uint64_t((fetches >> i) & 1) << (16 + i * 2);
        return clause;
    }

    void AddClauses(std::vector<uint32_t>& code, uint64_t first, uint64_t second)
    {
        code.push_back(uint32_t(first));
        code.push_back(uint32_t(first >> 32) | uint32_t(second << 16));
        code.push_back(uint32_t(second >> 16));
    }

    // An instruction with this opcode in its low 5 bits and this fetch constant.
    void AddInstruction(std::vector<uint32_t>& code, uint32_t opcode, uint32_t constant)
    {
        code.insert(code.end(), { opcode | constant << 20, 0xFFFFFFFF, 0xFFFFFFFF });
    }
}

int main()
{
    // Two texture fetches (constants 3 and 0), then arithmetic whose bits look like a fetch of constant 9.
    std::vector<uint32_t> code;
    AddClauses(code, Clause(Alloc, 0, 0, 0), Clause(ExecEnd, 1, 3, 0b011));
    AddInstruction(code, 1, 3);
    AddInstruction(code, 1, 0);
    AddInstruction(code, 1, 9);
    CHECK(d3d::FetchedSamplers(code) == 0b1001);

    // Conditional clauses count whether they run or not; a jump's target is not one; a vertex fetch reads no texture; the
    // gradient and weight fetches (opcodes 18, 19) do; words after the last clause are not control flow.
    code.clear();
    AddClauses(code, Clause(Exec, 2, 2, 0b11), uint64_t(CondJump) << 44 | 1);
    AddClauses(code, Clause(CondExecPredCleanEnd, 4, 2, 0b11), 0);
    AddInstruction(code, 0, 7);
    AddInstruction(code, 1, 15);
    AddInstruction(code, 18, 4);
    AddInstruction(code, 19, 5);
    AddClauses(code, Clause(Exec, 2, 1, 1), Clause(Exec, 200, 1, 1));
    CHECK(d3d::FetchedSamplers(code) == (1u << 15 | 1u << 4 | 1u << 5));

    // A clause outside the microcode: every slot. No microcode: none.
    code.clear();
    AddClauses(code, Clause(ExecEnd, 1, 2, 0b11), 0);
    AddInstruction(code, 1, 3);
    CHECK(d3d::FetchedSamplers(code) == ~0u);
    CHECK(d3d::FetchedSamplers({}) == 0);

    if (g_failures == 0)
        printf("shader samplers test: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
