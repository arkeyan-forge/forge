#include "wiiu/guest.h"
#include "wiiu/gx2/state.h"
#include "wiiu/latte/linked_hash.h"
#include "wiiu/latte/translate.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

using namespace wiiu;
using namespace wiiu::gx2;

namespace
{
    // A command's largest: every uniform register at once, or the rectangles of a surface copy.
    constexpr uint32_t MaxWords = 1 + 1024;
    constexpr uint32_t MaxCopyRects = 128;

    // Executed now, or written into the display list this thread records. words[0] is the header.
    void EmitWords(const uint32_t* words)
    {
        if (t_recorder.Active())
        {
            t_recorder.Write(words, 1 + WordsOf(words[0]));
            return;
        }
        const auto lock = Lock();
        Execute(words[0], words + 1);
    }

    template <typename... Words>
    void Emit(Op op, uint32_t extra, Words... words)
    {
        const uint32_t list[] = { Header(op, extra, sizeof...(words)), uint32_t(words)... };
        EmitWords(list);
    }

    uint32_t Bits(const PPCRegister& f) { return std::bit_cast<uint32_t>(float(f.f64)); }

    void EmitUniforms(Op op, uint32_t first, uint32_t count, uint32_t address)
    {
        uint32_t words[1 + MaxWords];
        if (count > 1024)
        {
            fprintf(stderr, "[wiiu] gx2: %u uniform words at once: cut to 1024\n", count);
            count = 1024;
        }
        words[0] = Header(op, 0, 1 + count);
        words[1] = first;
        memcpy(words + 2, g_memory.Translate(address), size_t(count) * 4);
        EmitWords(words);
    }

    // A list in the console's own format, as commands of ours; false when the list is not one.
    bool EmitHardwareList(uint32_t address, uint32_t bytes)
    {
        uint32_t depthScale = 0;
        return ForEachRegister(
            static_cast<const uint8_t*>(g_memory.Translate(address)), bytes, [&](uint32_t number, uint32_t value) {
                static std::atomic_flag logged;
                switch (number)
                {
                case hardware::DepthScale: depthScale = value; break;
                case hardware::DepthOffset: Emit(Op::DepthRange, 0, depthScale, value); break;
                case hardware::ClipControl: Emit(Op::ClipControl, 0, hardware::ClipBits(value)); break;
                default:
                    if (!logged.test_and_set())
                        fprintf(
                            stderr, "[wiiu] gx2: the GPU register %03X, written directly, is not supported\n", number);
                }
            });
    }

    uint32_t TargetNumber(uint32_t address, bool depth)
    {
        if (address == 0)
            return 0;
        return TheTables().targets.Add({ surface::Read(address), g_memory.Read<uint32_t>(address + 0x74),
            g_memory.Read<uint32_t>(address + 0x78), g_memory.Read<uint32_t>(address + 0x7C), depth ? 1u : 0u });
    }

    uint32_t SurfaceNumber(uint32_t address, uint32_t mip, uint32_t slice)
    {
        return TheTables().targets.Add({ surface::Read(address), mip, slice, 1, 0 });
    }

    uint32_t TextureNumber(uint32_t address)
    {
        return address != 0 ? TheTables().textures.Add(surface::ReadTexture(address)) : 0;
    }

    // Hashed at every call: a program is a few kilobytes, and its memory may hold another one later.
    uint32_t ShaderNumber(uint32_t address, bool pixel)
    {
        if (address == 0)
            return 0;
        const auto word = [&](uint32_t offset) { return g_memory.Read<uint32_t>(address + offset); };
        ShaderInfo info{};
        info.bytes = word(pixel ? 0xA4 : 0xD0);
        info.address = word(pixel ? 0xA8 : 0xD4);
        if (info.bytes == 0 || info.address == 0)
            return 0;
        const uint64_t hash = XXH3_64bits(g_memory.Translate(info.address), info.bytes);
        info.hashLow = uint32_t(hash);
        info.hashHigh = uint32_t(hash >> 32);
        uint32_t registers[latte::VertexRegisterCount];
        const uint32_t registerCount = pixel ? latte::PixelRegisterCount : latte::VertexRegisterCount;
        for (uint32_t i = 0; i < registerCount; i++)
            registers[i] = word(i * 4);
        const uint64_t linked = latte::LinkedHash(hash, { registers, registerCount });
        info.linkedLow = uint32_t(linked);
        info.linkedHigh = uint32_t(linked >> 32);
        if (pixel)
        {
            info.outputs = word(37 * 4);
            info.control = word(39 * 4);
        }
        else
        {
            // The registers' semantic table: the locations the program reads (the attribVars list may be stripped).
            const uint32_t count = std::min(word(16 * 4), 32u);
            for (uint32_t i = 0; i < count; i++)
                if (const uint32_t location = word((17 + i) * 4); location < MaxLocations)
                    info.attributes |= 1u << location;
        }
        return TheTables().shaders.Add(info);
    }

    void EmitSampler(Op op, uint32_t address, uint32_t unit)
    {
        Emit(op, unit, g_memory.Read<uint32_t>(address), g_memory.Read<uint32_t>(address + 4),
            g_memory.Read<uint32_t>(address + 8));
    }

    void SetSamplerBits(uint32_t sampler, uint32_t at, uint32_t bits, uint32_t value)
    {
        g_memory.Write<uint32_t>(sampler, samplerbits::Set(g_memory.Read<uint32_t>(sampler), at, bits, value));
    }

    // GX2InitFetchShaderEx leaves the attribute list's number in the register word of the structure.
    constexpr uint32_t FetchShaderNumber = 4;
    // The size of the console's program for `count` attributes: its control flow, then 16 bytes a fetch.
    constexpr uint32_t FetchShaderBytes(uint32_t count) { return 32 + ((count * 16 + 31) & ~31u); }
}

// --- Life -----------------------------------------------------------------------------------------------------------

WIIU_EXPORT(GX2Init) {}
WIIU_EXPORT(GX2Shutdown) {}
WIIU_EXPORT(GX2TempGetGPUVersion) { Return(ctx, 2); }

// --- Display lists and contexts ---------------------------------------------------------------------------------------

WIIU_EXPORT(GX2BeginDisplayListEx)
{
    t_recorder.Begin(static_cast<uint8_t*>(g_memory.Translate(ctx.r3.u32)), ctx.r4.u32);
}
WIIU_EXPORT(GX2EndDisplayList) { Return(ctx, t_recorder.Active() ? t_recorder.End() : 0); }
WIIU_EXPORT(GX2GetDisplayListWriteStatus) { Return(ctx, t_recorder.Active()); }
WIIU_EXPORT(GX2DirectCallDisplayList)
{
    if (!EmitHardwareList(ctx.r3.u32, ctx.r4.u32))
        Emit(Op::CallList, 0, ctx.r3.u32, ctx.r4.u32);
}
WIIU_EXPORT(GX2CopyDisplayList)
{
    if (EmitHardwareList(ctx.r3.u32, ctx.r4.u32))
        return;
    if (t_recorder.Active())
        t_recorder.Write(static_cast<const uint32_t*>(g_memory.Translate(ctx.r3.u32)), ctx.r4.u32 / 4);
    else
        Emit(Op::CallList, 0, ctx.r3.u32, ctx.r4.u32);
}

WIIU_EXPORT(GX2SetupContextStateEx) { Emit(Op::SetupContext, 0, ctx.r3.u32); }
WIIU_EXPORT(GX2SetContextState) { Emit(Op::Context, 0, ctx.r3.u32); }
WIIU_EXPORT(GX2SetDefaultState) { Emit(Op::DefaultState, 0); }
WIIU_EXPORT(GX2Invalidate) { Emit(Op::Invalidate, 0, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }

// --- Shaders and their inputs -----------------------------------------------------------------------------------------

WIIU_EXPORT(GX2SetShaderModeEx)
{
    if (ctx.r3.u32 != 0)
        fprintf(stderr, "[wiiu] gx2: shader mode %u: only uniform registers are supported\n", ctx.r3.u32);
}
WIIU_EXPORT(GX2SetVertexShader) { Emit(Op::VertexShader, 0, ShaderNumber(ctx.r3.u32, false)); }
WIIU_EXPORT(GX2SetPixelShader) { Emit(Op::PixelShader, 0, ShaderNumber(ctx.r3.u32, true)); }
WIIU_EXPORT(GX2SetVertexUniformReg) { EmitUniforms(Op::VertexUniforms, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }
WIIU_EXPORT(GX2SetPixelUniformReg) { EmitUniforms(Op::PixelUniforms, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }
WIIU_EXPORT(GX2SetVertexUniformBlock) { Emit(Op::VertexUniformBlock, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }
WIIU_EXPORT(GX2SetPixelUniformBlock) { Emit(Op::PixelUniformBlock, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }
WIIU_EXPORT(GX2SetAttribBuffer) { Emit(Op::AttribBuffer, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32); }

WIIU_EXPORT(GX2CalcFetchShaderSizeEx) { Return(ctx, FetchShaderBytes(ctx.r3.u32)); }
WIIU_EXPORT(GX2InitFetchShaderEx)
{
    // (fetch shader, program memory, attribute count, GX2AttribStream list, tessellation type, mode)
    const uint32_t shader = ctx.r3.u32, program = ctx.r4.u32, count = ctx.r5.u32, streams = ctx.r6.u32;
    if (count > MaxAttributes)
        fprintf(stderr, "[wiiu] gx2: a fetch shader of %u attributes: cut to %u\n", count, MaxAttributes);
    if (ctx.r7.u32 != 0)
        fprintf(stderr, "[wiiu] gx2: a fetch shader for tessellation (%u) is not supported\n", ctx.r7.u32);
    FetchInfo info{};
    info.count = std::min(count, MaxAttributes);
    for (uint32_t i = 0; i < info.count; i++)
    {
        const auto word = [&](uint32_t n) { return g_memory.Read<uint32_t>(streams + i * 0x20 + n * 4); };
        info.attributes[i] = { word(0), word(1), word(2), word(3), word(4), word(5), word(6), word(7) };
    }
    const uint32_t bytes = FetchShaderBytes(count);
    memset(g_memory.Translate(program), 0, bytes);
    // type, register word, size, program, attributes, divisors
    const uint32_t words[8] = { 0, TheTables().fetchShaders.Add(info), bytes, program, count, 0, 0, 0 };
    for (uint32_t i = 0; i < 8; i++)
        g_memory.Write<uint32_t>(shader + i * 4, words[i]);
}
WIIU_EXPORT(GX2SetFetchShader)
{
    Emit(Op::FetchShader, 0, ctx.r3.u32 != 0 ? g_memory.Read<uint32_t>(ctx.r3.u32 + FetchShaderNumber) : 0);
}

// --- Textures and samplers --------------------------------------------------------------------------------------------

WIIU_EXPORT(GX2InitTextureRegs) {}
WIIU_EXPORT(GX2SetVertexTexture) { Emit(Op::VertexTexture, ctx.r4.u32, TextureNumber(ctx.r3.u32)); }
WIIU_EXPORT(GX2SetPixelTexture) { Emit(Op::PixelTexture, ctx.r4.u32, TextureNumber(ctx.r3.u32)); }
WIIU_EXPORT(GX2SetVertexSampler) { EmitSampler(Op::VertexSampler, ctx.r3.u32, ctx.r4.u32); }
WIIU_EXPORT(GX2SetPixelSampler) { EmitSampler(Op::PixelSampler, ctx.r3.u32, ctx.r4.u32); }

WIIU_EXPORT(GX2InitSampler)
{
    // (sampler, clamp, filter): one clamp and one filter for all, no mipmaps, every level allowed
    using namespace samplerbits;
    uint32_t word = 0;
    for (uint32_t axis = 0; axis < 3; axis++)
        word = Set(word, Clamp + axis * 3, 3, ctx.r4.u32);
    word = Set(word, Mag, 2, ctx.r5.u32);
    word = Set(word, Min, 2, ctx.r5.u32);
    g_memory.Write<uint32_t>(ctx.r3.u32, word);
    g_memory.Write<uint32_t>(ctx.r3.u32 + 4, (14u * 64) << 16);
    g_memory.Write<uint32_t>(ctx.r3.u32 + 8, 0);
}
WIIU_EXPORT(GX2InitSamplerClamping)
{
    SetSamplerBits(ctx.r3.u32, samplerbits::Clamp, 3, ctx.r4.u32);
    SetSamplerBits(ctx.r3.u32, samplerbits::Clamp + 3, 3, ctx.r5.u32);
    SetSamplerBits(ctx.r3.u32, samplerbits::Clamp + 6, 3, ctx.r6.u32);
}
WIIU_EXPORT(GX2InitSamplerXYFilter)
{
    SetSamplerBits(ctx.r3.u32, samplerbits::Mag, 2, ctx.r4.u32);
    SetSamplerBits(ctx.r3.u32, samplerbits::Min, 2, ctx.r5.u32);
    SetSamplerBits(ctx.r3.u32, samplerbits::Aniso, 3, ctx.r6.u32);
}
WIIU_EXPORT(GX2InitSamplerZMFilter)
{
    SetSamplerBits(ctx.r3.u32, samplerbits::Z, 2, ctx.r4.u32);
    SetSamplerBits(ctx.r3.u32, samplerbits::Mip, 2, ctx.r5.u32);
}
WIIU_EXPORT(GX2InitSamplerLOD)
{
    const auto level = [](double lod) { return uint32_t(std::clamp(lod, 0.0, 15.99) * 64.0); };
    g_memory.Write<uint32_t>(ctx.r3.u32 + 4, level(ctx.f1.f64) | level(ctx.f2.f64) << 16);
    g_memory.Write<uint32_t>(ctx.r3.u32 + 8, std::bit_cast<uint32_t>(float(std::clamp(ctx.f3.f64, -32.0, 31.98))));
}
WIIU_EXPORT(GX2InitSamplerDepthCompare) {} // no shader compares
WIIU_EXPORT(GX2InitSamplerBorderType) { SetSamplerBits(ctx.r3.u32, samplerbits::Border, 2, ctx.r4.u32); }
WIIU_EXPORT(GX2SetPixelSamplerBorderColor)
{
    static bool logged = false;
    if (!std::exchange(logged, true))
        fprintf(stderr, "[wiiu] gx2: a border colour of the game's own (%g %g %g %g) is ignored\n", ctx.f1.f64,
            ctx.f2.f64, ctx.f3.f64, ctx.f4.f64);
}
WIIU_EXPORT(GX2SetVertexSamplerBorderColor) {}

// --- Targets ----------------------------------------------------------------------------------------------------------

WIIU_EXPORT(GX2InitColorBufferRegs) {}
WIIU_EXPORT(GX2InitDepthBufferRegs) {}
WIIU_EXPORT(GX2InitDepthBufferHiZEnable) {}
WIIU_EXPORT(GX2SetColorBuffer) { Emit(Op::ColorBuffer, ctx.r4.u32, TargetNumber(ctx.r3.u32, false)); }
WIIU_EXPORT(GX2SetDepthBuffer) { Emit(Op::DepthBuffer, 0, TargetNumber(ctx.r3.u32, true)); }
WIIU_EXPORT(GX2ClearColor)
{
    Emit(Op::ClearColor, 0, TargetNumber(ctx.r3.u32, false), Bits(ctx.f1), Bits(ctx.f2), Bits(ctx.f3), Bits(ctx.f4));
}
WIIU_EXPORT(GX2ClearDepthStencilEx)
{
    Emit(Op::ClearDepth, ctx.r5.u32, TargetNumber(ctx.r3.u32, true), Bits(ctx.f1), ctx.r4.u32);
}
WIIU_EXPORT(GX2SetClearDepthStencil)
{
    g_memory.Write<uint32_t>(ctx.r3.u32 + 0x88, Bits(ctx.f1));
    g_memory.Write<uint32_t>(ctx.r3.u32 + 0x8C, ctx.r4.u32);
}
WIIU_EXPORT(GX2CopyColorBufferToScanBuffer) { Emit(Op::CopyToScan, ctx.r4.u32, TargetNumber(ctx.r3.u32, false)); }
WIIU_EXPORT(GX2ExpandDepthBuffer) {
} // the host's depth is never compressed: its memory, read as a texture, is the target
WIIU_EXPORT(GX2ConvertDepthBufferToTextureSurface)
{
    Emit(Op::DepthToTexture, 0, TargetNumber(ctx.r3.u32, true), SurfaceNumber(ctx.r4.u32, ctx.r5.u32, ctx.r6.u32));
}
// The host's targets have one sample a texel: a resolve is a copy, and nothing is compressed.
WIIU_EXPORT(GX2ResolveAAColorBuffer)
{
    const uint32_t target = ctx.r3.u32; // GX2ColorBuffer: the surface, then its level and first slice
    Emit(Op::CopySurface, 0,
        SurfaceNumber(target, g_memory.Read<uint32_t>(target + 0x74), g_memory.Read<uint32_t>(target + 0x78)),
        SurfaceNumber(ctx.r4.u32, ctx.r5.u32, ctx.r6.u32));
}
WIIU_EXPORT(GX2ExpandAAColorBuffer) {}
WIIU_EXPORT(GX2CopySurface)
{
    Emit(Op::CopySurface, 0, SurfaceNumber(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32),
        SurfaceNumber(ctx.r6.u32, ctx.r7.u32, ctx.r8.u32));
}
WIIU_EXPORT(GX2CopySurfaceEx)
{
    // (source, level, slice, destination, level, slice, count, source rectangles, destination points)
    const uint32_t asked = Arg(ctx, base, 6), sources = Arg(ctx, base, 7), points = Arg(ctx, base, 8);
    const uint32_t rects = std::min(asked, MaxCopyRects);
    if (rects != asked)
        fprintf(stderr, "[wiiu] gx2: a surface copy of %u rectangles: cut to %u\n", asked, rects);
    uint32_t words[3 + MaxCopyRects * 6];
    words[0] = Header(Op::CopySurfaceEx, 0, 2 + rects * 6);
    words[1] = SurfaceNumber(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
    words[2] = SurfaceNumber(ctx.r6.u32, ctx.r7.u32, ctx.r8.u32);
    for (uint32_t i = 0; i < rects; i++)
    {
        for (uint32_t n = 0; n < 4; n++) // left, top, right, bottom
            words[3 + i * 6 + n] = g_memory.Read<uint32_t>(sources + i * 16 + n * 4);
        for (uint32_t n = 0; n < 2; n++) // x, y
            words[3 + i * 6 + 4 + n] = g_memory.Read<uint32_t>(points + i * 8 + n * 4);
    }
    EmitWords(words);
}

// --- Fixed state ------------------------------------------------------------------------------------------------------

WIIU_EXPORT(GX2SetViewport)
{
    Emit(Op::Viewport, 0, Bits(ctx.f1), Bits(ctx.f2), Bits(ctx.f3), Bits(ctx.f4), Bits(ctx.f5), Bits(ctx.f6));
}
WIIU_EXPORT(GX2SetScissor)
{
    Emit(Op::Scissor, 0, (ctx.r3.u32 & 0xFFFF) | ctx.r4.u32 << 16, (ctx.r5.u32 & 0xFFFF) | ctx.r6.u32 << 16);
}
WIIU_EXPORT(GX2SetRasterizerClipControl)
{
    Emit(Op::ClipControl, 0, (ctx.r3.u32 != 0 ? 1 : 0) | (ctx.r4.u32 != 0 ? 2 : 0));
}
WIIU_EXPORT(GX2SetRasterizerClipControlEx)
{
    Emit(Op::ClipControl, 0, (ctx.r3.u32 != 0 ? 1 : 0) | (ctx.r4.u32 != 0 ? 2 : 0) | (ctx.r5.u32 != 0 ? 4 : 0));
}
WIIU_EXPORT(GX2SetAlphaTest) { Emit(Op::AlphaTest, 0, (ctx.r4.u32 & 7) | (ctx.r3.u32 != 0 ? 8 : 0), Bits(ctx.f1)); }
WIIU_EXPORT(GX2SetAlphaToMask)
{
    static bool logged = false;
    if (ctx.r3.u32 != 0 && !std::exchange(logged, true))
        fprintf(stderr, "[wiiu] gx2: alpha to mask (mode %u) is ignored\n", ctx.r4.u32);
}
WIIU_EXPORT(GX2SetBlendControl)
{
    const BlendControl control{ ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32 };
    Emit(Op::BlendControl, ctx.r3.u32, control.Pack());
}
WIIU_EXPORT(GX2SetColorControl)
{
    Emit(Op::ColorControl, 0,
        (ctx.r3.u32 & 0xFF) | (ctx.r4.u32 & 0xFF) << 8 | (ctx.r5.u32 & 1) << 16 | (ctx.r6.u32 & 1) << 17);
}
// What a surface copy of the game's own library puts back to its default.
WIIU_EXPORT(GX2SetBlendConstantColor)
{
    static bool logged = false;
    if ((ctx.f1.f64 != 0 || ctx.f2.f64 != 0 || ctx.f3.f64 != 0 || ctx.f4.f64 != 0) && !std::exchange(logged, true))
        fprintf(stderr, "[wiiu] gx2: a constant blend colour is ignored\n");
}
WIIU_EXPORT(GX2SetPrimitiveRestartIndex) {}
WIIU_EXPORT(GX2SetStreamOutEnable) {}
WIIU_EXPORT(GX2SetTessellation) {}
WIIU_EXPORT(GX2SetMinTessellationLevel) {}
WIIU_EXPORT(GX2SetMaxTessellationLevel) {}
WIIU_EXPORT(GX2SetLineWidth) {}
WIIU_EXPORT(GX2SetPointSize) {}
WIIU_EXPORT(GX2SetPointLimits) {}
WIIU_EXPORT(GX2SetTargetChannelMasks)
{
    uint32_t masks = 0;
    for (uint32_t i = 0; i < 8; i++)
        masks |= (Arg(ctx, base, i) & 15) << (i * 4);
    Emit(Op::ChannelMasks, 0, masks);
}
WIIU_EXPORT(GX2SetDepthStencilControl)
{
    uint32_t a[13];
    for (uint32_t i = 0; i < 13; i++)
        a[i] = Arg(ctx, base, i);
    const DepthStencil control{ a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12] };
    Emit(Op::DepthStencil, 0, control.Pack());
}
WIIU_EXPORT(GX2SetDepthOnlyControl)
{
    const DepthStencil control{ ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, 0, 0, 7, 0, 0, 0, 7, 0, 0, 0 };
    Emit(Op::DepthStencil, 0, control.Pack());
}
WIIU_EXPORT(GX2SetStencilMask)
{
    const auto pack = [](uint32_t read, uint32_t write, uint32_t reference) {
        return (read & 0xFF) | (write & 0xFF) << 8 | (reference & 0xFF) << 16;
    };
    Emit(Op::StencilMask, 0, pack(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32), pack(ctx.r6.u32, ctx.r7.u32, ctx.r8.u32));
}
WIIU_EXPORT(GX2SetPolygonControl)
{
    const PolygonControl control{ ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
        ctx.r10.u32, Arg(ctx, base, 8) };
    Emit(Op::Polygon, 0, control.Pack());
}
WIIU_EXPORT(GX2SetCullOnlyControl)
{
    // The whole register, as the console writes it: filled polygons, no offsets.
    Emit(Op::Polygon, 0, PolygonControl{ ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, 0, 2, 2, 0, 0, 0 }.Pack());
}
WIIU_EXPORT(GX2SetPolygonOffset)
{
    Emit(Op::PolygonOffset, 0, Bits(ctx.f1), Bits(ctx.f2), Bits(ctx.f3), Bits(ctx.f4), Bits(ctx.f5));
}

// --- Draws ------------------------------------------------------------------------------------------------------------

WIIU_EXPORT(GX2DrawEx) { Emit(Op::Draw, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32); }
WIIU_EXPORT(GX2DrawIndexedEx)
{
    // (primitive, count, index type, indices, base vertex, instances)
    Emit(Op::DrawIndexed, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32);
}

// --- Measures ---------------------------------------------------------------------------------------------------------

WIIU_EXPORT(GX2SampleTopGPUCycle) { Emit(Op::SampleClock, 0, ctx.r3.u32); }
WIIU_EXPORT(GX2SampleBottomGPUCycle) { Emit(Op::SampleClock, 0, ctx.r3.u32); }
WIIU_EXPORT(GX2QueryBegin) {}
WIIU_EXPORT(GX2QueryEnd) {}
WIIU_EXPORT(GX2QueryGetOcclusionResult)
{
    // shortcut: always seen, nothing is counted; a game that hides what it cannot see draws it all the same.
    if (ctx.r4.u32 != 0)
        g_memory.Write<uint64_t>(ctx.r4.u32, 0xFFFF);
    Return(ctx, 1);
}
