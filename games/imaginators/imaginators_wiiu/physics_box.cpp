// The moving bodies' boxes above 30 FPS, as on the Xbox 360 (games/imaginators/imaginators/physics_box.cpp says why): Havok stretches a
// body's box over its motion for the step, so at 60 a fast shot's is half as long and misses a trigger it only grazes (the
// Golden Arcade's Bounce ducks). The stretch is given a step of 1/30 s; the motion itself keeps the real one.
#include "../imaginators/physics_box.h"
#include "wiiu/guest.h"

namespace
{
    // hknpSolverInfo: the step and its inverse, two equal floats each.
    constexpr uint32_t Step = 0x10, Inverse = 0x18, Size = 0x20;
}

// (body, motion, look-ahead, solver info, the stretch's four results)
WIIU_ORIGINAL(
    __CPR129__calcSweepExpansion__14hknpMotionUtilSFPC8hknpBodyRC10hknpMotion13hkSimdFloat32RC14hknpSolverInfoP10hkVector4fT5PJ63JT7);
WIIU_HOOK(
    __CPR129__calcSweepExpansion__14hknpMotionUtilSFPC8hknpBodyRC10hknpMotion13hkSimdFloat32RC14hknpSolverInfoP10hkVector4fT5PJ63JT7)
{
    const uint32_t info = ctx.r6.u32;
    const float step = g_memory.Read<float>(info + Step), inverse = g_memory.Read<float>(info + Inverse);
    if (const float factor = imaginators::BoxStepFactor(step, inverse); factor != 1.0f)
    {
        // One copy per thread: Havok's worker threads stretch boxes at the same time.
        thread_local const uint32_t copy = g_memory.SystemAlloc(Size, 0x20);
        for (uint32_t lane = 0; lane < 8; lane += 4)
        {
            g_memory.Write<float>(copy + Step + lane, step * factor);
            g_memory.Write<float>(copy + Inverse + lane, inverse / factor);
        }
        ctx.r6.u64 = copy;
    }
    WIIU_CALL_ORIGINAL(
        __CPR129__calcSweepExpansion__14hknpMotionUtilSFPC8hknpBodyRC10hknpMotion13hkSimdFloat32RC14hknpSolverInfoP10hkVector4fT5PJ63JT7);
}
