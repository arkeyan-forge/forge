// A player's Skylander levels in flight (#730).
//
// The flight scripts turn the actor's "tilts with ground" property off at take-off and on again at landing. While it is
// off the game leaves the lean alone. Most scripts also set the pitch and the roll to 0 at take-off; Spyro's,
// Whirlwind's, Sonic Boom's and Sunburn's do not, so on a slope they kept its lean for the whole flight. Here they turn
// back to level, at the rate the game turns an actor with the ground. Changing the actor's angles is enough: the game
// builds the physics body's matrix from them right after its movement update.
#include "flight_level.h"
#include "game_hooks.h"
#include "memory.h"
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_Movement_Update
PPC_FUNC_IMPL(GAME_IMP(Movement_Update));
// (movement r3, movement state r4, f1 the frame's seconds) -> void.
PPC_FUNC(GAME_HOOK(Movement_Update))
{
    const uint32_t movement = ctx.r3.u32, state = ctx.r4.u32;
    const float seconds = float(ctx.f1.f64);
    GAME_IMP(Movement_Update)(ctx, base);

    // Moved by a player, in flight, not tilting with the ground. The move type matters: Stealth Elf's lunge turns the
    // property off too, with her feet on the ground.
    using namespace game;
    const uint32_t flags = g_memory.Read<uint32_t>(state);
    if ((flags & (MovementPlayer | MovementTilts)) != MovementPlayer ||
        g_memory.Read<uint32_t>(movement + MovementType) != MovementTypeFlight)
        return;

    const uint32_t actor = g_memory.Read<uint32_t>(movement + MovementActor);
    const giants::Lean lean = { g_memory.Read<float>(actor + ActorPitch), g_memory.Read<float>(actor + ActorRoll) };
    const giants::Lean next = giants::LevelStep(lean, seconds);
    g_memory.Write<float>(actor + ActorPitch, next.pitch);
    g_memory.Write<float>(actor + ActorRoll, next.roll);
}
#endif
