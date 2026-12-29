// The edge filter both games have (Fxaa.igz), for the resolution scale and [video] edge_smoothing: c4.zw of the vertex
// shader; c1 and c2, c8.x and c9.x of the pixel shader.
#include "wiiu/gx2/gx2.h"

namespace
{
    const bool g_edgeFilter =
        (wiiu::gx2::SetEdgeFilter(
             { .pixelShader = 0x29BD8AD3EE34C29B, .vertexTexel = 18, .pixelSteps = 4, .threshold = 32, .minimum = 36 }),
            true);
}
