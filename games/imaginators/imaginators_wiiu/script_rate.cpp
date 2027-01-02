// The Sky Fortress wrecking ball above 30 FPS, as on the Xbox 360: games/imaginators/imaginators/script_rate.h.
#include "../imaginators/script_rate.h"
#include "wiiu/guest.h"
#include <atomic>

namespace
{
    // The nodes' frame time says the rate: 1/30 s on the console.
    std::atomic<bool> g_above30{ false };
}

// (update node, f1 the frame time)
WIIU_ORIGINAL(update__Q2_12CUpdateNodes18CUpdateNodeUpdaterFf);
WIIU_HOOK(update__Q2_12CUpdateNodes18CUpdateNodeUpdaterFf)
{
    const float seconds = float(ctx.f1.f64);
    if (seconds > 0.0f) // 0 while the game is paused
        g_above30 = seconds < 0.032f;
    const auto original = [&] { WIIU_CALL_ORIGINAL(update__Q2_12CUpdateNodes18CUpdateNodeUpdaterFf); };
    if (g_above30)
        imaginators::wreckingball::UpdateNode(ctx.r3.u32, seconds, original);
    else
        original();
}

WIIU_ORIGINAL(update__14CInputListenerFv);
WIIU_HOOK(update__14CInputListenerFv)
{
    const auto original = [&] { WIIU_CALL_ORIGINAL(update__14CInputListenerFv); };
    if (g_above30)
        imaginators::wreckingball::UpdateListener(ctx.r3.u32, original);
    else
        original();
}
