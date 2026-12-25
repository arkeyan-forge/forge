#pragma once

// y2r:u, the YUV to RGB converter a movie's frames go through (docs/runtime/3ds/services.md).
#include <cstdint>

namespace ctr
{
    // A buffer the converter reads or writes: `unit` bytes at a time, `gap` bytes skipped after each.
    struct Y2rBuffer
    {
        uint32_t address = 0, size = 0, unit = 0, gap = 0;
        // Where byte i of the stream is in guest memory.
        uint32_t At(uint32_t i) const { return unit == 0 ? address + i : address + i / unit * (unit + gap) + i % unit; }
    };

    struct Y2rSetup
    {
        uint32_t input = 0;     // 0 4:2:2 planes, 1 4:2:0 planes, 4 4:2:2 interleaved (YUYV)
        uint32_t output = 0;    // 0 RGBA8, 1 RGB8, 2 RGB5A1, 3 RGB565, as the GPU's textures store them
        uint32_t alignment = 0; // 0 lines, 1 8x8 tiles in the GPU's order
        uint32_t width = 0, lines = 0, alpha = 0xFF;
        int32_t coefficients[8] = {}; // Y, V->R, V->G, U->G, U->B, then the R, G, B offsets; 8 fraction bits
        Y2rBuffer y, u, v, yuyv, out;
    };

    // The coefficients of standard i: BT.601, BT.709, then both again for video range (16-235).
    void Y2rStandard(Y2rSetup& setup, uint32_t index);
    void Y2rConvert(const Y2rSetup& setup, uint8_t* base);
}
