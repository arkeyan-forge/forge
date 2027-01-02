// 60 FPS (README.md): the game's step is the time its last frame took, 1/60 s at least, but its end of frame holds
// each picture for two vertical blanks. The addresses are the European edition's, the only code the kit installs
// (game.txt's hash).
#include "arm_context.h"

ARM_FUNC(__imp__sub_00147654);
ARM_FUNC(__imp__sub_0013BAB0);

// Sleeps until 1/33 s after the last frame, given the time since then in s0. Past 1/35 s it does not.
ARM_FUNC(sub_00147654)
{
    ctx.vfp.S(0, 1);
    __imp__sub_00147654(ctx, base);
}

// Takes a light semaphore. The end of frame takes the vertical blank's twice: the first is enough.
ARM_FUNC(sub_0013BAB0)
{
    constexpr uint32_t SecondBlank = 0x117718;
    if (ctx.r[14] == SecondBlank)
    {
        ctx.r[0] = 1; // taken
        return;
    }
    __imp__sub_0013BAB0(ctx, base);
}
