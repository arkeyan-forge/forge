#pragma once

#include <cmath>

// The Havok world's step data as the body box builder reads it (games/imaginators/imaginators/physics_box.cpp): the step and its
// inverse at +0x20 and +0x30, the substep and its inverse at +0x40 and +0x50, each four equal floats.
namespace imaginators
{
    constexpr unsigned StepInfoStep = 0x20, StepInfoInverse = 0x30, StepInfoSubstep = 0x40, StepInfoSubInverse = 0x50;

    // How much longer the box's sweep must be for a step of 1/30 s: (1/30) / step when the step is shorter than 1/30 s
    // and the inverse matches it (the data is the step's), 1 otherwise.
    inline float BoxStepFactor(float step, float inverse)
    {
        if (!(step > 0.0f && step < 1.0f / 30.0f) || std::fabs(step * inverse - 1.0f) > 0.05f)
            return 1.0f;
        return (1.0f / 30.0f) / step;
    }
}
