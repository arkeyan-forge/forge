#pragma once
// A pickup's catch range while it flies to the player (games/swap-force/swapforce/collect_catch.cpp, issue #221) [SwapForce]. Each
// frame the game moves an attracted pickup `speed x dt` toward the player and collects it when what is left is within its
// collect radius, so a frame reaches `radius + speed x dt`: at 30 fps a pickup the player passes near is caught in its
// first frame; at 60 the reach is half that and a player faster than the pickup leaves it behind. The extra range given
// here makes every frame reach as far as a frame at 30 fps.
namespace collectcatch
{
    inline float ExtraRange(float speed, float dt)
    {
        constexpr float Step30 = 1.0f / 30.0f;
        if (!(dt > 0.0f && dt < Step30) || !(speed > 0.0f))
            return 0.0f;
        return speed * (Step30 - dt);
    }
}
