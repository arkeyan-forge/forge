#pragma once

// One function's C++, instruction by instruction (arm_translate.h).
#include "arm_translate.h"
#include <bitset>
#include <string>

namespace armrecomp
{
    class Writer
    {
    public:
        Writer(Translator& translator, const Function& function);
        std::string Write();

        // Whether the word is an instruction the writer translates.
        static bool Known(uint32_t word);
        // A word the architecture leaves undefined, which code places to stop: udf (a compiler's trap), and the
        // parallel add and subtract with no operation (a runtime's breakpoint, 0xE6000010), and bkpt.
        static bool Undefined(uint32_t word)
        {
            return (word & 0x0FF000F0) == 0x07F000F0 || (word & 0x0FB00010) == 0x06000010 ||
                   (word & 0x0FF000F0) == 0x01200070;
        }

    private:
        struct Operand
        {
            std::string value, carry; // carry: empty when the shifter leaves the flag alone
        };

        std::string R(uint32_t index); // a register's value; the pc's is a constant
        std::string Set(uint32_t index); // a register to assign
        std::string Condition(uint32_t condition) const;
        Operand Shifter(); // a data-processing instruction's second operand
        static Operand ImmediateShift(const std::string& rm, uint32_t type, uint32_t amount);
        void Line(const std::string& text);

        // Each returns false for an instruction it does not translate.
        bool Instruction();
        bool Thumb();
        uint32_t VisiblePc() const;
        uint32_t ReturnAddress() const;
        bool DataProcessing();
        bool Multiply();
        bool Synchronization();
        bool Miscellaneous();
        bool Media();
        bool LoadStore();
        bool ExtraLoadStore();
        bool LoadStoreMultiple();
        bool Vfp();
        bool VfpArithmetic();
        bool VfpMove();
        bool VfpLoadStore();
        bool Unconditional();
        bool NeonSameLength();
        bool NeonImmediate();
        bool NeonOther();
        bool NeonLoadStore();
        // arm_neon.cpp
        bool NeonLanes();
        bool NeonThreeSame();
        bool NeonShift();
        bool NeonLong();
        bool NeonScalar();
        bool NeonTwoRegisters();
        bool NeonElements();
        void Map(uint32_t count, const std::string& out, const std::string& x, const std::string& y, uint32_t d,
            uint32_t n, uint32_t m, const std::string& body);

        bool Branch();
        void Call(uint32_t target);
        void Jump(uint32_t target); // to a label or, as a tail call, to another function
        void JumpRegister(const std::string& target);
        void Return();
        void ReturnTo(const std::string& address); // a loaded pc
        void Trap(uint32_t address);
        void Subtract(const std::string& a, const std::string& b); // sets the flags, result in x

        Translator* m_translator;
        const Image* m_image;
        const Function* m_function;
        // This instruction's lines. Markers stand for the registers handed over around a call: @O out, @I back in, @R a
        // return's results, @A all of them, @B all back.
        std::string m_out;
        uint32_t m_pc = 0, m_word = 0;
        std::bitset<16> m_used;
        bool m_vfp = false;
        bool m_compared = false; // the flags come from comparing ca with cb, on every path here
    };
}
