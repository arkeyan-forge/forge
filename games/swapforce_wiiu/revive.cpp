// [swapforce_wiiu] revive (docs/runtime/host/cheats.md): the portal's Load step sends a Skylander with no health left to
// "Dead" (the "pick another one" prompt). With the cheat on it is brought back first, by the game's own revive, which the
// step itself calls in some game modes (engines/alchemy/cheats.cpp, the Xbox 360's).
#include "alchemy/cheat_rules.h"
#include "host/cheats.h"
#include "host/toybox.h"
#include "wiiu/guest.h"
#include <cstdio>

namespace
{
    constexpr uint32_t MomentActor = 0x24; // CMagicMoment::_currentPlayerActor
    constexpr uint32_t ActorKeptAlive = 0x2A1, ActorHealth = 0x324; // CPhysicalEntity: a byte, _health (an int)
    constexpr uint32_t ReviveSlot = 0x3B4; // (actor, 1, the fraction f1 of its full health)

    void ReviveArriving(const PPCContext& ctx, uint8_t* base, uint32_t actor)
    {
        if (!alchemy::OutOfHealth(
                g_memory.Read<uint8_t>(actor + ActorKeptAlive) != 0, g_memory.Read<int32_t>(actor + ActorHealth)))
            return;
        PPCContext call = ctx;
        call.f1.f64 = 1.0;
        wiiu::CallGuest(call, base, g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(actor) + ReviveSlot), { actor, 1 });
        fprintf(stderr, "[cheats] revive: a Skylander out of health comes back with %d health\n",
            g_memory.Read<int32_t>(actor + ActorHealth));
        ToyboxRevived();
    }
}

WIIU_ORIGINAL(updateLoad__12CMagicMomentFv);
WIIU_HOOK(updateLoad__12CMagicMomentFv)
{
    if (const uint32_t actor = g_memory.Read<uint32_t>(ctx.r3.u32 + MomentActor);
        cheats::On(cheats::Revive) && actor != 0)
        ReviveArriving(ctx, base, actor);
    WIIU_CALL_ORIGINAL(updateLoad__12CMagicMomentFv);
}
