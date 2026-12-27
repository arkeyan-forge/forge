#pragma once

// GX2 surface formats as the host stores them.
#include "gpu/gpu.h"
#include <cstdint>

namespace wiiu::surface
{
    // GX2SurfaceFormat's bits above the layout: how a number is read.
    enum FormatType : uint32_t
    {
        TypeUnorm = 0x000,
        TypeUint = 0x100,
        TypeSnorm = 0x200,
        TypeSint = 0x300,
        TypeSrgb = 0x400,
        TypeFloat = 0x800,
        TypeMask = 0xF00,
    };

    // The component order is the guest's in every case (its first component is the host's red), so a surface rendered to
    // and the same surface sampled agree.
    struct HostFormat
    {
        gpu::Format format = gpu::Format::UNKNOWN; // UNKNOWN: not one the host can do
        bool srgbInShader = false; // sRGB numbers in a host format that does not decode them
    };
    // `target`: rendered to, otherwise read from guest memory (ConvertRow).
    HostFormat FormatOf(uint32_t format, bool target);

    // Turns a row of `count` untiled guest elements into elements of FormatOf(format, false).
    void ConvertRow(uint32_t format, const uint8_t* guest, uint8_t* host, uint32_t count);

    // GX2_COMP_MAP: a byte per output, red first: 0-3 the component, 4 zero, 5 one.
    plume::RenderComponentMapping Swizzle(uint32_t compMap);
}
