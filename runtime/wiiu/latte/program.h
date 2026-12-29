#pragma once

// The Wii U GPU's shader programs (AMD R700 microcode, little-endian words), decoded: control flow, ALU groups, texture
// fetches. Field layouts: AMD, "R700-Family Instruction Set Architecture", chapter 10.
#include <cstdint>
#include <string>
#include <vector>

namespace latte
{
    enum class Stage : uint8_t
    {
        Vertex,
        Pixel
    };

    // Control flow instructions, numbered as CF_INST; the ALU clauses (their own, shorter field) follow at AluBase.
    namespace Cf
    {
        constexpr uint32_t AluBase = 0x80;
        enum : uint32_t
        {
            Nop = 0,
            Tex = 1,
            Vtx = 2,
            VtxTc = 3,
            LoopStart = 4,
            LoopEnd = 5,
            LoopStartDx10 = 6,
            LoopStartNoAl = 7,
            LoopContinue = 8,
            LoopBreak = 9,
            Jump = 10,
            Push = 11,
            PushElse = 12,
            Else = 13,
            Pop = 14,
            PopJump = 15,
            PopPush = 16,
            PopPushElse = 17,
            Call = 18,
            CallFs = 19,
            Return = 20,
            EmitVertex = 21,
            EmitCutVertex = 22,
            CutVertex = 23,
            Kill = 24,
            Export = 39,
            ExportDone = 40,
            Alu = AluBase + 8,
            AluPushBefore = AluBase + 9,
            AluPopAfter = AluBase + 10,
            AluPop2After = AluBase + 11,
            AluContinue = AluBase + 13,
            AluBreak = AluBase + 14,
            AluElseAfter = AluBase + 15,
        };
    }

    // ALU operations, numbered as ALU_INST; the three-operand ones follow at Op3Base.
    namespace Op
    {
        constexpr uint32_t Op3Base = 0x100;
        enum : uint32_t
        {
            Add = 0,
            Mul,
            MulIeee,
            Max,
            Min,
            MaxDx10,
            MinDx10,
            Sete = 8,
            Setgt,
            Setge,
            Setne,
            SeteDx10,
            SetgtDx10,
            SetgeDx10,
            SetneDx10,
            Fract = 16,
            Trunc,
            Ceil,
            Rndne,
            Floor,
            Mova,
            MovaFloor,
            MovaInt = 24,
            Mov,
            Nop,
            PredSetgtUint = 30,
            PredSetgeUint,
            PredSete,
            PredSetgt,
            PredSetge,
            PredSetne,
            PredSetInv,
            PredSetPop,
            PredSetClr,
            PredSetRestore,
            PredSetePush,
            PredSetgtPush,
            PredSetgePush,
            PredSetnePush,
            Kille = 44,
            Killgt,
            Killge,
            Killne,
            AndInt,
            OrInt,
            XorInt,
            NotInt,
            AddInt,
            SubInt,
            MaxInt,
            MinInt,
            MaxUint,
            MinUint,
            SeteInt,
            SetgtInt,
            SetgeInt,
            SetneInt,
            SetgtUint,
            SetgeUint,
            KillgtUint,
            KillgeUint,
            PredSeteInt,
            PredSetgtInt,
            PredSetgeInt,
            PredSetneInt,
            KilleInt,
            KillgtInt,
            KillgeInt,
            KillneInt,
            PredSetePushInt,
            PredSetgtPushInt,
            PredSetgePushInt,
            PredSetnePushInt,
            PredSetltPushInt,
            PredSetlePushInt,
            Dot4 = 80,
            Dot4Ieee,
            Cube,
            Max4,
            MovaGprInt = 96,
            ExpIeee,
            LogClamped,
            LogIeee,
            RecipClamped,
            RecipFf,
            RecipIeee,
            RecipsqrtClamped,
            RecipsqrtFf,
            RecipsqrtIeee,
            SqrtIeee,
            FltToInt,
            IntToFlt,
            UintToFlt,
            Sin,
            Cos,
            AshrInt,
            LshrInt,
            LshlInt,
            MulloInt,
            MulhiInt,
            MulloUint,
            MulhiUint,
            RecipInt,
            RecipUint,
            FltToUint,
            MulLit = Op3Base + 12,
            MulLitM2,
            MulLitM4,
            MulLitD2,
            Muladd,
            MuladdM2,
            MuladdM4,
            MuladdD2,
            MuladdIeee,
            MuladdIeeeM2,
            MuladdIeeeM4,
            MuladdIeeeD2,
            Cnde,
            Cndgt,
            Cndge,
            CndeInt = Op3Base + 28,
            CndgtInt,
            CndgeInt,
        };
    }

    // Texture fetches, numbered as TEX_INST; the sampling ones are Sample + a sum of the flags.
    namespace Tex
    {
        enum : uint32_t
        {
            Load = 3,
            GetTextureInfo = 4,
            GetSampleCount = 5,
            GetLod = 6,
            GetGradientsH = 7,
            GetGradientsV = 8,
            SetGradientsH = 11,
            SetGradientsV = 12,
            Pass = 13,
            SetCubemapIndex = 14,
            Fetch4 = 15,
            Sample = 16, // + LodMode, + 4: gradients given by SetGradients, + 8: depth comparison
        };
        enum : uint32_t // Sample's low two bits
        {
            LodComputed,
            LodGiven, // _L: the coordinate's w
            LodBias, // _LB: the coordinate's w, or the instruction's bias
            LodZero, // _LZ
        };
        constexpr uint32_t Gradients = 4, Compare = 8;
    }

    // ALU source selects (the registers are 0-127, the constant file 256-511).
    namespace Sel
    {
        enum : uint32_t
        {
            KcacheBank0 = 128, // 32 constants of a uniform block each
            KcacheBank1 = 160,
            Zero = 248,
            One = 249,
            OneInt = 250,
            MinusOneInt = 251,
            Half = 252,
            Literal = 253,
            PreviousVector = 254,
            PreviousScalar = 255,
            ConstantFile = 256,
        };
    }

    struct AluSource
    {
        uint32_t select = 0;
        uint32_t channel = 0;
        uint32_t literal = 0; // the value, for Sel::Literal
        bool relative = false, negate = false, absolute = false;
    };

    struct AluInstruction
    {
        uint32_t op = 0;
        uint32_t slot = 0; // 0-3: the vector unit of that channel, 4: the scalar unit
        uint32_t sourceCount = 0;
        AluSource source[3];
        uint32_t destination = 0, destinationChannel = 0;
        uint32_t indexMode = 0; // the address of relative operands: 0-3 AR.xyzw, 4 the loop index
        uint32_t predicateSelect = 0; // 0: always, 2: when the predicate is false, 3: true
        uint32_t outputModifier = 0; // 1: x2, 2: x4, 3: /2
        bool destinationRelative = false, write = false, clamp = false;
        bool updateExecuteMask = false, updatePredicate = false;
    };
    using AluGroup = std::vector<AluInstruction>;

    struct TexInstruction
    {
        uint32_t op = 0;
        uint32_t resource = 0, sampler = 0;
        uint32_t source = 0, destination = 0;
        uint32_t sourceSelect[4] = {}, destinationSelect[4] = {}; // 0-3 xyzw, 4: 0, 5: 1, 7: not written
        float lodBias = 0.0f;
        float offset[3] = {}; // texels
        bool normalized[4] = {};
        bool sourceRelative = false, destinationRelative = false;
        bool wholeQuad = false;
    };

    struct ControlFlow
    {
        uint32_t op = 0;
        uint32_t address = 0; // a jump's target: an index in Program::flow
        uint32_t popCount = 0, condition = 0, constant = 0;
        bool wholeQuad = false, validPixel = false, barrier = false;
        // ALU clauses: the uniform blocks locked for it.
        struct Kcache
        {
            uint32_t bank = 0, mode = 0, address = 0;
        } kcache[2];
        std::vector<AluGroup> groups;
        std::vector<TexInstruction> fetches;
        // Exports.
        uint32_t exportType = 0; // 0 pixel, 1 position, 2 parameter
        uint32_t exportBase = 0, exportCount = 0, exportRegister = 0;
        uint32_t exportSelect[4] = {}; // as sourceSelect
        bool exportRelative = false;
    };

    struct Program
    {
        std::vector<ControlFlow> flow;
        std::string error; // empty: decoded in full
    };

    Program Decode(const uint8_t* microcode, uint32_t size);

    std::string AluName(uint32_t op);
    std::string TexName(uint32_t op);
    std::string FlowName(uint32_t op);
    std::string Disassemble(const Program& program);

    // The operation runs only in the scalar unit (R700 ISA, table 4.6).
    bool ScalarOnly(uint32_t op);
    inline bool IsReduction(uint32_t op) { return op >= Op::Dot4 && op <= Op::Max4; }
    inline bool IsKill(uint32_t op)
    {
        return (op >= Op::Kille && op <= Op::Killne) || op == Op::KillgtUint || op == Op::KillgeUint ||
               (op >= Op::KilleInt && op <= Op::KillneInt);
    }
    inline bool IsPredicateSet(uint32_t op)
    {
        return (op >= Op::PredSetgtUint && op <= Op::PredSetnePush) ||
               (op >= Op::PredSeteInt && op <= Op::PredSetneInt) ||
               (op >= Op::PredSetePushInt && op <= Op::PredSetlePushInt);
    }
    inline bool IsAluClause(uint32_t op) { return op >= Cf::AluBase; }
}
