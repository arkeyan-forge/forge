#pragma once

// Spyro's Adventure: Players 3 and 4, the state the join (extra_players.cpp), the HUD (extra_players_hud.cpp), the
// rings (extra_players_rings.cpp) and the figure data (extra_players_figure.cpp) share.
#include "game_hooks.h"
#include "memory.h"
#include <cstdint>
#include <cstring>
#include <ppc_config.h>
#include <ppc_context.h>

#if defined(GAME_HOOK_Portal_Frame) && defined(GAME_HOOK_Portal_ExtraFigure) && defined(GAME_HOOK_Pad_Locks)
PPC_EXTERN_FUNC(GAME_FUNC_Ref_Release);

namespace ssaextra
{
    constexpr uint32_t HudMenu = 0x82C56AF8 + 3260; // UIHUDMenu
    constexpr uint32_t PlayerBits = game::FigureTable + 8;
    constexpr uint32_t Constants = 0x820A5E40; // the floats the game's player code reads (1, the lift, -1000, ...)
    constexpr uint32_t BorrowedBytes = 4 + 48 + 32 + 4 + 4; // Player 2's data a join sets aside

    struct Extra
    {
        uint32_t figure = 0, character = 0;
        int slot = -1; // the portal object's slot the figure is in
        uint16_t toy = 0; // and its toy type there
        uint8_t name[32] = {}; // the figure table's 32-byte block for the player (its nickname)
    };
    inline Extra g_extra[2]; // player indices 2 and 3: Players 3 and 4

    // The player joining through Player 2's slot.
    struct Join
    {
        int index = 0; // 2 or 3 while one joins, else 0
        int record = 0; // the pad record the joining pad pressed A on, which Player 2's controller reads meanwhile
        uint32_t controller = 0; // Player 2's controller
        uint8_t saved[BorrowedBytes] = {};
        uint32_t figure = 0; // the joining player's figure, once placed
        int slot = -1; // its slot in the portal object, and its toy type there
        uint16_t toy = 0;
        uint32_t old = 0; // the controller of the character whose figure was taken off, when the player asks again
        bool queued = false;
        uint32_t frames = 0; // frames since the figure was queued
    };
    inline Join g_join;

    // During Players 3 and 4's panel update: the player slot (0 or 1) Character_OfPlayer answers with g_redirectPlayer.
    inline int g_redirectSlot = -1, g_redirectPlayer = -1;

    // [ssa] four_players.
    bool Enabled();
    // Enabled, and Player 3 or 4 in.
    bool ExtrasIn();
    // Player n's character, 0 when none.
    uint32_t PlayerCharacter(PPCContext& ctx, uint8_t* base, int index);
    // Each frame, before the join: the spare HUD scene followed (extra_players_hud.cpp).
    void StepHud(PPCContext& ctx, uint8_t* base);

    inline uint32_t GuestCall(
        PPCContext& ctx, uint8_t* base, void (*f)(PPCContext&, uint8_t*), uint32_t r3, uint32_t r4)
    {
        const PPCContext saved = ctx;
        ctx.r3.u64 = r3;
        ctx.r4.u64 = r4;
        f(ctx, base);
        const uint32_t result = ctx.r3.u32;
        ctx = saved;
        return result;
    }

    inline float F(uint32_t a)
    {
        const uint32_t w = g_memory.Read<uint32_t>(a);
        float v;
        std::memcpy(&v, &w, 4);
        return v;
    }
    inline void WriteF(uint32_t a, float v)
    {
        uint32_t word;
        std::memcpy(&word, &v, 4);
        g_memory.Write<uint32_t>(a, word);
    }
    constexpr uint32_t LinkTuning = 0x82C4DAA8; // the co-op tuning: the camera's reach, the link line's distances
}
#endif
