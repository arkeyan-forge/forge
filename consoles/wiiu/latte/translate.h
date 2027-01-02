#pragma once

// A Wii U shader (its program and the registers GX2 sets with it) written as HLSL, with the interface of the shaders
// the Xbox 360 games use (XenosRecomp's shader_common.h, which goes in front of the text): the same root layout,
// bindless textures, vertex inputs by location and shared constants, so gpu::Draw takes them unchanged.
//
// What differs from a 360 shader's interface:
// - a vertex input of semantic n is ATTRIBUTE<FirstInputLocation + n>; bit n of the shared constants' swappedTexcoords
//   says that its format is an integer one: the shader then reads the value's integer bits;
// - bit 0 of the shared constants' booleans: clip space goes from -w to w in z; bits 16-18: the alpha test's function,
//   as GX2 numbers them (0: greater or equal), against alphaThreshold;
// - the float constants are read at their own numbers, 256 of them in both stages.
#include "wiiu/latte/program.h"
#include <cstdint>
#include <span>
#include <string>

namespace latte
{
    constexpr uint32_t FirstInputLocation = 10;
    // The words of GX2VertexShader's and GX2PixelShader's registers, before the size and the address of the program.
    constexpr uint32_t VertexRegisterCount = 52, PixelRegisterCount = 41;
    constexpr uint32_t AlphaTestConstant = 2; // SPEC_CONSTANT_ALPHA_TEST

    struct Translation
    {
        std::string text;           // HLSL and Metal, to follow shader_common.h
        uint32_t specConstants = 0; // the specialization constants it reads
        std::string error;          // empty: translated in full
    };

    // `registers`: the structure's words in the host's byte order.
    Translation Translate(Stage stage, const Program& program, std::span<const uint32_t> registers);

    // A fetch that gives a face number reads a cube map (the coordinates come from a CUBE instruction).
    inline bool IsCube(const TexInstruction& fetch) { return fetch.sourceSelect[2] < 4; }
}
