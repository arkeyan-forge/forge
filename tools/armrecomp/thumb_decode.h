#pragma once
#include <cstdint>

namespace armrecomp
{
    // ARM DDI 0406C, A6 and A8: the ARMv6K subset, before Thumb-2, with Thumb-2's long bl and blx.
    struct ThumbInstruction
    {
        enum Kind
        {
            Invalid,
            Common,
            Branch,
            Call,
            Exchange,
            AddPc
        } kind = Invalid;
        uint32_t word = 0, target = 0, size = 2, condition = 14;
        bool alignedPc = false;
    };

    inline ThumbInstruction DecodeThumb(uint16_t h, uint16_t second, uint32_t pc)
    {
        ThumbInstruction out;
        const uint32_t d = h & 7, n = h >> 3 & 7, m = h >> 6 & 7;
        auto common = [&](uint32_t word) {
            out.kind = ThumbInstruction::Common;
            out.word = word;
        };
        auto dp = [&](uint32_t op, uint32_t rn, uint32_t rd, uint32_t operand, bool immediate = false,
                      bool flags = true) {
            if (op == 13 || op == 15)
                rn = 0;
            common(0xE0000000 | uint32_t(immediate) << 25 | op << 21 | uint32_t(flags) << 20 | rn << 16 | rd << 12 |
                   operand);
        };
        if (h < 0x1800)
            dp(13, 0, d, n | (h >> 11) << 5 | (h >> 6 & 31) << 7);
        else if (h < 0x2000)
            dp(h >> 9 & 1 ? 2 : 4, n, d, m, (h & 0x400) != 0);
        else if (h < 0x4000)
        {
            const uint32_t rd = h >> 8 & 7, op = h >> 11 & 3;
            dp(op == 0 ? 13 : op == 1 ? 10 : op == 2 ? 4 : 2, rd, rd, h & 255, true);
        }
        else if ((h & 0xFC00) == 0x4000)
        {
            const uint32_t op = h >> 6 & 15;
            static constexpr uint32_t ops[] = { 0, 1, 13, 13, 13, 5, 6, 13, 8, 3, 10, 11, 12, 0, 14, 15 };
            if (op == 13)
                common(0xE0100090 | d << 16 | n << 8 | d);
            else if (op == 2 || op == 3 || op == 4 || op == 7)
                dp(13, 0, d, d | 0x10 | n << 8 | (op == 7 ? 3 : op - 2) << 5);
            else if (op == 9)
                dp(3, n, d, 0, true);
            else
                dp(ops[op], d, d, n);
        }
        else if ((h & 0xFC00) == 0x4400)
        {
            const uint32_t rd = d | (h >> 4 & 8), rm = h >> 3 & 15, op = h >> 8 & 3;
            if (op == 3)
            {
                if ((h & 7) == 0 && rm != 15)
                {
                    out.kind = ThumbInstruction::Exchange;
                    out.word = rm;
                    out.target = h >> 7 & 1;
                }
            }
            else if (rd == 15 && op != 1)
            {
                out.kind = ThumbInstruction::AddPc;
                out.word = rm;
                out.target = op == 0;
            }
            else
                dp(op == 0 ? 4 : op == 1 ? 10 : 13, rd, rd, rm, false, op == 1);
        }
        else if ((h & 0xF800) == 0x4800)
        {
            common(0xE59F0000 | (h >> 8 & 7) << 12 | (h & 255) * 4);
            out.alignedPc = true;
        }
        else if ((h & 0xF000) == 0x5000)
        {
            const uint32_t op = h >> 9 & 7;
            if (op == 0 || op == 2 || op == 4 || op == 6)
                common(0xE7800000 | (op & 4 ? 1u << 20 : 0) | (op & 2 ? 1u << 22 : 0) | n << 16 | d << 12 | m);
            else
                common(0xE1800090 | (op == 1 ? 0 : 1u << 20) |
                       (op == 3      ? 2u
                           : op == 7 ? 3u
                                     : 1u)
                           << 5 |
                       n << 16 | d << 12 | m);
        }
        else if ((h & 0xE000) == 0x6000)
            common(0xE5800000 | (h & 0x800 ? 1u << 20 : 0) | (h & 0x1000 ? 1u << 22 : 0) | n << 16 | d << 12 |
                   (h >> 6 & 31) * (h & 0x1000 ? 1 : 4));
        else if ((h & 0xF000) == 0x8000)
        {
            const uint32_t imm = (h >> 6 & 31) * 2;
            common(0xE1C000B0 | (h & 0x800 ? 1u << 20 : 0) | n << 16 | d << 12 | (imm & 0xF0) << 4 | (imm & 15));
        }
        else if ((h & 0xF000) == 0x9000)
            common(0xE58D0000 | (h & 0x800 ? 1u << 20 : 0) | (h >> 8 & 7) << 12 | (h & 255) * 4);
        else if ((h & 0xF000) == 0xA000)
        {
            dp(4, h & 0x800 ? 13 : 15, h >> 8 & 7, 0xF00 | (h & 255), true, false);
            out.alignedPc = true;
        }
        else if ((h & 0xFF00) == 0xB000)
            dp(h & 0x80 ? 2 : 4, 13, 13, 0xF00 | (h & 127), true, false);
        else if ((h & 0xF600) == 0xB400)
        {
            const uint32_t list = (h & 255) | (h & 256 ? (h & 0x800 ? 0x8000 : 0x4000) : 0);
            if (list)
                common((h & 0x800 ? 0xE8BD0000 : 0xE92D0000) | list);
        }
        else if ((h & 0xFF00) == 0xB200)
        {
            static constexpr uint32_t ops[] = { 0xE6BF0070, 0xE6AF0070, 0xE6FF0070, 0xE6EF0070 };
            common(ops[h >> 6 & 3] | d << 12 | n);
        }
        else if ((h & 0xFF00) == 0xBA00 && (h >> 6 & 3) != 2)
        {
            static constexpr uint32_t ops[] = { 0xE6BF0F30, 0xE6BF0FB0, 0, 0xE6FF0FB0 };
            common(ops[h >> 6 & 3] | d << 12 | n);
        }
        else if ((h & 0xFF00) == 0xBE00)
            common(0xE1200070);
        else if ((h & 0xFFE8) == 0xB660)
            common(0xF10C0000 | (h & 7) << 6 | (h & 0x10) << 14);
        else if ((h & 0xF000) == 0xC000 && (h & 255))
            common(0xE8A00000 | (h & 0x800 ? 1u << 20 : 0) | (h >> 8 & 7) << 16 | (h & 255));
        else if ((h & 0xF000) == 0xD000)
        {
            const uint32_t cond = h >> 8 & 15;
            if (cond == 15)
                common(0xEF000000 | (h & 255));
            else if (cond == 14)
                common(0xE7F000F0);
            else
            {
                out.kind = ThumbInstruction::Branch;
                out.condition = cond;
                out.target = pc + 4 + uint32_t(int32_t(int8_t(h)) * 2);
            }
        }
        else if ((h & 0xF800) == 0xE000)
        {
            out.kind = ThumbInstruction::Branch;
            out.target = pc + 4 + uint32_t(int32_t(int16_t(h << 5)) >> 4);
        }
        else if ((h & 0xF800) == 0xF000 && ((second & 0xD000) == 0xD000 || (second & 0xD001) == 0xC000)) // bl, blx
        {
            out.kind = ThumbInstruction::Call;
            out.size = 4;
            const bool thumb = (second & 0x1000) != 0;
            // Bits 13 and 11 of the second half, both set within 4 MB, carry a longer call's distance (ARMv7).
            const uint32_t sign = h >> 10 & 1, high = (second >> 13 & 1) == sign, low = (second >> 11 & 1) == sign;
            out.target = (thumb ? pc + 4 : (pc + 4) & ~3u) + (0u - sign) * 0x1000000 + high * 0x800000 +
                         low * 0x400000 + (h & 0x3FFu) * 0x1000 + (second & 0x7FFu) * 2;
            if (thumb)
                out.target |= 1;
        }
        return out;
    }
}
