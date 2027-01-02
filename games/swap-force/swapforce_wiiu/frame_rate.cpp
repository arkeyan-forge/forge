// What the game does by the frame, above the console's 30 FPS. The same three as on Xbox 360, whose files say why:
// games/swap-force/swapforce/{collect_catch,fall_check,look_at}.cpp.
#include "../swapforce/collect_catch.h"
#include "../swapforce/look_at_gain.h"
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <utility>

namespace
{
    // A pickup, its template and the list of those in flight.
    constexpr uint32_t AttractList = 0x18, ListCount = 8, ListItems = 0x14;
    constexpr uint32_t PickupData = 0x10, PickupTarget = 0x58, PickupSpeed = 0x5C, CollectRadius = 0x14;
    // hkbLookAtModifier's gains, toward its target and back.
    constexpr uint32_t OnGain = 0x84, OffGain = 0x88;
    constexpr uint32_t PlayerData = 8, StuckFallingDistance = 0x5C;

    // The pickups are moved once a frame.
    std::atomic<float> g_frameSeconds{ 0.0f };
}

// (manager, f1 the frame time)
WIIU_ORIGINAL(updateAttractingCollectibles__19CCollectibleManagerFf);
WIIU_HOOK(updateAttractingCollectibles__19CCollectibleManagerFf)
{
    const float seconds = float(ctx.f1.f64);
    g_frameSeconds = seconds;
    const uint32_t list = g_memory.Read<uint32_t>(ctx.r3.u32 + AttractList);
    const uint32_t count = g_memory.Read<uint32_t>(list + ListCount), items = g_memory.Read<uint32_t>(list + ListItems);
    std::array<std::pair<uint32_t, float>, 16> raised{}; // template, extra range
    size_t raisedCount = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t pickup = g_memory.Read<uint32_t>(items + 4 * i);
        const uint32_t data = g_memory.Read<uint32_t>(pickup + PickupData);
        const float extra = collectcatch::ExtraRange(g_memory.Read<float>(pickup + PickupSpeed), seconds);
        if (data == 0 || extra <= 0.0f || g_memory.Read<uint32_t>(pickup + PickupTarget) == 0)
            continue;
        auto* const end = raised.data() + raisedCount;
        auto* const found = std::find_if(raised.data(), end, [&](const auto& entry) { return entry.first == data; });
        if (found != end)
            found->second = std::max(found->second, extra);
        else if (raisedCount < raised.size())
            raised[raisedCount++] = { data, extra };
    }
    std::array<float, 16> radius{};
    for (size_t i = 0; i < raisedCount; i++)
    {
        radius[i] = g_memory.Read<float>(raised[i].first + CollectRadius);
        g_memory.Write<float>(raised[i].first + CollectRadius, radius[i] + raised[i].second);
    }
    WIIU_CALL_ORIGINAL(updateAttractingCollectibles__19CCollectibleManagerFf);
    for (size_t i = 0; i < raisedCount; i++)
        g_memory.Write<float>(raised[i].first + CollectRadius, radius[i]);
}

// (jump component)
WIIU_ORIGINAL(updateStuckFallingCheck__20CPlayerJumpComponentFv);
WIIU_HOOK(updateStuckFallingCheck__20CPlayerJumpComponentFv)
{
    static const uint32_t instance = wiiu::SymbolAddress("_Instance__11CSystemData");
    const uint32_t system = g_memory.Read<uint32_t>(instance);
    const float share = g_frameSeconds * 30.0f;
    if (system == 0 || !(share > 0.0f && share < 1.0f))
    {
        WIIU_CALL_ORIGINAL(updateStuckFallingCheck__20CPlayerJumpComponentFv);
        return;
    }
    const uint32_t at = g_memory.Read<uint32_t>(system + PlayerData) + StuckFallingDistance;
    const float distance = g_memory.Read<float>(at);
    g_memory.Write<float>(at, distance * share);
    WIIU_CALL_ORIGINAL(updateStuckFallingCheck__20CPlayerJumpComponentFv);
    g_memory.Write<float>(at, distance);
}

// (modifier, context, output)
WIIU_ORIGINAL(applyLookAt__17hkbLookAtModifierFRC10hkbContextR18hkbGeneratorOutputf);
WIIU_HOOK(applyLookAt__17hkbLookAtModifierFRC10hkbContextR18hkbGeneratorOutputf)
{
    const uint32_t modifier = ctx.r3.u32;
    const float on = g_memory.Read<float>(modifier + OnGain), off = g_memory.Read<float>(modifier + OffGain);
    const double seconds = g_frameSeconds;
    g_memory.Write<float>(modifier + OnGain, lookat::Gain(on, seconds));
    g_memory.Write<float>(modifier + OffGain, lookat::Gain(off, seconds));
    WIIU_CALL_ORIGINAL(applyLookAt__17hkbLookAtModifierFRC10hkbContextR18hkbGeneratorOutputf);
    g_memory.Write<float>(modifier + OnGain, on);
    g_memory.Write<float>(modifier + OffGain, off);
}
