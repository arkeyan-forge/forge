// A zero vector made unit length as the translated shaders do it (clamped to shader_common.h's RECIPROCAL_MAX), scaled
// and moved, for ArkeyanShaderMathTest: it must be where it was moved to, however the products are regrouped.
#include "shader_common.h"

ByteAddressBuffer g_input : register(t0);
RWByteAddressBuffer g_output : register(u1);

[numthreads(1, 1, 1)] void main()
{
    const float3 zero = g_input.Load<float3>(0), moved = g_input.Load<float3>(16);
    const float scale = g_input.Load<float>(12);
    const float reciprocal = clamp(rsqrt(abs(dot(zero, zero))), -RECIPROCAL_MAX, RECIPROCAL_MAX);
    const float3 unit = zero * reciprocal;
    g_output.Store(0, length(unit * scale + moved));
}
