// Spyro's Adventure: Players 3 and 4's figure data (extra_players.h).
#include "extra_players.h"

#if defined(GAME_HOOK_Portal_Frame) && defined(GAME_HOOK_Portal_ExtraFigure) && defined(GAME_HOOK_Pad_Locks)

using namespace ssaextra;

// Players 3 and 4's figure data: a character's data handler (lux::SpyroPlayerDataHandler) loads and saves its figure through the
// portal object's place of its player (the portal manager's +40/+44, place 0 when the player has none), so Players 3
// and 4 got Player 2's figure (the place their character spawns on) and never saved. While a handler of theirs runs,
// the four toy accessors (portal object r3, place r4) use their figure's slot.
PPC_EXTERN_FUNC(GAME_FUNC_Entity_Character);
namespace
{
    int g_slotOverride = -1; // the portal slot a handler of Player 3 or 4 uses, -1: the place's

    uint32_t HandlerCharacter(PPCContext& ctx, uint8_t* base, uint32_t handler)
    {
        const PPCContext saved = ctx;
        ctx.r1.u64 -= 128;
        const uint32_t out = ctx.r1.u32 + 80;
        g_memory.Write<uint32_t>(out, 0);
        g_memory.Write<uint32_t>(out + 4, 0);
        ctx.r3.u64 = out;
        ctx.r4.u64 = g_memory.Read<uint32_t>(handler + 12);
        GAME_FUNC_Entity_Character(ctx, base);
        const uint32_t character = g_memory.Read<uint32_t>(out), reference = g_memory.Read<uint32_t>(out + 4);
        if (reference != 0)
        {
            ctx.r3.u64 = reference;
            GAME_FUNC_Ref_Release(ctx, base);
        }
        ctx = saved;
        return character;
    }

    // -2: leave the handler alone this time (Player 2's, or the character a join set aside, while a join runs), -1:
    // the place's figure, else the portal slot of the handler's figure.
    int HandlerSlot(PPCContext& ctx, uint8_t* base, uint32_t handler)
    {
        const uint32_t character = HandlerCharacter(ctx, base, handler);
        const uint32_t controller = character != 0 ? g_memory.Read<uint32_t>(character + 396) : 0;
        if (controller == 0)
            return -1;
        const uint32_t index = g_memory.Read<uint32_t>(controller + 28);
        if (g_join.index != 0)
        {
            if (controller == g_join.controller || (g_join.old != 0 && controller == g_join.old))
                return -2;
            if (index == 1)
                return g_join.slot >= 0 ? g_join.slot : -2;
        }
        if (index == 2 || index == 3)
            return g_extra[index - 2].slot >= 0 ? g_extra[index - 2].slot : -2;
        return -1;
    }

    // Runs a handler function under its figure's slot; `skip` leaves it out when the handler must wait.
    template <typename F>
    void UnderSlot(PPCContext& ctx, uint8_t* base, F&& original)
    {
        if (!Enabled())
        {
            original(ctx, base);
            return;
        }
        const int slot = HandlerSlot(ctx, base, ctx.r3.u32);
        if (slot == -2)
            return;
        g_slotOverride = slot;
        original(ctx, base);
        g_slotOverride = -1;
    }

    // A toy accessor with place 0 standing for the override slot for the call (Players 1 and 2's places are both
    // held while Players 3 and 4 play, so the portal thread assigns nothing meanwhile), the slot's "no place" bit off.
    template <typename F>
    void OnSlot(PPCContext& ctx, uint8_t* base, F&& original)
    {
        if (g_slotOverride < 0)
        {
            original(ctx, base);
            return;
        }
        const uint32_t portal = ctx.r3.u32, slot = uint32_t(g_slotOverride);
        const uint32_t place0 = portal + 5032, word = portal + 5060 + 4 * slot;
        const uint32_t keptPlace = g_memory.Read<uint32_t>(place0), keptBits = g_memory.Read<uint32_t>(word) & 0x20;
        g_memory.Write<uint32_t>(place0, portal + 4 + 88 * slot);
        g_memory.Write<uint32_t>(word, g_memory.Read<uint32_t>(word) & ~0x20u);
        ctx.r4.u64 = 0;
        original(ctx, base);
        g_memory.Write<uint32_t>(place0, keptPlace);
        g_memory.Write<uint32_t>(word, g_memory.Read<uint32_t>(word) | keptBits);
    }
}

PPC_FUNC_IMPL(GAME_IMP(FigureData_Update)); // the handler's update: finishes a load, saves
PPC_FUNC(GAME_HOOK(FigureData_Update)) { UnderSlot(ctx, base, GAME_IMP(FigureData_Update)); }
PPC_FUNC_IMPL(GAME_IMP(FigureData_ArrivalLoad)); // the reload when a figure arrives
PPC_FUNC(GAME_HOOK(FigureData_ArrivalLoad)) { UnderSlot(ctx, base, GAME_IMP(FigureData_ArrivalLoad)); }
PPC_FUNC_IMPL(GAME_IMP(FigureData_Load)); // the load
PPC_FUNC(GAME_HOOK(FigureData_Load)) { UnderSlot(ctx, base, GAME_IMP(FigureData_Load)); }
PPC_FUNC_IMPL(GAME_IMP(FigureData_Reset)); // the reset
PPC_FUNC(GAME_HOOK(FigureData_Reset)) { UnderSlot(ctx, base, GAME_IMP(FigureData_Reset)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_Header)); // the slot's header
PPC_FUNC(GAME_HOOK(Toy_Header)) { OnSlot(ctx, base, GAME_IMP(Toy_Header)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_Data)); // the slot's 112 bytes of figure data
PPC_FUNC(GAME_HOOK(Toy_Data)) { OnSlot(ctx, base, GAME_IMP(Toy_Data)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_QueueWrite)); // queues a write of them
PPC_FUNC(GAME_HOOK(Toy_QueueWrite)) { OnSlot(ctx, base, GAME_IMP(Toy_QueueWrite)); }
PPC_FUNC_IMPL(GAME_IMP(Toy_QueueReset)); // queues a reset
PPC_FUNC(GAME_HOOK(Toy_QueueReset)) { OnSlot(ctx, base, GAME_IMP(Toy_QueueReset)); }

// The nickname copied into the figure table's 32-byte block of player r4: the table has blocks for Players 1 and 2
// only (Player 3's or 4's would run past it).
PPC_FUNC_IMPL(GAME_IMP(FigureTable_SetName));
PPC_FUNC(GAME_HOOK(FigureTable_SetName))
{
    if (Enabled() && ctx.r4.u32 >= 2)
        return;
    GAME_IMP(FigureTable_SetName)(ctx, base);
}

#endif
