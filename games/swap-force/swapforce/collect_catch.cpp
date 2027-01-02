// Swap Force's pickups flying to the player at a frame rate above 30 (issue #221) [SwapForce].
//
// Each frame the collectible manager's attract step (sub_829816E8) moves every attracted pickup `speed x dt` toward its
// player and collects it when what is left is within its collect radius; a frame reaches `radius + speed x dt`, so at
// 60 fps half as far beyond the radius as at 30. A Speed Zone medal moving along its own path is passed at speed a few
// units to the side: caught in its first frame at 30, missed at 60. The collect radius of each pickup template with a
// pickup in flight is raised for the call only by collect_catch.h's extra range (the largest among its pickups), so that
// every frame reaches as far as a frame at 30 fps; it is restored after the call.
#include "collect_catch.h"
#include "game_hooks.h"
#include "memory.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <ppc_config.h>
#include <ppc_context.h>
#include <utility>

#ifdef GAME_HOOK_CollectAttract
PPC_FUNC_IMPL(GAME_IMP(CollectAttract));
// (manager; f1 the time step) -> void.
PPC_FUNC(GAME_HOOK(CollectAttract))
{
    const float dt = float(ctx.f1.f64);
    const uint32_t list = g_memory.Read<uint32_t>(ctx.r3.u32 + game::CollectAttractListOffset);
    const uint32_t count = list != 0 ? g_memory.Read<uint32_t>(list + game::CollectListCountOffset) : 0;
    const uint32_t items = list != 0 ? g_memory.Read<uint32_t>(list + game::CollectListItemsOffset) : 0;
    std::array<std::pair<uint32_t, float>, 16> raised{}; // template -> extra range
    size_t raisedCount = 0;
    for (uint32_t i = 0; i < count && items != 0; ++i)
    {
        const uint32_t pickup = g_memory.Read<uint32_t>(items + 4 * i);
        if (pickup == 0 || g_memory.Read<uint32_t>(pickup + game::PickupAttractTargetOffset) == 0)
            continue;
        const uint32_t data = g_memory.Read<uint32_t>(pickup + game::PickupDataOffset);
        const float extra = collectcatch::ExtraRange(g_memory.Read<float>(pickup + game::PickupAttractSpeedOffset), dt);
        if (data == 0 || extra <= 0.0f)
            continue;
        size_t slot = 0;
        while (slot < raisedCount && raised[slot].first != data)
            ++slot;
        if (slot == raisedCount)
        {
            if (raisedCount == raised.size())
                continue;
            raised[raisedCount++] = { data, 0.0f };
        }
        raised[slot].second = std::max(raised[slot].second, extra);
    }
    std::array<float, 16> radius{};
    for (size_t i = 0; i < raisedCount; ++i)
    {
        radius[i] = g_memory.Read<float>(raised[i].first + game::PickupCollectRadiusOffset);
        g_memory.Write<float>(raised[i].first + game::PickupCollectRadiusOffset, radius[i] + raised[i].second);
    }
    static bool logged = false;
    if (raisedCount > 0 && !logged)
    {
        logged = true;
        fprintf(stderr, "[collect] a pickup in flight reaches as far per frame as at 30 fps (+%g units)\n",
            raised[0].second);
    }
    GAME_IMP(CollectAttract)(ctx, base);
    for (size_t i = 0; i < raisedCount; ++i)
        g_memory.Write<float>(raised[i].first + game::PickupCollectRadiusOffset, radius[i]);
}
#endif
