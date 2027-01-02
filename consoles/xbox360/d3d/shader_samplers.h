#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

namespace d3d
{
    // The texture fetch constants (one bit each) a Xenos shader's microcode fetches from, whatever its constant table says
    // (Alchemy's shaders have none). `code`: the microcode in host order, from its first dword to the end of the
    // container. ~0u when an instruction clause lies outside it: every slot then counts as used.
    //
    // Two 48-bit control flow clauses fill three dwords, before the instructions (three dwords each) they run. A clause
    // that runs instructions: address in bits 0-11, count in 12-14, two bits an instruction from bit 16 (the low one: a
    // fetch), opcode in 44-47. A fetch instruction: opcode in bits 0-4 (0: a vertex fetch), fetch constant in 20-24.
    inline uint32_t FetchedSamplers(std::span<const uint32_t> code)
    {
        constexpr uint32_t RunsInstructions = 0x607E; // exec, exec end and their conditional forms: 1-6, 13, 14
        const size_t triples = code.size() / 3;
        size_t flowEnd = triples; // the first clause's instructions end the control flow
        uint32_t samplers = 0;
        for (size_t at = 0; at < flowEnd; at++)
        {
            const uint32_t* words = &code[at * 3];
            const uint64_t clauses[2] = { words[0] | uint64_t(words[1] & 0xFFFF) << 32,
                words[1] >> 16 | uint64_t(words[2]) << 16 };
            for (const uint64_t clause : clauses)
            {
                const uint32_t address = clause & 0xFFF, count = (clause >> 12) & 7;
                if (((RunsInstructions >> (clause >> 44)) & 1) == 0 || address == 0)
                    continue;
                if (address + count > triples)
                    return ~0u;
                flowEnd = std::min<size_t>(flowEnd, address);
                for (uint32_t i = 0; i < count; i++)
                {
                    const uint32_t fetch = code[(address + i) * 3];
                    if (((clause >> (16 + i * 2)) & 1) != 0 && (fetch & 0x1F) != 0)
                        samplers |= 1u << ((fetch >> 20) & 0x1F);
                }
            }
        }
        return samplers;
    }
}
