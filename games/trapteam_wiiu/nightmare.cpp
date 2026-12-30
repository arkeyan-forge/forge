// [trapteam_wiiu] nightmare_from_start: the difficulty menu offers Nightmare before the story is beaten. The menu's script
// copies the save's answer into a variable of its own, as on the Xbox 360 (engines/alchemy/nightmare_gate.h): that variable
// is given 1, the save is never written.
#include "alchemy/nightmare_gate.h"
#include "macros.h"
#include "scripts.h"
#include "wiiu/guest.h"
#include <atomic>
#include <cstdio>

namespace
{
    std::atomic<bool> g_fromStart{ false };
}

void scripts::SetNightmareFromStart(bool on)
{
    if (g_fromStart.exchange(on) != on && on)
        fprintf(stderr, "[nightmare] offered from the start (the save is not changed)\n");
}

// (whole number variable, the value's type, value) -> 1 when it can hold it: the value about to be assigned, made whole.
WIIU_ORIGINAL(configureVariant__Q2_9tfbScript14IntMeasurementFPQ2_4Core8igObjectRQ2_9tfbScript13ScriptVariant);
WIIU_HOOK(configureVariant__Q2_9tfbScript14IntMeasurementFPQ2_4Core8igObjectRQ2_9tfbScript13ScriptVariant)
{
    const uint32_t variable = ctx.r3.u32, value = ctx.r5.u32;
    WIIU_CALL_ORIGINAL(configureVariant__Q2_9tfbScript14IntMeasurementFPQ2_4Core8igObjectRQ2_9tfbScript13ScriptVariant);
    if (g_fromStart && alchemy::IsNightmareGate(macros::NameOf(variable)))
        g_memory.Write<int32_t>(value, 1);
}
