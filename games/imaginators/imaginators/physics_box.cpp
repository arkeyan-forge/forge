// The physics bodies' boxes at a frame rate above 30 (#407) [Imaginators].
//
// Each step Havok gives every moving body a box swept over its motion for the step, and the game's trigger volumes
// register a body when the boxes overlap. At 30 FPS the step is 1/30 s; at 60 it is 1/60 s and a fast body's box is
// half as long, so a shot that passes just above a trigger registers at 30 and not at 60: in the Golden Arcade
// (level_500, Room 2) the two Bounce ducks, which can only be hit just over a wall, could not be broken above 30.
//
// Above 30 FPS the box builder gets a copy of the step data with a step of 1/30 s, so every moving body's box is the
// size it has at 30. The motion itself (positions, speeds) is integrated elsewhere with the real step: nothing moves
// differently. At 30 FPS nothing changes.
#include "game_hooks.h"
#include "kernel/video.h"
#include "memory.h"
#include "physics_box.h"
#include <cstring>
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_Physics_BodyBox
namespace
{
    // The step data copied: the step and the values after it the builder may read.
    constexpr uint32_t StepInfoSize = 0x200;
}

PPC_FUNC_IMPL(GAME_IMP(Physics_BodyBox));
// (body, motion, ?, step data) -> void: r6 the world's step data.
PPC_FUNC(GAME_HOOK(Physics_BodyBox))
{
    const uint32_t info = ctx.r6.u32;
    const float factor = FrameScale() >= 1.0f || info == 0
                             ? 1.0f
                             : imaginators::BoxStepFactor(g_memory.Read<float>(info + imaginators::StepInfoStep),
                                   g_memory.Read<float>(info + imaginators::StepInfoInverse));
    // One copy per thread: Havok's worker threads build boxes at the same time. Made once, on the thread's first box
    // above 30 FPS.
    thread_local uint32_t copy = 0;
    if (factor != 1.0f && copy == 0)
        copy = g_virtualHeap4K.Alloc(StepInfoSize);
    if (factor == 1.0f || copy == 0)
    {
        GAME_IMP(Physics_BodyBox)(ctx, base);
        return;
    }
    memcpy(g_memory.Translate(copy), g_memory.Translate(info), StepInfoSize);
    for (uint32_t lane = 0; lane < 16; lane += 4)
    {
        const auto scale = [&](uint32_t offset, float by) {
            g_memory.Write<float>(copy + offset + lane, g_memory.Read<float>(info + offset + lane) * by);
        };
        scale(imaginators::StepInfoStep, factor);
        scale(imaginators::StepInfoInverse, 1.0f / factor);
        scale(imaginators::StepInfoSubstep, factor);
        scale(imaginators::StepInfoSubInverse, 1.0f / factor);
    }
    ctx.r6.u32 = copy;
    GAME_IMP(Physics_BodyBox)(ctx, base);
}
#endif
