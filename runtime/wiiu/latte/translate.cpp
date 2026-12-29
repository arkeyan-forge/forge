#include "wiiu/latte/translate.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <stdexcept>

namespace latte
{
    namespace
    {
        // What the generated code calls. Metal has no global resources: what reads one is a macro.
        constexpr char Prelude[] = R"(
#ifdef __air__
inline float asfloat(uint x) { return as_type<float>(x); }
inline float asfloat(int x) { return as_type<float>(x); }
inline float4 asfloat(int4 x) { return as_type<float4>(x); }
inline int asint(float x) { return as_type<int>(x); }
inline uint asuint(float x) { return as_type<uint>(x); }
#define round(X) rint(X)
#define ddx(X) dfdx(X)
#define ddy(X) dfdy(X)
#define DISCARD discard_fragment()
#define SHARED_UINT(OFFSET) (*(reinterpret_cast<device uint*>(g_PushConstants.SharedConstants + (OFFSET))))
#define VC(INDEX) (*(reinterpret_cast<device float4*>(g_PushConstants.VertexShaderConstants + (INDEX) * 16)))
#define PC(INDEX) (*(reinterpret_cast<device float4*>(g_PushConstants.PixelShaderConstants + (INDEX) * 16)))
#define TEXTURE_2D(N) g_Texture2DDescriptorHeap[SHARED_UINT((N) * 4)].tex
#define TEXTURE_CUBE(N) g_TextureCubeDescriptorHeap[SHARED_UINT(128 + (N) * 4)].tex
#define SAMPLER(N) g_SamplerDescriptorHeap[SHARED_UINT(192 + (N) * 4)].samp
#define SAMPLE_BIAS(TEXTURE, N, AT, BIAS) TEXTURE(N).sample(SAMPLER(N), AT, bias(BIAS))
#define SAMPLE_LEVEL(TEXTURE, N, AT, LEVEL) TEXTURE(N).sample(SAMPLER(N), AT, level(LEVEL))
#define GATHER(N, AT) TEXTURE_2D(N).gather(SAMPLER(N), AT)
#define SAMPLE_BIAS_BY(N, AT, BIAS, X, Y) TEXTURE_2D(N).sample(SAMPLER(N), AT, bias(BIAS), int2(X, Y))
#define SAMPLE_LEVEL_BY(N, AT, LEVEL, X, Y) TEXTURE_2D(N).sample(SAMPLER(N), AT, level(LEVEL), int2(X, Y))
#define GATHER_BY(N, AT, X, Y) TEXTURE_2D(N).gather(SAMPLER(N), AT, int2(X, Y))
#else
#define DISCARD discard
#ifdef __spirv__
#define SHARED_UINT(OFFSET) CONSTANT_LOAD(uint, g_PushConstants.SharedConstants + (OFFSET))
#define VC(INDEX) CONSTANT_LOAD_FLOAT4(g_PushConstants.VertexShaderConstants + ConstantAddress(INDEX) * 16)
#define PC(INDEX) CONSTANT_LOAD_FLOAT4(g_PushConstants.PixelShaderConstants + ConstantAddress(INDEX) * 16)
#else
cbuffer VertexShaderConstants : register(b0, space4)
{
    float4 g_VertexConstants[256];
};
cbuffer PixelShaderConstants : register(b1, space4)
{
    float4 g_PixelConstants[256];
};
cbuffer SharedConstants : register(b2, space4)
{
    uint4 g_DescriptorIndices[16] : packoffset(c0);
    DEFINE_SHARED_CONSTANTS();
};
#define SHARED_UINT(OFFSET) g_DescriptorIndices[(OFFSET) / 16][((OFFSET) / 4) % 4]
#define VC(INDEX) g_VertexConstants[INDEX]
#define PC(INDEX) g_PixelConstants[INDEX]
#endif
#define TEXTURE_2D(N) g_Texture2DDescriptorHeap[SHARED_UINT((N) * 4)]
#define TEXTURE_CUBE(N) g_TextureCubeDescriptorHeap[SHARED_UINT(128 + (N) * 4)]
#define SAMPLER(N) g_SamplerDescriptorHeap[SHARED_UINT(192 + (N) * 4)]
#define SAMPLE_BIAS(TEXTURE, N, AT, BIAS) TEXTURE(N).SampleBias(SAMPLER(N), AT, BIAS)
#define SAMPLE_LEVEL(TEXTURE, N, AT, LEVEL) TEXTURE(N).SampleLevel(SAMPLER(N), AT, LEVEL)
#define GATHER(N, AT) TEXTURE_2D(N).Gather(SAMPLER(N), AT)
#define SAMPLE_BIAS_BY(N, AT, BIAS, X, Y) TEXTURE_2D(N).SampleBias(SAMPLER(N), AT, BIAS, int2(X, Y))
#define SAMPLE_LEVEL_BY(N, AT, LEVEL, X, Y) TEXTURE_2D(N).SampleLevel(SAMPLER(N), AT, LEVEL, int2(X, Y))
#define GATHER_BY(N, AT, X, Y) TEXTURE_2D(N).Gather(SAMPLER(N), AT, int2(X, Y))
#endif

// The non-IEEE multiplies give 0 for 0 times anything: these never give an infinity, so a plain multiply does too.
#define LARGEST 3.402823466e+38f
float finite(float x) { return clamp(x, -LARGEST, LARGEST); }
float recip(float x) { return finite(1.0f / x); }
float recipOrZero(float x) { return x == 0.0f ? 0.0f : recip(x); }
float recipSqrt(float x) { return finite(1.0f / sqrt(x)); }
float recipSqrtOrZero(float x) { return x == 0.0f ? 0.0f : recipSqrt(x); }
float logBase2(float x) { return finite(log2(x)); }
float expBase2(float x) { return finite(exp2(x)); }
int addressOf(float x) { return int(clamp(x, -256.0f, 255.0f)); }

// CUBE: T, S, twice the major axis and the face (Direct3D's numbers).
float4 cubeFace(float3 d)
{
    float3 a = abs(d);
    if (a.z >= a.x && a.z >= a.y)
        return float4(-d.y, d.z < 0.0f ? -d.x : d.x, 2.0f * d.z, d.z < 0.0f ? 5.0f : 4.0f);
    if (a.y >= a.x)
        return float4(d.y < 0.0f ? -d.z : d.z, d.x, 2.0f * d.y, d.y < 0.0f ? 3.0f : 2.0f);
    return float4(-d.y, d.x < 0.0f ? d.z : -d.z, 2.0f * d.x, d.x < 0.0f ? 1.0f : 0.0f);
}

// The direction back from a cube fetch's coordinates: s and t from 1 to 2, then the face.
float3 cubeDirection(float3 at)
{
    float s = at.x * 2.0f - 3.0f;
    float t = at.y * 2.0f - 3.0f;
    int face = int(at.z + 0.5f);
    if (face == 0)
        return float3(1.0f, -t, -s);
    if (face == 1)
        return float3(-1.0f, -t, s);
    if (face == 2)
        return float3(s, 1.0f, t);
    if (face == 3)
        return float3(s, -1.0f, -t);
    if (face == 4)
        return float3(s, -t, 1.0f);
    return float3(-s, -t, -1.0f);
}

// GX2CompareFunction; 0, which the console would never set for a test, is the usual "greater or equal".
bool alphaPasses(float alpha, float threshold, uint function)
{
    switch (function & 7u)
    {
    case 1: return alpha < threshold;
    case 2: return alpha == threshold;
    case 3: return alpha <= threshold;
    case 4: return alpha > threshold;
    case 5: return alpha != threshold;
    case 7: return true;
    default: return alpha >= threshold;
    }
}
)";

        constexpr char Channels[] = "xyzw";

        // The parameters every vertex shader writes and every pixel shader takes, whatever they use, so that any two
        // link.
        constexpr const char* Parameters[] = { "TEXCOORD0", "TEXCOORD1", "TEXCOORD2", "TEXCOORD3", "TEXCOORD4",
            "TEXCOORD5", "TEXCOORD6", "TEXCOORD7", "TEXCOORD8", "TEXCOORD9", "TEXCOORD10", "TEXCOORD11", "TEXCOORD12",
            "TEXCOORD13", "TEXCOORD14", "TEXCOORD15", "COLOR0", "COLOR1", "NORMAL0" };
        // A semantic's number among them: the game's compiler counts from 0x80, the console's own from 0.
        uint32_t ParameterOf(uint32_t semantic) { return semantic >= 0x80 ? semantic - 0x80 : semantic; }

        constexpr uint32_t PositionExport = 60, DepthExport = 61;

        // Operands the operation reads as integers; the results of these are integers too, but for the conversions.
        bool ReadsIntegers(uint32_t op)
        {
            return op == Op::MovaInt || (op >= Op::PredSetgtUint && op <= Op::PredSetgeUint) ||
                   (op >= Op::AndInt && op <= Op::PredSetlePushInt) || op == Op::IntToFlt || op == Op::UintToFlt ||
                   (op >= Op::AshrInt && op <= Op::RecipUint);
        }

        class Translator
        {
        public:
            Translator(Stage stage, const Program& program, std::span<const uint32_t> registers)
                : m_stage(stage), m_program(program), m_registers(registers)
            {}

            Translation Run()
            {
                if (!m_program.error.empty())
                    throw std::runtime_error(m_program.error);
                if (m_registers.size() < (Pixel() ? PixelRegisterCount : VertexRegisterCount))
                    throw std::runtime_error("incomplete registers");
                MeasureRegisters();
                m_text = Prelude;
                Interface();
                Inputs();
                for (const ControlFlow& flow : m_program.flow)
                    Flow(flow);
                if (!m_blocks.empty())
                    throw std::runtime_error("a branch or a loop is left open");
                Outputs();
                Line("return output;");
                m_text += "}\n";
                return { std::move(m_text), m_specConstants, {} };
            }

        private:
            bool Pixel() const { return m_stage == Stage::Pixel; }

            void Line(const char* format, ...)
#if defined(__GNUC__)
                __attribute__((format(printf, 2, 3)))
#endif
            {
                char line[1024];
                va_list arguments;
                va_start(arguments, format);
                const int length = vsnprintf(line, sizeof(line), format, arguments);
                va_end(arguments);
                if (length < 0 || size_t(length) >= sizeof(line))
                    throw std::runtime_error("a line of the translation is too long");
                m_text.append(4 * (m_blocks.size() + 1), ' ').append(line).push_back('\n');
            }

            // Registers are separate variables, unless the program indexes them.
            void MeasureRegisters()
            {
                m_registerCount = std::max(m_registers[0] & 0xFF, 1u);
                m_used.assign(256, false);
                std::fill_n(m_used.begin(), m_registerCount, true);
                auto uses = [&](uint32_t number, bool relative) {
                    m_used.at(number) = true;
                    m_registerCount = std::max(m_registerCount, number + 1);
                    m_indexed |= relative;
                };
                for (const ControlFlow& flow : m_program.flow)
                {
                    for (const AluGroup& group : flow.groups)
                        for (const AluInstruction& instruction : group)
                        {
                            uses(instruction.destination, instruction.destinationRelative);
                            for (uint32_t i = 0; i < instruction.sourceCount; i++)
                                if (instruction.source[i].select < Sel::KcacheBank0)
                                    uses(instruction.source[i].select, instruction.source[i].relative);
                        }
                    for (const TexInstruction& fetch : flow.fetches)
                    {
                        uses(fetch.source, fetch.sourceRelative);
                        uses(fetch.destination, fetch.destinationRelative);
                    }
                    if (flow.op == Cf::Export || flow.op == Cf::ExportDone)
                        uses(flow.exportRegister + std::max(flow.exportCount, 1u) - 1, false);
                }
            }

            std::string Register(uint32_t number) const
            {
                return m_indexed ? "r[" + std::to_string(number) + "]" : "r" + std::to_string(number);
            }

            std::string Address(uint32_t number, uint32_t indexMode, uint32_t count) const
            {
                if (indexMode > 3)
                    throw std::runtime_error("an operand indexed by a loop counter");
                return "clamp(" + std::to_string(number) + " + a." + Channels[indexMode] + ", 0, " +
                       std::to_string(count - 1) + ")";
            }

            std::string RegisterOf(uint32_t number, bool relative, uint32_t indexMode) const
            {
                return relative ? "r[" + Address(number, indexMode, m_registerCount) + "]" : Register(number);
            }

            void Interface()
            {
                m_text += Pixel() ? "\nstruct Interpolators\n{\n" : "\nstruct VertexShaderInput\n{\n";
                if (Pixel())
                {
                    Parameter("i", "");
                    m_text += "};\nstruct PixelShaderOutput\n{\n";
                    PixelOutputs();
                }
                else
                {
                    const uint32_t count = std::min(m_registers[16], 32u);
                    for (uint32_t i = 0; i < count; i++)
                    {
                        const uint32_t semantic = m_registers[17 + i];
                        if (semantic > 0x15) // locations 10 to 31
                            throw std::runtime_error("vertex input semantic " + std::to_string(semantic));
                        const std::string number = std::to_string(semantic);
                        const std::string location = std::to_string(FirstInputLocation + semantic);
                        m_text += "#ifdef __air__\n    float4 i" + number + " [[attribute(" + location + ")]];\n";
                        m_text += "#elif defined(__spirv__)\n    [[vk::location(" + location + ")]] float4 i" + number +
                                  " : ATTRIBUTE" + location + ";\n";
                        m_text += "#else\n    float4 i" + number + " : ATTRIBUTE" + location + ";\n#endif\n";
                    }
                    m_text += "};\nstruct Interpolators\n{\n";
                    Parameter("o", "precise ");
                }
                m_text += "};\n";
            }

            void Parameter(const char* prefix, const char* positionModifier)
            {
                const bool vertex = !Pixel();
                m_text += "#ifdef __air__\n";
                m_text +=
                    std::string("    float4 ") + prefix + "Pos [[position]]" + (vertex ? " [[invariant]]" : "") + ";\n";
                for (uint32_t i = 0; i < std::size(Parameters); i++)
                    m_text +=
                        std::string("    float4 ") + prefix + std::to_string(i) + " [[user(" + Parameters[i] + ")]];\n";
                m_text += "#else\n";
                m_text += std::string("    ") + positionModifier + "float4 " + prefix + "Pos : SV_Position;\n";
                for (uint32_t i = 0; i < std::size(Parameters); i++)
                    m_text += std::string("    float4 ") + prefix + std::to_string(i) + " : " + Parameters[i] + ";\n";
                m_text += "#endif\n";
            }

            void PixelOutputs()
            {
                for (const ControlFlow& flow : m_program.flow)
                {
                    if ((flow.op != Cf::Export && flow.op != Cf::ExportDone) || flow.exportType != 0)
                        continue;
                    if (flow.exportBase == DepthExport)
                    {
                        m_writesDepth = true;
                        continue;
                    }
                    for (uint32_t i = 0; i < flow.exportCount; i++)
                    {
                        if (flow.exportBase + i > 7)
                            throw std::runtime_error("pixel export " + std::to_string(flow.exportBase + i));
                        m_colours |= 1u << (flow.exportBase + i);
                    }
                }
                for (uint32_t i = 0; i < 8; i++)
                    if (m_colours >> i & 1)
                    {
                        const std::string number = std::to_string(i);
                        m_text += "#ifdef __air__\n    float4 oC" + number + " [[color(" + number + ")]];\n";
                        m_text += "#else\n    float4 oC" + number + " : SV_Target" + number + ";\n#endif\n";
                    }
                if (m_writesDepth)
                    m_text += "#ifdef __air__\n    float oDepth [[depth(any)]];\n#else\n    float oDepth : "
                              "SV_Depth;\n#endif\n";
                if (m_colours == 0 && !m_writesDepth)
                    throw std::runtime_error("a pixel shader without an output");
            }

            void Inputs()
            {
                if (Pixel())
                    m_text += R"(
#ifdef __air__
[[fragment]]
#elif !defined(__spirv__)
[shader("pixel")]
#endif
PixelShaderOutput shaderMain(
#ifdef __air__
    Interpolators input [[stage_in]],
    bool iFace [[front_facing]],
    constant Texture2DDescriptorHeap* g_Texture2DDescriptorHeap [[buffer(0)]],
    constant Texture3DDescriptorHeap* g_Texture3DDescriptorHeap [[buffer(1)]],
    constant TextureCubeDescriptorHeap* g_TextureCubeDescriptorHeap [[buffer(2)]],
    constant SamplerDescriptorHeap* g_SamplerDescriptorHeap [[buffer(3)]],
    constant PushConstants& g_PushConstants [[buffer(8)]]
#else
    Interpolators input,
    in bool iFace : SV_IsFrontFace
#endif
)
{
)";
                else
                    m_text += R"(
#ifdef __air__
[[vertex]]
#elif !defined(__spirv__)
[shader("vertex")]
#endif
Interpolators shaderMain(
#ifdef __air__
    constant PushConstants& g_PushConstants [[buffer(8)]],
    VertexShaderInput input [[stage_in]],
    uint iVertexId [[vertex_id]]
#else
    VertexShaderInput input,
    in uint iVertexId : SV_VertexID
#endif
)
{
)";
                const char* output = Pixel() ? "PixelShaderOutput" : "Interpolators";
                m_text += "#ifdef __air__\n";
                Line("%s output = %s{};", output, output);
                m_text += "#else\n";
                Line("%s output = (%s)0;", output, output);
                m_text += "#endif\n";
                if (m_indexed)
                {
                    Line("float4 r[%u];", m_registerCount);
                    Line("for (int n = 0; n < %u; n++)", m_registerCount);
                    Line("    r[n] = float4(0.0f, 0.0f, 0.0f, 0.0f);");
                }
                else
                    for (uint32_t i = 0; i < m_registerCount; i++)
                        if (m_used[i])
                            Line("float4 r%u = float4(0.0f, 0.0f, 0.0f, 0.0f);", i);
                Line("int4 a = int4(0, 0, 0, 0);");
                if (Pixel())
                    PixelInputs();
                else
                    VertexInputs();
            }

            void VertexInputs()
            {
                Line("%s.x = asfloat(iVertexId);", Register(0).c_str());
                const uint32_t count = std::min(m_registers[16], 32u);
                if (count + 1 > m_registerCount)
                    throw std::runtime_error("more vertex inputs than registers");
                if (count != 0)
                    Line("uint integers = g_SwappedTexcoords;");
                for (uint32_t i = 0; i < count; i++)
                {
                    const uint32_t semantic = m_registers[17 + i];
                    const std::string to = Register(i + 1);
                    Line("%s = input.i%u;", to.c_str(), semantic);
                    Line("if ((integers >> %u) & 1u)", semantic);
                    Line("    %s = asfloat(int4(input.i%u));", to.c_str(), semantic);
                }
                // The value of a parameter this shader leaves out and a pixel shader reads (SPI_PS_INPUT_CNTL: default
                // 1).
                for (uint32_t i = 0; i < std::size(Parameters); i++)
                    Line("output.o%u = float4(0.0f, 0.0f, 0.0f, 1.0f);", i);
            }

            void PixelInputs()
            {
                Line("bool killed = false;");
                const uint32_t control = m_registers[2], faceControl = m_registers[3];
                const uint32_t count = std::min(m_registers[4], 32u);
                const bool position = control >> 8 & 1, face = faceControl >> 8 & 1;
                const uint32_t positionRegister = control >> 10 & 31, faceRegister = faceControl >> 12 & 31;
                if (std::max({ count, position ? positionRegister + 1 : 0, face ? faceRegister + 1 : 0 }) >
                    m_registerCount)
                    throw std::runtime_error("more pixel inputs than registers");
                for (uint32_t i = 0; i < count; i++)
                {
                    // The position and the face have a line in the table too, whose semantic names no parameter.
                    if ((position && i == positionRegister) || (face && i == faceRegister))
                        continue;
                    const uint32_t input = m_registers[5 + i], number = ParameterOf(input & 0xFF);
                    if (number >= std::size(Parameters))
                        throw std::runtime_error("pixel input semantic " + std::to_string(input & 0xFF));
                    if ((input & ~0x3FFu) != 0)
                        throw std::runtime_error("pixel input control " + std::to_string(input));
                    Line("%s = input.i%u;", Register(i).c_str(), number);
                }
                if (position)
                {
                    const std::string to = Register(positionRegister);
                    Line("%s = float4(input.iPos.xy / g_ResolutionScale, input.iPos.zw);", to.c_str());
                    m_text += "#if defined(__spirv__) || defined(__air__)\n"; // they give 1 / w
                    Line("%s.w = 1.0f / input.iPos.w;", to.c_str());
                    m_text += "#endif\n";
                }
                if (face)
                {
                    if (faceControl >> 11 & 1)
                        throw std::runtime_error("the front face as bits");
                    Line("%s.%c = iFace ? 1.0f : -1.0f;", Register(faceRegister).c_str(),
                        Channels[faceControl >> 9 & 3]);
                }
            }

            // ---- Control flow ----

            void Open(char kind) { m_blocks.push_back(kind); }

            void Close(uint32_t count)
            {
                for (; count > 0; count--)
                {
                    if (m_blocks.empty() || m_blocks.back() != 'i')
                        throw std::runtime_error("a pop without its branch");
                    m_blocks.pop_back();
                    Line("}");
                }
            }

            void Else()
            {
                if (m_blocks.empty() || m_blocks.back() != 'i')
                    throw std::runtime_error("an else without its branch");
                m_blocks.pop_back();
                Line("}");
                Line("else");
                Line("{");
                Open('i');
            }

            void Flow(const ControlFlow& flow)
            {
                if (flow.condition != 0)
                    throw std::runtime_error("a condition read from a constant in " + FlowName(flow.op));
                switch (flow.op)
                {
                case Cf::Nop:
                case Cf::CallFs: // the vertex inputs: Inputs
                case Cf::Jump:   // over a branch no pixel takes: the branch's own condition does it
                    return;
                case Cf::Tex:
                    for (const TexInstruction& fetch : flow.fetches)
                        Fetch(fetch);
                    return;
                case Cf::Else: return Else();
                case Cf::Pop: return Close(flow.popCount);
                case Cf::LoopStartDx10:
                    // shortcut: ends after 4096 turns so that a NaN cannot hang the GPU, more if a game's loop needs
                    // them.
                    Line("for (int loop%zu = 0; loop%zu < 4096; loop%zu++)", m_blocks.size(), m_blocks.size(),
                        m_blocks.size());
                    Line("{");
                    return Open('l');
                case Cf::LoopEnd:
                    if (m_blocks.empty() || m_blocks.back() != 'l')
                        throw std::runtime_error("the end of a loop without its start");
                    m_blocks.pop_back();
                    return Line("}");
                case Cf::Export:
                case Cf::ExportDone: return Export(flow);
                case Cf::Alu:
                case Cf::AluPushBefore:
                case Cf::AluPopAfter:
                case Cf::AluPop2After:
                case Cf::AluBreak:
                case Cf::AluElseAfter: return Alu(flow);
                default: throw std::runtime_error("control flow " + FlowName(flow.op));
                }
            }

            void Export(const ControlFlow& flow)
            {
                if (flow.exportRelative)
                    throw std::runtime_error("an indexed export");
                for (uint32_t i = 0; i < flow.exportCount; i++)
                {
                    const uint32_t target = flow.exportBase + i;
                    const std::string from = Register(flow.exportRegister + i);
                    std::string to;
                    if (Pixel() && flow.exportType == 0)
                        to = target == DepthExport ? "output.oDepth" : "output.oC" + std::to_string(target);
                    else if (!Pixel() && flow.exportType == 1 && target == PositionExport)
                        to = "output.oPos";
                    else if (!Pixel() && flow.exportType == 2 && target < 40)
                    {
                        const uint32_t semantic = m_registers[4 + target / 4] >> target % 4 * 8 & 0xFF;
                        if (semantic == 0xFF)
                            continue; // no pixel shader can name it
                        if (ParameterOf(semantic) >= std::size(Parameters))
                            throw std::runtime_error("vertex output semantic " + std::to_string(semantic));
                        to = "output.o" + std::to_string(ParameterOf(semantic));
                    }
                    else
                        throw std::runtime_error(
                            "export " + std::to_string(flow.exportType) + ":" + std::to_string(target));
                    if (to == "output.oDepth")
                    {
                        Line("%s = %s;", to.c_str(), Selected(from, flow.exportSelect[0]).c_str());
                        continue;
                    }
                    for (uint32_t channel = 0; channel < 4; channel++)
                        if (flow.exportSelect[channel] < 7)
                            Line("%s.%c = %s;", to.c_str(), Channels[channel],
                                Selected(from, flow.exportSelect[channel]).c_str());
                }
            }

            // A component of an export or of a fetch: 0-3 a channel, 4: 0, 5: 1.
            static std::string Selected(const std::string& from, uint32_t select)
            {
                if (select < 4)
                    return from + "." + Channels[select];
                if (select > 5)
                    throw std::runtime_error("component select " + std::to_string(select));
                return select == 4 ? "0.0f" : "1.0f";
            }

            // The last arguments of a fetch some texels away; empty for none.
            static std::string Offset(const TexInstruction& fetch)
            {
                const float x = fetch.offset[0], y = fetch.offset[1];
                if (x == 0.0f && y == 0.0f && fetch.offset[2] == 0.0f)
                    return {};
                if (x != std::floor(x) || y != std::floor(y) || fetch.offset[2] != 0.0f)
                    throw std::runtime_error("a fetch half a texel away");
                return ", " + std::to_string(int(x)) + ", " + std::to_string(int(y));
            }

            void Fetch(const TexInstruction& fetch)
            {
                if (!Pixel())
                    throw std::runtime_error(
                        "a texture fetch in a vertex shader"); // the shared constants have 4 for them
                if (fetch.sourceRelative || fetch.destinationRelative)
                    throw std::runtime_error("an indexed fetch");
                if (fetch.resource > 15 || fetch.sampler != fetch.resource)
                    throw std::runtime_error(
                        "texture " + std::to_string(fetch.resource) + " with sampler " + std::to_string(fetch.sampler));
                const std::string from = Register(fetch.source);
                const std::string name = "f" + std::to_string(m_temporaries++);
                std::string at[4];
                for (uint32_t i = 0; i < 4; i++)
                    at[i] = fetch.sourceSelect[i] == 7 ? "0.0f" : Selected(from, fetch.sourceSelect[i]);
                const std::string at2 = "float2(" + at[0] + ", " + at[1] + ")";
                if (fetch.op == Tex::GetGradientsH || fetch.op == Tex::GetGradientsV)
                    Line("float4 %s = %s(float4(%s, %s, %s, %s));", name.c_str(),
                        fetch.op == Tex::GetGradientsH ? "ddx" : "ddy", at[0].c_str(), at[1].c_str(), at[2].c_str(),
                        at[3].c_str());
                else
                {
                    if (!std::all_of(
                            std::begin(fetch.normalized), std::end(fetch.normalized), [](bool on) { return on; }))
                        throw std::runtime_error("a fetch in texels");
                    const bool cube = (fetch.op & ~3u) == Tex::Sample && IsCube(fetch);
                    // shortcut: an offset counts the host's texels, right for an edge filter's neighbours, not for a
                    // game that reads a table of a scaled target by it.
                    const std::string by = Offset(fetch);
                    if (cube && !by.empty())
                        throw std::runtime_error("a cube map's fetch with an offset");
                    if (fetch.op == Tex::Fetch4) // the hardware's order of the four texels, then the instruction's
                        Line("float4 %s = GATHER%s(%u, %s%s).zxyw;", name.c_str(), by.empty() ? "" : "_BY",
                            fetch.resource, at2.c_str(), by.c_str());
                    else if ((fetch.op & ~3u) == Tex::Sample)
                    {
                        const std::string where =
                            cube ? "cubeDirection(float3(" + at[0] + ", " + at[1] + ", " + at[2] + "))" : at2;
                        // The macro's name goes on, or its first argument is the kind of texture.
                        const char* texture = !by.empty() ? "_BY(" : cube ? "(TEXTURE_CUBE, " : "(TEXTURE_2D, ";
                        const uint32_t mode = fetch.op & 3;
                        if (mode == Tex::LodGiven || mode == Tex::LodZero)
                            Line("float4 %s = SAMPLE_LEVEL%s%u, %s, %s%s);", name.c_str(), texture, fetch.resource,
                                where.c_str(), mode == Tex::LodZero ? "0.0f" : at[3].c_str(), by.c_str());
                        else
                            Line("float4 %s = SAMPLE_BIAS%s%u, %s, g_MipBias + %ff%s);", name.c_str(), texture,
                                fetch.resource, where.c_str(), double(fetch.lodBias), by.c_str());
                        if (mode == Tex::LodBias)
                            throw std::runtime_error("a fetch with a computed bias");
                    }
                    else
                        throw std::runtime_error("fetch " + TexName(fetch.op));
                }
                const std::string to = Register(fetch.destination);
                for (uint32_t channel = 0; channel < 4; channel++)
                    if (fetch.destinationSelect[channel] < 7)
                        Line("%s.%c = %s;", to.c_str(), Channels[channel],
                            Selected(name, fetch.destinationSelect[channel]).c_str());
            }

            // ---- ALU ----

            void Alu(const ControlFlow& flow)
            {
                std::fill(std::begin(m_previous), std::end(m_previous), std::string());
                m_predicate.clear();
                for (size_t i = 0; i < flow.groups.size(); i++)
                {
                    Group(flow.groups[i]);
                    // The instructions after it would run for the pixels it keeps only.
                    if (!m_predicate.empty() && i + 1 != flow.groups.size())
                        throw std::runtime_error("a predicate set before the end of its clause");
                }
                const bool conditional = flow.op == Cf::AluPushBefore || flow.op == Cf::AluBreak;
                if (conditional == m_predicate.empty())
                    throw std::runtime_error("the predicate of " + FlowName(flow.op));
                switch (flow.op)
                {
                case Cf::AluPushBefore:
                    Line("if (%s)", m_predicate.c_str());
                    Line("{");
                    return Open('i');
                case Cf::AluBreak:
                    if (std::find(m_blocks.begin(), m_blocks.end(), 'l') == m_blocks.end())
                        throw std::runtime_error("a break outside a loop");
                    Line("if (!%s)", m_predicate.c_str());
                    return Line("    break;");
                case Cf::AluPopAfter: return Close(1);
                case Cf::AluPop2After: return Close(2);
                case Cf::AluElseAfter: return Else();
                default: return;
                }
            }

            std::string Source(const AluInstruction& instruction, uint32_t index, bool integer) const
            {
                const AluSource& source = instruction.source[index];
                const std::string channel = std::string(".") + Channels[source.channel];
                std::string text;
                if (source.select < Sel::KcacheBank0)
                    text = RegisterOf(source.select, source.relative, instruction.indexMode) + channel;
                else if (source.select >= Sel::ConstantFile)
                {
                    const uint32_t number = source.select - Sel::ConstantFile;
                    text = (Pixel() ? "PC(" : "VC(") +
                           (source.relative ? Address(number, instruction.indexMode, 256) : std::to_string(number)) +
                           ")" + channel;
                }
                else
                    switch (source.select)
                    {
                    case Sel::Zero: text = "0.0f"; break;
                    case Sel::One: text = "1.0f"; break;
                    case Sel::OneInt: text = "asfloat(1u)"; break;
                    case Sel::MinusOneInt: text = "asfloat(0xFFFFFFFFu)"; break;
                    case Sel::Half: text = "0.5f"; break;
                    case Sel::Literal: text = "asfloat(" + std::to_string(source.literal) + "u)"; break;
                    case Sel::PreviousVector: text = m_previous[source.channel]; break;
                    case Sel::PreviousScalar: text = m_previous[4]; break;
                    default: throw std::runtime_error("ALU source " + std::to_string(source.select));
                    }
                if (text.empty())
                    throw std::runtime_error("the result of a group that does not exist");
                if (integer)
                {
                    if (source.negate || source.absolute)
                        throw std::runtime_error("a sign modifier on an integer operand");
                    return "asint(" + text + ")";
                }
                if (source.absolute)
                    text = "abs(" + text + ")";
                return source.negate ? "(-" + text + ")" : text;
            }

            // Every operand of a group is read before any result is written: results go to variables of their own,
            // which are also what the next group reads as PV and PS.
            void Group(const AluGroup& group)
            {
                const std::string prefix = "t" + std::to_string(m_temporaries++);
                std::string results[5];
                const AluInstruction* slots[5] = {};
                for (const AluInstruction& instruction : group)
                    slots[instruction.slot] = &instruction;
                const AluInstruction* reduction = nullptr;
                for (uint32_t slot = 0; slot < 4; slot++)
                    if (slots[slot] != nullptr && IsReduction(slots[slot]->op))
                        reduction = slots[slot];
                if (reduction != nullptr)
                    Reduce(prefix, slots, reduction->op, results);
                std::string written;
                for (const AluInstruction& instruction : group)
                {
                    if (instruction.predicateSelect != 0)
                        throw std::runtime_error("a predicated instruction");
                    if (instruction.op == Op::Nop || IsReduction(instruction.op))
                        continue;
                    results[instruction.slot] = prefix + "xyzwt"[instruction.slot];
                    Instruction(instruction, results[instruction.slot]);
                }
                for (const AluInstruction& instruction : group)
                {
                    if (instruction.op == Op::Mova || instruction.op == Op::MovaFloor || instruction.op == Op::MovaInt)
                        Line("a.%c = asint(%s);", Channels[instruction.destinationChannel],
                            results[instruction.slot].c_str());
                    else if (instruction.write && instruction.op != Op::Nop)
                        Line("%s.%c = %s;",
                            RegisterOf(instruction.destination, instruction.destinationRelative, instruction.indexMode)
                                .c_str(),
                            Channels[instruction.destinationChannel], results[instruction.slot].c_str());
                }
                for (uint32_t slot = 0; slot < 5; slot++)
                    if (!results[slot].empty())
                        m_previous[slot] = results[slot];
            }

            void Reduce(const std::string& prefix, const AluInstruction* const (&slots)[5], uint32_t op,
                std::string (&results)[5])
            {
                std::string first[4], second[4];
                for (uint32_t slot = 0; slot < 4; slot++)
                {
                    if (slots[slot] == nullptr || slots[slot]->op != op)
                        throw std::runtime_error("a reduction without its four instructions");
                    first[slot] = Source(*slots[slot], 0, false);
                    if (slots[slot]->sourceCount > 1)
                        second[slot] = Source(*slots[slot], 1, false);
                }
                auto four = [](const std::string(&of)[4]) {
                    return "float4(" + of[0] + ", " + of[1] + ", " + of[2] + ", " + of[3] + ")";
                };
                if (op == Op::Cube) // its operands are the direction's zzxy and yxzz
                {
                    Line("float4 %s = cubeFace(float3(%s, %s, %s));", prefix.c_str(), first[2].c_str(),
                        first[3].c_str(), first[0].c_str());
                    for (uint32_t slot = 0; slot < 4; slot++)
                    {
                        if (slots[slot]->outputModifier != 0 || slots[slot]->clamp)
                            throw std::runtime_error("CUBE with an output modifier");
                        results[slot] = prefix + "." + Channels[slot];
                    }
                    return;
                }
                const std::string value = op == Op::Max4 ? "max(max(" + first[0] + ", " + first[1] + "), max(" +
                                                               first[2] + ", " + first[3] + "))"
                                                         : "dot(" + four(first) + ", " + four(second) + ")";
                Line("float %s = %s;", prefix.c_str(), Modified(*slots[0], value).c_str());
                for (std::string* result = results; result != results + 4; result++)
                    *result = prefix;
            }

            static std::string Modified(const AluInstruction& instruction, std::string value)
            {
                constexpr const char* Scales[] = { "", " * 2.0f", " * 4.0f", " * 0.5f" };
                if (instruction.outputModifier != 0)
                    value = "(" + value + ")" + Scales[instruction.outputModifier];
                return instruction.clamp ? "saturate(" + value + ")" : value;
            }

            void Instruction(const AluInstruction& instruction, const std::string& result)
            {
                const uint32_t op = instruction.op;
                std::string s[3];
                for (uint32_t i = 0; i < instruction.sourceCount; i++)
                {
                    // The integer conditional moves test an integer and move any value.
                    const bool integer = ReadsIntegers(op) || (op >= Op::CndeInt && op <= Op::CndgeInt && i == 0);
                    s[i] = Source(instruction, i, integer);
                }
                if (IsPredicateSet(op) || IsKill(op))
                    return Test(instruction, s, result);

                std::string value;
                bool isFloat = true; // the output modifiers and the clamp are for floats
                auto compare = [&](const char* with, const char* yes, const char* no) {
                    return "(" + s[0] + " " + with + " " + s[1] + " ? " + yes + " : " + no + ")";
                };
                auto mask = [&](const char* with) {
                    isFloat = false;
                    return "asfloat" + compare(with, "0xFFFFFFFFu", "0u");
                };
                auto bits = [&](const std::string& expression) {
                    isFloat = false;
                    return "asfloat(" + expression + ")";
                };
                auto choose = [&](const char* with, const char* zero) {
                    return "(" + s[0] + " " + with + " " + zero + " ? " + s[1] + " : " + s[2] + ")";
                };
                auto unsignedOf = [](const std::string& text) { return "uint(" + text + ")"; };

                switch (op)
                {
                case Op::Add: value = s[0] + " + " + s[1]; break;
                case Op::Mul:
                case Op::MulIeee: value = s[0] + " * " + s[1]; break;
                case Op::Max:
                case Op::MaxDx10: value = "max(" + s[0] + ", " + s[1] + ")"; break;
                case Op::Min:
                case Op::MinDx10: value = "min(" + s[0] + ", " + s[1] + ")"; break;
                case Op::Sete: value = compare("==", "1.0f", "0.0f"); break;
                case Op::Setgt: value = compare(">", "1.0f", "0.0f"); break;
                case Op::Setge: value = compare(">=", "1.0f", "0.0f"); break;
                case Op::Setne: value = compare("!=", "1.0f", "0.0f"); break;
                case Op::SeteDx10:
                case Op::SeteInt: value = mask("=="); break;
                case Op::SetgtDx10:
                case Op::SetgtInt: value = mask(">"); break;
                case Op::SetgeDx10:
                case Op::SetgeInt: value = mask(">="); break;
                case Op::SetneDx10:
                case Op::SetneInt: value = mask("!="); break;
                case Op::Fract: value = "frac(" + s[0] + ")"; break;
                case Op::Trunc: value = "trunc(" + s[0] + ")"; break;
                case Op::Ceil: value = "ceil(" + s[0] + ")"; break;
                case Op::Rndne: value = "round(" + s[0] + ")"; break;
                case Op::Floor: value = "floor(" + s[0] + ")"; break;
                case Op::Mov: value = s[0]; break;
                case Op::Mova: value = bits("addressOf(floor(" + s[0] + " + 0.5f))"); break;
                case Op::MovaFloor: value = bits("addressOf(floor(" + s[0] + "))"); break;
                case Op::MovaInt: value = bits("clamp(" + s[0] + ", -256, 255)"); break;
                case Op::AndInt: value = bits(s[0] + " & " + s[1]); break;
                case Op::OrInt: value = bits(s[0] + " | " + s[1]); break;
                case Op::XorInt: value = bits(s[0] + " ^ " + s[1]); break;
                case Op::NotInt: value = bits("~" + s[0]); break;
                case Op::AddInt: value = bits(s[0] + " + " + s[1]); break;
                case Op::SubInt: value = bits(s[0] + " - " + s[1]); break;
                case Op::MaxInt: value = bits("max(" + s[0] + ", " + s[1] + ")"); break;
                case Op::MinInt: value = bits("min(" + s[0] + ", " + s[1] + ")"); break;
                case Op::ExpIeee: value = "expBase2(" + s[0] + ")"; break;
                case Op::LogClamped:
                case Op::LogIeee: value = "logBase2(" + s[0] + ")"; break;
                case Op::RecipClamped:
                case Op::RecipIeee: value = "recip(" + s[0] + ")"; break;
                case Op::RecipFf: value = "recipOrZero(" + s[0] + ")"; break;
                case Op::RecipsqrtClamped:
                case Op::RecipsqrtIeee: value = "recipSqrt(" + s[0] + ")"; break;
                case Op::RecipsqrtFf: value = "recipSqrtOrZero(" + s[0] + ")"; break;
                case Op::SqrtIeee: value = "sqrt(" + s[0] + ")"; break;
                case Op::FltToInt: value = bits("int(" + s[0] + ")"); break;
                case Op::IntToFlt: value = "float(" + s[0] + ")"; break;
                case Op::UintToFlt: value = "float(" + unsignedOf(s[0]) + ")"; break;
                case Op::Sin: value = "sin(" + s[0] + " * 6.283185307f)"; break; // the operand is in turns
                case Op::Cos: value = "cos(" + s[0] + " * 6.283185307f)"; break;
                case Op::AshrInt: value = bits(s[0] + " >> (" + s[1] + " & 31)"); break;
                case Op::LshrInt: value = bits(unsignedOf(s[0]) + " >> (" + unsignedOf(s[1]) + " & 31u)"); break;
                case Op::LshlInt: value = bits(s[0] + " << (" + s[1] + " & 31)"); break;
                case Op::MulloInt:
                case Op::MulloUint: value = bits(s[0] + " * " + s[1]); break;
                case Op::Muladd:
                case Op::MuladdIeee: value = s[0] + " * " + s[1] + " + " + s[2]; break;
                case Op::MuladdM2:
                case Op::MuladdIeeeM2: value = "(" + s[0] + " * " + s[1] + " + " + s[2] + ") * 2.0f"; break;
                case Op::MuladdM4:
                case Op::MuladdIeeeM4: value = "(" + s[0] + " * " + s[1] + " + " + s[2] + ") * 4.0f"; break;
                case Op::MuladdD2:
                case Op::MuladdIeeeD2: value = "(" + s[0] + " * " + s[1] + " + " + s[2] + ") * 0.5f"; break;
                case Op::Cnde: value = choose("==", "0.0f"); break;
                case Op::Cndgt: value = choose(">", "0.0f"); break;
                case Op::Cndge: value = choose(">=", "0.0f"); break;
                case Op::CndeInt: value = choose("==", "0"); break;
                case Op::CndgtInt: value = choose(">", "0"); break;
                case Op::CndgeInt: value = choose(">=", "0"); break;
                default: throw std::runtime_error("ALU operation " + AluName(op));
                }
                if (!isFloat && (instruction.outputModifier != 0 || instruction.clamp))
                    throw std::runtime_error("an output modifier on the integer operation " + AluName(op));
                Line("float %s = %s;", result.c_str(), Modified(instruction, value).c_str());
            }

            // The predicate sets give 0 when they pass and 1 when they fail, the kills the other way round.
            void Test(const AluInstruction& instruction, const std::string (&s)[3], const std::string& result)
            {
                const char* with;
                switch (instruction.op)
                {
                case Op::PredSete:
                case Op::PredSeteInt:
                case Op::Kille:
                case Op::KilleInt: with = "=="; break;
                case Op::PredSetgt:
                case Op::PredSetgtInt:
                case Op::Killgt:
                case Op::KillgtInt: with = ">"; break;
                case Op::PredSetge:
                case Op::PredSetgeInt:
                case Op::Killge:
                case Op::KillgeInt: with = ">="; break;
                case Op::PredSetne:
                case Op::PredSetneInt:
                case Op::Killne:
                case Op::KillneInt: with = "!="; break;
                default: throw std::runtime_error("ALU operation " + AluName(instruction.op));
                }
                if (instruction.clamp || instruction.outputModifier != 0)
                    throw std::runtime_error("an output modifier on the test " + AluName(instruction.op));
                const std::string name = "p" + result;
                Line("bool %s = %s %s %s;", name.c_str(), s[0].c_str(), with, s[1].c_str());
                if (IsKill(instruction.op))
                {
                    if (!Pixel())
                        throw std::runtime_error("a kill in a vertex shader");
                    Line("killed = killed || %s;", name.c_str());
                    Line("float %s = %s ? 1.0f : 0.0f;", result.c_str(), name.c_str());
                    return;
                }
                if (!instruction.updateExecuteMask || !m_predicate.empty())
                    throw std::runtime_error("a predicate that selects no pixels, or a second one");
                m_predicate = name;
                Line("float %s = %s ? 0.0f : 1.0f;", result.c_str(), name.c_str());
            }

            void Outputs()
            {
                if (Pixel())
                {
                    const bool kills =
                        std::any_of(m_program.flow.begin(), m_program.flow.end(), [](const ControlFlow& flow) {
                            return std::any_of(flow.groups.begin(), flow.groups.end(), [](const AluGroup& group) {
                                return std::any_of(group.begin(), group.end(),
                                    [](const AluInstruction& one) { return IsKill(one.op); });
                            });
                        });
                    if (kills)
                    {
                        Line("if (killed)");
                        Line("    DISCARD;");
                    }
                    if (m_colours & 1)
                    {
                        m_specConstants |= AlphaTestConstant;
                        Line("if ((g_SpecConstants() & SPEC_CONSTANT_ALPHA_TEST) != 0)");
                        Line("{");
                        Line("    if (!alphaPasses(output.oC0.w, g_AlphaThreshold, g_Booleans >> 16))");
                        Line("        DISCARD;");
                        Line("}");
                    }
                    return;
                }
                Line("if ((g_Booleans & 1u) != 0u)");
                Line("    output.oPos.z = (output.oPos.z + output.oPos.w) * 0.5f;");
                Line("output.oPos.xy = output.oPos.xy * g_PositionScale + g_HalfPixelOffset * output.oPos.w;");
                Line("output.oPos = snapToEdge(output.oPos, g_EdgeSnap);");
            }

            const Stage m_stage;
            const Program& m_program;
            const std::span<const uint32_t> m_registers;
            std::string m_text;
            std::string m_blocks; // the open ones: 'i' a branch, 'l' a loop
            std::string m_previous[5]; // PV.xyzw and PS
            std::string m_predicate; // the clause's, once set
            std::vector<bool> m_used; // the registers named: the shader's own, and the clauses' temporaries (R120-R127)
            uint32_t m_registerCount = 0;
            uint32_t m_temporaries = 0;
            uint32_t m_colours = 0; // the colour outputs written
            uint32_t m_specConstants = 0;
            bool m_indexed = false, m_writesDepth = false;
        };
    }

    Translation Translate(Stage stage, const Program& program, std::span<const uint32_t> registers)
    {
        try
        {
            return Translator(stage, program, registers).Run();
        }
        catch (const std::exception& exception)
        {
            return { {}, 0, exception.what() };
        }
    }
}
