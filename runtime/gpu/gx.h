#pragma once

#include "gpu/gpu.h"
#include <span>

namespace gpu
{
    struct GxVertex
    {
        float position[4];
        float colour[2][4];
        float texture[8][2];
    };

    struct GxConstants
    {
        uint32_t bp[256]{};
        int32_t registers[4][4]{};
        int32_t konst[4][4]{};
    };

    struct GxDrawDesc
    {
        Texture* colour = nullptr;
        Texture* depth = nullptr;
        Texture* textures[8]{};
        GxConstants constants;
        plume::RenderRect scissor;
        std::span<const GxVertex> vertices;
    };

    bool GxAvailable();
    void GxFinish();
    bool GxDraw(const GxDrawDesc& draw);
}

namespace gpu::detail
{
    void GxFrameDone();
    void GxShutdown();
    void GxForgetTexture(Texture* texture);
}
