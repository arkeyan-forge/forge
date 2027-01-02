// The water's ripples: a height field moved one step by each frame the game renders. The console renders 30 a second; at 60
// the waves would travel and fade twice as fast. In the frames between two steps its pass is off, as the game leaves it
// once the water is calm.
#include "xbox360/d3d/step_pacer.h"
#include "gpu/gpu.h"
#include "wiiu/guest.h"
#include <chrono>

namespace
{
    // CWaterSimulation's render pass, and the byte that turns a pass on.
    constexpr uint32_t Pass = 8, PassEnabled = 0x10;
}

// (simulation): once a frame, the drops that fall in it and whether the pass runs.
WIIU_ORIGINAL(update__16CWaterSimulationFv);
WIIU_HOOK(update__16CWaterSimulationFv)
{
    static StepPacer pacer;
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    if (pacer.Run(uint64_t(std::chrono::nanoseconds(now).count()), gpu::g_settings.fpsLimit))
        return WIIU_CALL_ORIGINAL(update__16CWaterSimulationFv);
    if (const uint32_t pass = g_memory.Read<uint32_t>(ctx.r3.u32 + Pass); pass != 0)
        g_memory.Write<uint8_t>(pass + PassEnabled, 0);
}
