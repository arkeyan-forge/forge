// [trapteam_wiiu] nightmare_from_start: the difficulty menu offers Nightmare before the story is beaten. The menu's script
// copies the save's answer into a variable of its own, as on the Xbox 360 (engines/alchemy/nightmare_gate.h): that variable
// is read as 1, the save is never written.
#include "alchemy/nightmare_gate.h"
#include "alchemy/wiiu/engine.h"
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

// (value: the operation that declares a variable -> the variable's own value): every read of a script's variable.
WIIU_ORIGINAL(getScriptVarToVariant__Q2_9tfbScript16OpCreateVariableSFRQ2_9tfbScript13ScriptVariant);
WIIU_HOOK(getScriptVarToVariant__Q2_9tfbScript16OpCreateVariableSFRQ2_9tfbScript13ScriptVariant)
{
    constexpr uint32_t DeclaredName = 0x1C;
    const uint32_t value = ctx.r3.u32;
    const bool gate = g_fromStart && alchemy::IsNightmareGate(alchemy::Text(
                                         g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(value) + DeclaredName)));
    WIIU_CALL_ORIGINAL(getScriptVarToVariant__Q2_9tfbScript16OpCreateVariableSFRQ2_9tfbScript13ScriptVariant);
    if (gate)
        g_memory.Write<int32_t>(value, 1);
}
