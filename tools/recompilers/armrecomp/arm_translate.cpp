#include "arm_translate.h"
#include "arm_writer.h"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <fmt/format.h>

namespace armrecomp
{
    namespace
    {
        // The immediate of a data-processing instruction ([ARM] A5.2.4).
        uint32_t Immediate(uint32_t word) { return std::rotr(word & 0xFF, int(word >> 7 & 30)); }
    }

    std::string Translator::Name(uint32_t address) { return fmt::format("sub_{:08X}", address & ~1u); }

    bool Translator::NeverReturns(uint32_t target) const
    {
        static constexpr std::string_view Names[] = { "__stack_chk_fail", "abort", "exit", "_exit", "longjmp",
            "pthread_exit", "__cxa_pure_virtual", "mono_raise_exception" };
        if (m_noReturn.contains(target))
            return true;
        auto named = [](const std::string& name) {
            return std::find(std::begin(Names), std::end(Names), name) != std::end(Names);
        };
        if (const Import* import = m_image.FindImport(target))
            return named(import->name);
        const auto own = m_image.functions.find(target);
        const auto other = m_image.linked.find(target);
        return (own != m_image.functions.end() && named(own->second)) ||
               (other != m_image.linked.end() && named(other->second));
    }

    bool Translator::ReadsWordAfterCall(uint32_t target) const
    {
        return !m_thumb.contains(target & ~1u) && m_image.Contains(target, 4) &&
               (m_image.Word(target) & 0xFFFF0FFF) == 0xE49E0004; // ldr rX, [lr], #4
    }

    bool Translator::IsFunction(uint32_t address) const
    {
        return m_functions.contains(address & ~1u) || m_image.linked.contains(address);
    }

    // An import stub is "add ip, pc, #a; add ip, ip, #b; ldr pc, [ip, #c]!": the slot it loads is already filled in.
    uint32_t Translator::Resolve(uint32_t target) const
    {
        if (!m_image.plt.Holds(target) || !m_image.plt.Holds(target + 8))
            return target;
        const uint32_t a = m_image.Word(target), b = m_image.Word(target + 4), c = m_image.Word(target + 8);
        if ((a & 0xFFFFF000) != 0xE28FC000 || (b & 0xFFFFF000) != 0xE28CC000 || (c & 0xFFFFF000) != 0xE5BCF000)
            return target;
        return m_image.Word(target + 8 + Immediate(a) + Immediate(b) + (c & 0xFFF));
    }

    // "add<cond> pc, pc, rX, lsl #2": a switch, over the instructions that start 8 bytes further. GCC compares rX with
    // the last case just before; without that compare, the run of plain branches found there is the table.
    // "ldr<cond> pc, [pc, rX, lsl #2]" (the ARM compiler) loads the case's address from the words there instead.
    std::vector<uint32_t> Translator::TableTargets(uint32_t pc, uint32_t begin) const
    {
        const uint32_t jump = m_image.Word(pc), index = jump & 15;
        const bool loaded = (jump & 0x0FFFFFF0) == 0x079FF100;
        uint32_t count = 0;
        // The compare, up to 16 instructions before, as long as nothing between writes the index.
        for (uint32_t at = pc; at > begin && pc - at < 64 && count == 0;)
        {
            at -= 4;
            const uint32_t word = m_image.Word(at);
            if ((word & 0x0FF0F000) == 0x03500000 && (word >> 16 & 15) == index)
                count = Immediate(word) + (jump >> 28 == 3 ? 0 : 1); // lo: below the compared value; ls: up to it
            else if ((word & 0x0E000000) == 0x08000000) // ldm, stm: the index loaded, or the base it moves
            {
                if ((word >> 20 & 1 && word >> index & 1) || (word >> 21 & 1 && (word >> 16 & 15) == index))
                    break;
            }
            else if ((word & 0x0C000000) == 0x0C000000 && (word & 0x0F000000) != 0x0F000000 &&
                     (word & 0x0F100010) != 0x0E100010 && (word & 0x0FF00000) != 0x0C500000)
                continue; // a coprocessor's (VFP) instruction that writes no core register: bits 12-15 are its own
            else if ((word & 0x0E000000) == 0x0A000000 ||
                     ((word >> 12 & 15) == index && (word & 0x0D900000) != 0x01100000))
                break; // a branch, a write to the index (or a store from it, to be safe)
        }
        if (count == 0 && !loaded)
            while (m_image.IsCode(pc + 8 + count * 4) && m_image.Word(pc + 8 + count * 4) >> 24 == 0xEA)
                count++;
        std::vector<uint32_t> targets;
        for (uint32_t i = 0; i < count && m_image.Contains(pc + 8 + i * 4, 4); i++)
        {
            const uint32_t target = loaded ? m_image.Word(pc + 8 + i * 4) : pc + 8 + i * 4;
            if (!m_image.IsCode(target))
                return {};
            targets.push_back(target);
        }
        return targets;
    }

    // "add pc, rA, rB": one register made from pc ("sub rA, pc, #n"), the other loaded from the words there
    // ("ldr rB, [rA, rI, lsl #2]"), each a case's distance from them (hand-written ARM, a video decoder's). The table
    // ends at the first word that is not such a distance, or at the jump.
    std::vector<uint32_t> Translator::AddedTableTargets(uint32_t pc, uint32_t begin) const
    {
        const uint32_t jump = m_image.Word(pc), a = jump >> 16 & 15, b = jump & 15;
        uint32_t table = 0, loaded = 16;
        for (uint32_t at = pc; at > begin && pc - at < 64 && (table == 0 || loaded == 16);)
        {
            at -= 4;
            const uint32_t word = m_image.Word(at), rd = word >> 12 & 15;
            if (table == 0 && (rd == a || rd == b) &&
                ((word & 0x0FFF0000) == 0x024F0000 || (word & 0x0FFF0000) == 0x028F0000))
            {
                table = (word & 0x0FFF0000) == 0x024F0000 ? at + 8 - Immediate(word) : at + 8 + Immediate(word);
                if (loaded != 16 && loaded == rd)
                    return {};
            }
            else if (loaded == 16 && (rd == a || rd == b) &&
                     ((word & 0x0FF00FF0) == 0x07900100 || (word & 0x0FF00FF0) == 0x07900000))
                loaded = rd; // ldr rB, [rA, rI, lsl #2], or [rA, rI] with rI a multiple of 4 already
        }
        if (table == 0 || loaded == 16)
            return {};
        std::vector<uint32_t> targets;
        for (uint32_t i = 0; i < 64 && table + i * 4 != pc && m_image.Contains(table + i * 4, 4); i++)
        {
            const uint32_t target = table + m_image.Word(table + i * 4);
            if ((target & 3) != 0 || !m_image.IsCode(target) || target == table + i * 4)
                break;
            targets.push_back(target);
        }
        return targets;
    }

    uint32_t Translator::LinkedJump(uint32_t pc) const
    {
        if (!m_image.Contains(pc, 4))
            return 0;
        const uint32_t condition = m_image.Word(pc) & 0xF0000000;
        // lr may be set up to 16 instructions earlier, with arithmetic, loads and stores between that leave lr and pc
        // alone (the ARM compiler's static constructors: add lr, pc, #4; add r0, r0, r4; mov pc, r0; its printf
        // loads the function to call after setting lr, its scanf pushes registers and makes its frame between).
        for (uint32_t at = pc - 4; at + 64 >= pc && m_image.Contains(at, 4); at -= 4)
        {
            const uint32_t before = m_image.Word(at);
            if (before == (condition | 0x01A0E00F)) // mov lr, pc
                return at + 8 == pc + 4 ? pc + 4 : 0;
            if ((before & 0xFFFFF000) == (condition | 0x028FE000)) // add lr, pc, #n: past words the callee may read
            {
                const uint32_t returns = at + 8 + std::rotr(before & 0xFF, int(before >> 8 & 15) * 2);
                return returns > pc && m_image.Contains(returns, 4) ? returns : 0;
            }
            if ((before & 0xFF0000F0) == 0xE0000090) // mul, mla, umull...: their results in bits 19-16 and 15-12
            {
                if ((before >> 16 & 15) >= 14 || (before >> 12 & 15) >= 14)
                    return 0;
                continue;
            }
            const bool arithmetic = (before & 0xFC000000) == 0xE0000000;
            const bool single = (before & 0xFC000000) == 0xE4000000 && (before >> 16 & 15) < 14; // ldr, str
            if ((before & 0xFE000000) == 0xE8000000) // ldm, stm: neither lr nor pc loaded, nor lr moved as the base
            {
                if (((before >> 20 & 1) != 0 && (before & 0xC000) != 0) || (before >> 16 & 15) >= 14)
                    return 0;
                continue;
            }
            if (!(arithmetic || single) || (before >> 12 & 15) >= 14)
                return 0;
        }
        return 0;
    }

    ThumbInstruction Translator::ThumbAt(uint32_t pc) const
    {
        if (!m_image.Contains(pc, 2))
            return {};
        auto half = [&](uint32_t at) {
            return uint16_t(m_image.bytes[at - m_image.base] | uint16_t(m_image.bytes[at - m_image.base + 1]) << 8);
        };
        return DecodeThumb(half(pc), m_image.Contains(pc + 2, 2) && m_image.IsCode(pc + 2) ? half(pc + 2) : 0, pc);
    }

    uint32_t Translator::Step(uint32_t pc, uint32_t begin) const
    {
        return m_thumb.contains(begin) ? ThumbAt(pc).size : 4;
    }

    Translator::Flow Translator::FlowOf(uint32_t pc, uint32_t begin) const
    {
        Flow flow;
        if (m_thumb.contains(begin))
        {
            const auto instruction = ThumbAt(pc);
            switch (instruction.kind)
            {
            case ThumbInstruction::Branch:
                flow.targets.push_back(instruction.target | 1);
                flow.next = instruction.condition != 14;
                break;
            case ThumbInstruction::Call:
                flow.call = true;
                flow.targets.push_back(instruction.target);
                flow.next = !NeverReturns(instruction.target & ~1u);
                break;
            case ThumbInstruction::Exchange:
                flow.call = instruction.target != 0;
                flow.next = flow.call;
                flow.leaves = !flow.call;
                break;
            case ThumbInstruction::AddPc:
                flow.next = false;
                flow.leaves = true;
                break;
            case ThumbInstruction::Invalid: flow.next = false; break;
            default:
                if ((instruction.word & 0xFFFF8000) == 0xE8BD8000)
                {
                    flow.next = false;
                    flow.leaves = true;
                }
                else if (Writer::Undefined(instruction.word))
                    flow.next = false;
                break;
            }
            return flow;
        }
        const uint32_t word = m_image.Word(pc);
        const uint32_t condition = word >> 28;
        if ((word & 0xFE000000) == 0xFA000000)
        {
            flow.call = true;
            flow.targets.push_back((pc + 8 + uint32_t(int32_t(word << 8) >> 6) + ((word >> 23) & 2)) | 1);
            flow.next = !NeverReturns(flow.targets[0] & ~1u);
            return flow;
        }
        if (condition == 15)
            return flow;
        const bool conditional = condition != 14;
        if ((word & 0x0E000000) == 0x0A000000) // b, bl
        {
            flow.call = (word & 1u << 24) != 0;
            flow.targets.push_back(Resolve(pc + 8 + uint32_t(int32_t(word << 8) >> 6)));
            flow.next = (flow.call && !NeverReturns(flow.targets[0])) || conditional;
            if (flow.call && ReadsWordAfterCall(flow.targets[0]))
            {
                flow.next = false;
                flow.past = pc + 8;
            }
        }
        else if ((word & 0x0FFFFFF0) == 0x012FFF30) // blx rX
            flow.call = true;
        else if ((word & 0x0FE0FFF0) == 0x0080F000) // add pc, rA, rB
        {
            const uint32_t returns = LinkedJump(pc);
            flow.targets = AddedTableTargets(pc, begin);
            flow.call = returns != 0;
            flow.next = conditional || returns == pc + 4;
            flow.table = !flow.call && !flow.targets.empty();
            flow.leaves = !flow.call && flow.targets.empty();
            if (returns > pc + 4)
                flow.past = returns;
        }
        else if ((word & 0x0FFFFFF0) == 0x008FF100 || // add pc, pc, rX, lsl #2
                 ((word & 0x0FFFFFF0) == 0x079FF100 && !TableTargets(pc, begin).empty())) // ldr pc, [pc, rX, lsl #2]
        {
            flow.next = conditional;
            flow.table = true;
            flow.targets = TableTargets(pc, begin);
        }
        else if ((word & 0x0FFFFFF0) == 0x012FFF10 || // bx rX
                 (word & 0x0FFFFFF0) == 0x01A0F000 || // mov pc, rX
                 (word & 0x0E108000) == 0x08108000 || // ldm {..., pc}
                 ((word & 0x0C10F000) == 0x0410F000 && (word & 0x02000010) != 0x02000010)) // ldr pc
        {
            if ((word & 0x0FFFFFF0) == 0x01A0F000)
                if (std::vector<uint32_t> cases = LoadedTableTargets(pc); !cases.empty())
                {
                    flow.next = conditional;
                    flow.table = true;
                    flow.targets = std::move(cases);
                    return flow;
                }
            const uint32_t returns = LinkedJump(pc);
            flow.call = returns != 0;
            flow.next = conditional || returns == pc + 4;
            flow.leaves = !flow.call;
            if (returns > pc + 4)
                flow.past = returns;
        }
        else if (Writer::Undefined(word))
            flow.next = conditional;
        else if ((word & 0x0FF00FFF) == 0x05800000) // str rX, [rY]: to address 0, it is a crash the code wants
        {
            for (uint32_t at = pc - 4; at >= begin && pc - at <= 8; at -= 4)
                if (m_image.Word(at) == (0xE3A00000 | (word >> 4 & 0xF000)))
                    flow.next = conditional;
            // ... unless a branch lands on it, with rY set otherwise: "mov r3, #0" is then one way in of two.
            for (uint32_t at = begin; !flow.next && at < pc + 0x400 && m_image.Contains(at, 4); at += 4)
                if (const uint32_t other = m_image.Word(at);
                    (other & 0x0F000000) == 0x0A000000 && at + 8 + uint32_t(int32_t(other << 8) >> 6) == pc)
                    flow.next = true;
        }
        return flow;
    }

    bool Translator::DataAfterCall(uint32_t pc, uint32_t begin) const
    {
        return !m_image.IsCode(pc) || !Known(m_image.Word(pc)) || LoadedByPc(pc, begin);
    }

    std::vector<uint32_t> Translator::LoadedTableTargets(uint32_t pc) const
    {
        std::vector<uint32_t> targets;
        const uint32_t index = m_image.Word(pc) & 15;
        auto symbol = m_image.sized.upper_bound(pc);
        if (symbol == m_image.sized.begin() || !m_image.Contains(pc - 12, 12))
            return targets;
        --symbol;
        const uint32_t load = m_image.Word(pc - 4), add = m_image.Word(pc - 8), got = m_image.Word(pc - 12);
        if (pc >= symbol->second || load != (0xE5900000 | index << 16 | index << 12) ||
            (add & 0xFFF0F000) != (0xE0800000 | index << 16 | index << 12) || (got & 0xFFFF0FF0) != (0xE79F0000 | 0) ||
            (got >> 12 & 15) != (got & 15) || (got & 15) != index)
            return targets;
        for (uint32_t at = symbol->first; at < symbol->second; at += 4)
            if (m_image.IsCode(at) && Known(m_image.Word(at)) && !LoadedByPc(at, symbol->first))
                targets.push_back(at);
        return targets;
    }

    bool Translator::LoadedByPc(uint32_t pc, uint32_t begin) const
    {
        for (uint32_t at = pc - 4; at >= begin && pc - at <= 4096 && m_image.IsCode(at); at -= 4) // ldr's reach
        {
            const uint32_t word = m_image.Word(at), up = word & 1 << 23;
            if ((word & 0x0F7F0000) == 0x051F0000 && at + 8 + (up ? (word & 0xFFF) : -(word & 0xFFF)) == pc)
                return true; // ldr rX, [pc, #+-n]
            const uint32_t from = at + 8 + (up ? (word & 0xFF) * 4 : -(word & 0xFF) * 4);
            if ((word & 0x0F3F0E00) == 0x0D1F0A00 && (pc == from || (pc == from + 4 && (word & 0x100) != 0)))
                return true; // vldr sX or dX, [pc, #+-n]
        }
        return false;
    }

    Function Translator::Scan(uint32_t begin, uint32_t end) const
    {
        Function function;
        function.begin = begin;
        function.end = end;
        function.thumb = m_thumb.contains(begin);
        std::set<uint32_t> seen;
        std::vector<uint32_t> work{ begin };
        while (!work.empty())
        {
            uint32_t pc = work.back();
            work.pop_back();
            while (pc >= begin && pc + (function.thumb ? 2u : 4u) <= end && (function.thumb || (pc & 3) == 0) &&
                   m_image.IsCode(pc) && seen.insert(pc).second)
            {
                const Flow flow = FlowOf(pc, begin);
                if (flow.past >= begin && flow.past < end)
                {
                    function.labels.insert(flow.past);
                    work.push_back(flow.past);
                }
                if (!flow.call)
                    for (const uint32_t tagged : flow.targets)
                        if (const uint32_t target = tagged & ~1u; target >= begin && target < end)
                        {
                            function.labels.insert(target);
                            work.push_back(target);
                        }
                if (flow.table)
                    function.tables.emplace(pc, flow.targets);
                pc += Step(pc, begin);
                // What follows a call and is data: the call never returns, whatever its name.
                if (!flow.next || (!function.thumb && flow.call && pc < end && DataAfterCall(pc, begin)))
                    break;
            }
        }
        function.reached.assign(seen.begin(), seen.end());
        return function;
    }

    // Position-independent code makes a local function's address from a constant: its distance to the GOT, or to the
    // instruction that adds pc.
    void Translator::FindPointers(const Function& function, std::set<uint32_t>& found, std::set<uint32_t>& made) const
    {
        std::map<uint32_t, uint32_t> constants; // register -> the last constant loaded
        for (const uint32_t pc : function.reached)
        {
            uint32_t word;
            uint32_t visiblePc = pc + 8;
            if (function.thumb)
            {
                const auto instruction = ThumbAt(pc);
                if (instruction.kind != ThumbInstruction::Common)
                    continue;
                word = instruction.word;
                visiblePc = instruction.alignedPc ? (pc + 4) & ~3u : pc + 4;
            }
            else
                word = m_image.Word(pc);
            if ((word & 0x0F7F0000) == 0x051F0000) // ldr rX, [pc, #n]
            {
                const uint32_t offset = word & 0xFFF;
                const uint32_t from = (word & 1u << 23) != 0 ? visiblePc + offset : visiblePc - offset;
                if (!m_image.Contains(from, 4))
                    continue;
                const uint32_t value = m_image.Word(from);
                constants[word >> 12 & 15] = value;
                if (m_image.IsCode(m_image.got + value))
                    found.insert(m_image.got + value);
                // A slot that holds a function's address, "ldr r1, =slot; ldr r1, [r1]; blx r1" (a hand-written
                // decoder's routine, chosen when it starts).
                if (m_image.got == 0 && m_image.Contains(value, 4) && m_image.IsCode(m_image.Word(value)))
                    found.insert(m_image.Word(value));
            }
            else if ((word & 0x0FEF0000) == 0x028F0000 || (word & 0x0FEF0000) == 0x024F0000) // add, sub rX, pc, #n
            {
                // A pointer to code outside the function: a this-adjusting thunk nothing branches to, say.
                uint32_t target = (word >> 22 & 1) != 0 ? visiblePc - Immediate(word) : visiblePc + Immediate(word);
                // ... in two steps when it is too far for one: "add r4, pc, #9216; add r4, r4, #584".
                if (const uint32_t rd = word >> 12 & 15;
                    !function.thumb && m_image.Contains(pc + 4, 4) &&
                    (m_image.Word(pc + 4) & 0xFFFFF000) == (0xE2800000 | rd << 16 | rd << 12))
                    target += Immediate(m_image.Word(pc + 4));
                // Hand-written code sets lr itself before a branch ("add lr, pc, #4; beq decode"): the code there runs
                // when that lr is returned to, from wherever.
                if (m_image.systemCalls && !function.thumb && (word >> 12 & 15) == 14 && m_image.IsCode(target) &&
                    (target & 3) == 0)
                    found.insert(target);
                else if (m_image.IsCode(target) && (target < function.begin || target > function.reached.back()))
                {
                    // Even: a function in a console's program; in a library, data (its startup code's handle) that may
                    // read as code. Odd: a Thumb function only behind a veneer, "bx rX" next; else a pointer to odd
                    // data (a string).
                    if ((target & 1) == 0)
                    {
                        if (m_image.systemCalls)
                            found.insert(target);
                    }
                    else if (!function.thumb && m_image.Contains(pc + 4, 4) &&
                             m_image.Word(pc + 4) == (0xE12FFF10 | (word >> 12 & 15)))
                        made.insert(target);
                }
            }
            else if ((word & 0x0FFF0FF0) == 0x008F0000) // add rX, pc, rY
            {
                if (auto it = constants.find(word & 15);
                    it != constants.end() && m_image.IsCode(visiblePc + it->second))
                    found.insert(visiblePc + it->second);
            }
            else if ((word & 0x0FF00FFF) == 0x0080000F) // add rX, rY, pc: Thumb's "add rX, pc"
            {
                if (auto it = constants.find(word >> 16 & 15);
                    it != constants.end() && m_image.IsCode(visiblePc + it->second))
                    found.insert(visiblePc + it->second);
            }
        }
    }

    // A constant that is no address may still fall in the code, among other constants.
    bool Translator::Known(uint32_t word) const
    {
        return Writer::Known(word) || (m_image.systemCalls && word >> 28 != 15 && (word & 0x0F000000) == 0x0F000000);
    }

    bool Translator::ReadsAsCode(const Function& function) const
    {
        return !function.reached.empty() &&
               std::all_of(function.reached.begin(), function.reached.end(), [this, &function](uint32_t pc) {
                   return m_thumb.contains(function.begin) ? ThumbAt(pc).kind != ThumbInstruction::Invalid
                                                           : Known(m_image.Word(pc));
               });
    }

    // A guessed Thumb function that runs into, or leaves to, the ARM code found so far is data read as Thumb.
    bool Translator::OverlapsArm(const Function& function) const
    {
        auto insideArm = [&](uint32_t pc) {
            auto holder = m_functions.upper_bound(pc);
            if (holder == m_functions.begin())
                return false;
            const Function& other = std::prev(holder)->second;
            return !other.thumb && !other.reached.empty() && pc <= other.reached.back() + 3;
        };
        for (const uint32_t pc : function.reached)
        {
            if (insideArm(pc))
                return true;
            // An even target is a call into ARM ("blx #imm"): fine at an ARM function's start.
            for (const uint32_t target : FlowOf(pc, function.begin).targets)
                if (const uint32_t to = target & ~1u;
                    to != function.begin &&
                    (target & 1 ? insideArm(to) || (m_functions.contains(to) && !m_thumb.contains(to))
                                : m_thumb.contains(to) || (insideArm(to) && !m_functions.contains(to))))
                    return true;
        }
        return false;
    }

    bool Translator::FindNoReturn()
    {
        std::map<uint32_t, std::vector<uint32_t>> endsIn; // a function -> those that jump to it or run into it
        std::set<uint32_t> returns;
        std::vector<uint32_t> work;
        for (const auto& [begin, function] : m_functions)
        {
            bool mayReturn = false;
            auto leaveTo = [&](uint32_t target) {
                if (m_functions.contains(target))
                    endsIn[target].push_back(begin);
                else
                    mayReturn |= !NeverReturns(target);
            };
            const std::set<uint32_t> reached(function.reached.begin(), function.reached.end());
            for (const uint32_t pc : reached)
            {
                const Flow flow = FlowOf(pc, begin);
                mayReturn |= flow.leaves || (flow.table && flow.targets.empty());
                if (!flow.call)
                    for (const uint32_t tagged : flow.targets)
                        if (const uint32_t target = tagged & ~1u; target < begin || target >= function.end)
                            leaveTo(target);
                if (flow.next && pc + Step(pc, begin) >= function.end)
                    leaveTo(pc + Step(pc, begin));
                else if (flow.next && !reached.contains(pc + Step(pc, begin)))
                    mayReturn = true; // a word that decodes to nothing after a call: no proof about the callee
            }
            if (mayReturn && returns.insert(begin).second)
                work.push_back(begin);
        }
        while (!work.empty())
        {
            const uint32_t function = work.back();
            work.pop_back();
            for (const uint32_t before : endsIn[function])
                if (returns.insert(before).second)
                    work.push_back(before);
        }
        const size_t known = m_noReturn.size();
        for (const auto& [begin, function] : m_functions)
            if (!returns.contains(begin))
                m_noReturn.insert(begin);
        return m_noReturn.size() != known;
    }

    // Data read as code after a call that never returns leads to functions that are none: all is found again.
    void Translator::Analyze()
    {
        do
            FindFunctions();
        while (FindNoReturn());
    }

    uint32_t Translator::ResumableEnd(uint32_t begin) const
    {
        const auto symbol = m_image.sized.find(begin);
        if (symbol == m_image.sized.end())
            return 0;
        const auto handler = m_handlers.upper_bound(begin);
        return handler != m_handlers.end() && *handler < symbol->second ? symbol->second : 0;
    }

    void Translator::FindFunctions()
    {
        m_functions.clear();
        m_handlers.clear();
        m_thumb.clear(); // found again each round
        std::set<uint32_t> starts;
        auto addStart = [&](uint32_t address) {
            if ((address & 3) == 2)
                return; // neither an ARM instruction nor marked as Thumb
            if (address & 1)
                m_thumb.insert(address & ~1u);
            starts.insert(address & ~1u);
        };
        for (uint32_t address : m_image.pointers)
            addStart(address);
        for (const auto& [address, name] : m_image.functions)
            addStart(address);

        auto endOf = [&](uint32_t begin) {
            uint32_t end = begin;
            for (const Range& range : m_image.code)
                if (range.Holds(begin))
                    end = range.end;
            // A function's sized symbol is read whole, past the starts inside it (a C# finally block, which its
            // method calls): a switch may jump anywhere in it. Code there is then translated twice.
            if (auto symbol = m_image.sized.upper_bound(begin); symbol != m_image.sized.begin())
                if (--symbol; symbol->first <= begin && begin < symbol->second)
                    return std::min(end, symbol->second);
            auto next = starts.upper_bound(begin);
            return next == starts.end() ? end : std::min(end, *next);
        };

        // An odd constant is a Thumb function only once the code calls lead to is known: almost anything decodes as
        // Thumb, and one read inside an ARM function would cut it.
        std::set<uint32_t> thumbGuesses;
        for (const uint32_t guess : m_image.guesses)
            if (guess & 1)
                thumbGuesses.insert(guess & ~1u);
            else if (!starts.contains(guess) && ReadsAsCode(Scan(guess, endOf(guess))))
                starts.insert(guess);

        // A new start cuts the function it is in: both are read again, until nothing new turns up.
        std::set<uint32_t> work = starts;
        while (!work.empty())
        {
            std::set<uint32_t> found;
            for (const uint32_t begin : work)
            {
                Function function = Scan(begin, endOf(begin));
                for (const uint32_t pc : function.reached)
                {
                    const Flow flow = FlowOf(pc, begin);
                    for (const uint32_t tagged : flow.targets)
                    {
                        const uint32_t target = tagged & ~1u;
                        // A loaded switch's cases are any instruction of its symbol: they are labels, not starts.
                        if (m_image.IsCode(target) && (flow.call || target < begin || target >= function.end) &&
                            !(flow.table && !flow.call && m_image.InsideSymbolOf(target, pc)))
                        {
                            if (tagged & 1)
                                m_thumb.insert(target);
                            found.insert(target);
                        }
                    }
                }
                std::set<uint32_t> guessed, made;
                FindPointers(function, guessed, made);
                for (const uint32_t start : made)
                    if (!function.thumb)
                    {
                        m_thumb.insert(start & ~1u);
                        found.insert(start & ~1u);
                    }
                for (const uint32_t start : guessed)
                    if (start & 1)
                        thumbGuesses.insert(start & ~1u);
                    else if (!starts.contains(start) && ReadsAsCode(Scan(start, endOf(start))))
                        found.insert(start);
                m_functions[begin] = std::move(function);
            }
            work.clear();
            for (const uint32_t start : found)
                if (starts.insert(start).second ||
                    (m_functions.contains(start) && m_functions.at(start).thumb != m_thumb.contains(start)))
                    work.insert(start);
            if (work.empty())
            {
                const bool hasThumb = std::any_of(
                    m_functions.begin(), m_functions.end(), [](const auto& entry) { return entry.second.thumb; });
                for (const uint32_t guess : thumbGuesses)
                {
                    auto holder = m_functions.upper_bound(guess);
                    // A bare odd constant: only in a program known to hold Thumb code.
                    if (!hasThumb || starts.contains(guess) ||
                        (holder != m_functions.begin() && !std::prev(holder)->second.reached.empty() &&
                            guess <= std::prev(holder)->second.reached.back()))
                        continue;
                    m_thumb.insert(guess);
                    // ... and only code that returns ("bx lr", "pop {..., pc}", a tail branch to a known Thumb
                    // function), which data rarely holds.
                    auto returns = [&](const Function& function) {
                        return std::any_of(function.reached.begin(), function.reached.end(), [&](uint32_t pc) {
                            const ThumbInstruction instruction = ThumbAt(pc);
                            return (instruction.kind == ThumbInstruction::Exchange && instruction.word == 14 &&
                                       instruction.target == 0) ||
                                   (instruction.kind == ThumbInstruction::Common &&
                                       (instruction.word & 0xFFFF8000) == 0xE8BD8000) ||
                                   (instruction.kind == ThumbInstruction::Branch && instruction.condition == 14 &&
                                       m_functions.contains(instruction.target & ~1u) &&
                                       m_thumb.contains(instruction.target & ~1u));
                        });
                    };
                    if (const Function function = Scan(guess, endOf(guess));
                        ReadsAsCode(function) && returns(function) && !OverlapsArm(function))
                        work.insert(guess);
                    else
                        m_thumb.erase(guess);
                }
                thumbGuesses.clear();
                // Code that nothing above leads to, after a function's last instruction: it opens like a function
                // ("push {..., lr}", "str lr, [sp, #-4]!").
                for (const auto& [begin, function] : m_functions)
                    if (!function.thumb && !function.reached.empty())
                        for (uint32_t pc = function.reached.back() + 4; pc < function.end; pc += 4)
                            if (const uint32_t word = m_image.Word(pc);
                                m_image.IsCode(pc) && ((word & 0xFFFFD000) == 0xE92D4000 || word == 0xE52DE004))
                            {
                                work.insert(pc);
                                break;
                            }
                // Inside a function's sized symbol, code its flow never reaches that opens by keeping lr in the
                // frame ("str lr, [rN, #n]"): a handler a runtime calls from outside, with the method's frame in a
                // register (Mono's filters and catch blocks, through its call_filter and restore_context).
                for (const auto& [begin, function] : m_functions)
                {
                    const auto symbol = m_image.sized.find(begin);
                    if (function.thumb || symbol == m_image.sized.end())
                        continue;
                    for (uint32_t pc = begin + 4; pc < symbol->second; pc += 4)
                        if (const uint32_t word = m_image.Word(pc);
                            m_image.IsCode(pc) && (word & 0xFFF0F000) == 0xE580E000 && (word >> 16 & 15) != 13 &&
                            !starts.contains(pc) &&
                            !std::binary_search(function.reached.begin(), function.reached.end(), pc))
                        {
                            work.insert(pc);
                            m_handlers.insert(pc);
                        }
                }
                starts.insert(work.begin(), work.end());
            }
            std::set<uint32_t> cut;
            for (const uint32_t start : work)
                if (auto it = m_functions.lower_bound(start); it != m_functions.begin())
                    cut.insert(std::prev(it)->first);
            work.insert(cut.begin(), cut.end());
        }
    }

    std::string Translator::Translate(const Function& function) { return Writer(*this, function).Write(); }
}
