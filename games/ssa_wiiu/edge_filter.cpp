// The game's edge filter (__tfb_FXAA_PS), at the picture's own resolution: c4.zw of both shaders, 1 / the scene's size.
#include "wiiu/gx2/gx2.h"

namespace
{
    const bool g_edgeFilter =
        (wiiu::gx2::SetEdgeFilter(
             { .pixelShader = 0x297CDDF9DC4D81C8, .vertexTexel = 18, .pixelSteps = 18, .pixelStepCount = 2 }),
            true);
}
