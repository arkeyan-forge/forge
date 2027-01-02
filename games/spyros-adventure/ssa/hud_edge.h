#pragma once

// Spyro's Adventure: how far [ssa] hud_edge moves each player's panel toward its corner of the 16:9 frame
// (extra_players_hud.cpp writes it into the panel groups' matrices). In the HUD's units: 480 high, y up, centred
// (menu_pointer.h), so the frame's edges are at x +-426.7 and y +-240. No game data.
#include <cstdint>

namespace ssahud
{
    constexpr float FrameHalfWidth = 480.0f * 16 / 9 / 2, FrameHalfHeight = 240;
    // Players 3 and 4's panels: Players 1 and 2's, raised to the top of the screen.
    constexpr float SpareRise = 290;
    // The panels' outer edges at their own place, from their widgets' boxes (measured 2026-12-19): Player 1's left edge
    // and Player 2's right edge, their bottom, and their top (before Players 3 and 4's rise).
    constexpr float PanelLeft = -335.7f, PanelRight = 336.5f, PanelBottom = -193.6f, PanelTop = -91.6f;

    struct Offset
    {
        float x = 0, y = 0;
    };

    // `player` 0-3's panel at `percent` 0-100 (above 100 counts as 100): 0 its own place, 100 flush with its corner.
    // Players 1 and 3 move left, 2 and 4 right; 1 and 2 down, 3 and 4 up. Players 3 and 4's rise is not included.
    inline Offset EdgeOffset(uint32_t player, uint32_t percent)
    {
        const float t = float(percent > 100 ? 100 : percent) / 100;
        const bool right = player % 2 == 1, top = player >= 2;
        Offset o;
        o.x = t * (right ? FrameHalfWidth - PanelRight : -FrameHalfWidth - PanelLeft);
        o.y = t * (top ? FrameHalfHeight - (PanelTop + SpareRise) : -FrameHalfHeight - PanelBottom);
        return o;
    }
}
