#pragma once

// ARMv7-A machine code to C++ (docs/tools/toolchain/armrecomp.md). Finds an image's functions, follows each one's
// control flow and writes it as a C++ function over arm_context.h. Sources: the ARM Architecture Reference Manual,
// ARMv7-A and ARMv7-R edition (DDI 0406C), and the Procedure Call Standard for the ARM Architecture (IHI 0042).
#include "elf_image.h"
#include "thumb_decode.h"
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace armrecomp
{
    struct Function
    {
        uint32_t begin = 0, end = 0; // up to the next function
        bool thumb = false;
        std::vector<uint32_t> reached; // the instructions its control flow gets to, in order
        std::set<uint32_t> labels;
        std::map<uint32_t, std::vector<uint32_t>> tables; // a computed jump and its targets
    };

    struct Problem
    {
        uint32_t address = 0, word = 0;
        std::string what;
    };

    class Translator
    {
    public:
        explicit Translator(const Image& image) : m_image(image) {}

        // Finds every function: the image's known starts, then what their code calls, jumps or points to.
        void Analyze();
        const std::map<uint32_t, Function>& Functions() const { return m_functions; }

        // The function's C++. An instruction it cannot translate becomes a trap and a problem.
        std::string Translate(const Function& function);
        const std::vector<Problem>& Problems() const { return m_problems; }
        // Calls followed by no code: they never return.
        size_t NoReturnCalls() const { return m_noReturnCalls; }

        static std::string Name(uint32_t address); // sub_XXXXXXXX

    private:
        struct Flow
        {
            bool next = true; // execution may go on with the following instruction
            bool call = false;
            std::vector<uint32_t> targets; // of a branch or of a call
            bool table = false;
            bool leaves = false; // to its caller, or to an address only known at run time
            uint32_t past = 0; // where a call returns past words of data (LinkedJump)
        };
        ThumbInstruction ThumbAt(uint32_t pc) const;
        uint32_t Step(uint32_t pc, uint32_t begin) const;
        Flow FlowOf(uint32_t pc, uint32_t begin) const;
        std::vector<uint32_t> TableTargets(uint32_t pc, uint32_t begin) const;
        std::vector<uint32_t> AddedTableTargets(uint32_t pc, uint32_t begin) const;
        Function Scan(uint32_t begin, uint32_t end) const;
        void FindFunctions();
        bool FindNoReturn(); // whether there are more of them
        // Whether the function at target reads the word after its call through lr and returns past it.
        bool ReadsWordAfterCall(uint32_t target) const;
        bool NeverReturns(uint32_t target) const; // abort and the like, and what only ends in them
        uint32_t Resolve(uint32_t target) const; // through an import stub
        bool IsFunction(uint32_t address) const; // of this library, or of one before it
        // A jump to a register or to a loaded address that "mov lr, pc" or "add lr, pc, #n", just before it, makes a
        // call: where it returns, or 0.
        uint32_t LinkedJump(uint32_t pc) const;
        // The end of the sized symbol starting at `begin` when it holds handlers a runtime resumes into, else 0.
        uint32_t ResumableEnd(uint32_t begin) const;
        // A word that cannot be an instruction after a call: it decodes to nothing, or the function loads it.
        bool DataAfterCall(uint32_t pc, uint32_t begin) const;
        bool LoadedByPc(uint32_t pc, uint32_t begin) const; // an "ldr rX, [pc, #n]" just before reads this word
        // "mov pc, rX" after "ldr rX, [rX]" from a table the GOT points at: Mono's switch, whose table is filled at
        // load time, its cases anywhere in the function's symbol: each instruction there that is not a constant.
        std::vector<uint32_t> LoadedTableTargets(uint32_t pc) const;
        // made: the addresses "add rX, pc, #n" makes, such as an ARM veneer's Thumb target ("add r12, pc, #1; bx r12").
        void FindPointers(const Function& function, std::set<uint32_t>& found, std::set<uint32_t>& made) const;
        bool ReadsAsCode(const Function& function) const;
        bool OverlapsArm(const Function& function) const;
        bool Known(uint32_t word) const; // Writer::Known, and svc when the image's system calls go to the host

        const Image& m_image;
        std::map<uint32_t, Function> m_functions;
        std::set<uint32_t> m_noReturn; // the functions control never comes back from
        std::set<uint32_t> m_thumb;
        std::set<uint32_t> m_handlers; // code a runtime enters from outside its function (FindFunctions)
        std::vector<Problem> m_problems;
        size_t m_noReturnCalls = 0;
        friend class Writer;
    };
}
