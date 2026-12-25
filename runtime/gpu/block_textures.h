#pragma once

// The Xbox 360's DXT textures on a GPU that cannot sample BC. Every desktop GPU can; on a phone the block decoder is
// the chip maker's choice, and many Mali GPUs come without it. The blocks are then decoded as they are uploaded
// (gpu.cpp), into a format that keeps each channel's place, so the swizzles do not change.
#include "../host/art/xenos_texture.h"
#include <plume_render_interface_types.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace gpu::blocktextures
{
    // The format a texture's decoded blocks are held in; any format but BC1 to BC5: itself.
    constexpr plume::RenderFormat Held(plume::RenderFormat format)
    {
        switch (format)
        {
        case plume::RenderFormat::BC1_UNORM:
        case plume::RenderFormat::BC2_UNORM:
        case plume::RenderFormat::BC3_UNORM: return plume::RenderFormat::R8G8B8A8_UNORM;
        case plume::RenderFormat::BC4_UNORM: return plume::RenderFormat::R8_UNORM;
        case plume::RenderFormat::BC5_UNORM: return plume::RenderFormat::R8G8_UNORM;
        default: return format;
        }
    }

    // `format`'s blocks, `blockPitch` bytes a row of them, to `width` x `height` texels of Held(format), `pitch` bytes a
    // row. A level's last blocks may reach past it: only its own texels are written.
    inline void Decode(plume::RenderFormat format, const uint8_t* blocks, uint32_t blockPitch, uint32_t width,
        uint32_t height, uint8_t* out, uint32_t pitch)
    {
        const uint32_t blockBytes = RenderFormatSize(format), texelBytes = RenderFormatSize(Held(format));
        uint8_t texels[16 * 4];
        for (uint32_t y = 0; y < height; y += 4)
            for (uint32_t x = 0; x < width; x += 4)
            {
                const uint8_t* block = blocks + size_t(y / 4) * blockPitch + size_t(x / 4) * blockBytes;
                if (texelBytes == 4)
                {
                    uint32_t rgba[16];
                    art::DecodeBlock(block,
                        format == plume::RenderFormat::BC1_UNORM   ? art::TextureFormat::Dxt1
                        : format == plume::RenderFormat::BC2_UNORM ? art::TextureFormat::Dxt3
                                                                   : art::TextureFormat::Dxt5,
                        rgba);
                    memcpy(texels, rgba, sizeof(rgba));
                }
                else
                    for (uint32_t channel = 0; channel < texelBytes; channel++)
                    {
                        uint8_t values[16];
                        art::DecodeAlphaBlock(block + size_t(channel) * 8, values);
                        for (uint32_t i = 0; i < 16; i++)
                            texels[i * texelBytes + channel] = values[i];
                    }
                const uint32_t across = std::min(width - x, 4u), down = std::min(height - y, 4u);
                for (uint32_t row = 0; row < down; row++)
                    memcpy(out + size_t(y + row) * pitch + size_t(x) * texelBytes,
                        texels + size_t(row) * 4 * texelBytes, size_t(across) * texelBytes);
            }
    }
}
