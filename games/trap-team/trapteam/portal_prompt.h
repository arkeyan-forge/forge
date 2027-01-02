#pragma once

#include "host/portal_prompt.h"
#include <algorithm>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Trap Team's "place a Skylander on the portal" screen, a script's (games/trap-team/trapteam/docs/toybox.md, "The game's
// prompt"): 'portal ui'.'cur mode' is the mode definition shown ('need toy' while a player is asked for a Skylander),
// 'portal ui'.'cur player state'.'player number' the player asked (0 to 3).
namespace trapteam
{
    inline portalprompt::Prompt ClassifyPrompt(std::string_view mode, uint32_t playerNumber)
    {
        if (mode == "need toy" && playerNumber < 4)
            return { portalprompt::Kind::Player, int(playerNumber) + 1 };
        return {};
    }

    // The game's portal screen text for a player its art has none for: the disc's 3D text exists for Players 1 and 2
    // only (3D_Font_Msg_<language>_P1 / _P2), so Players 3 and 4 get ours. Empty: the game's own.
    inline std::string_view CaptionPlayer(std::string_view mode, uint32_t playerNumber)
    {
        if (mode != "need toy")
            return {};
        return playerNumber == 2 ? "PLAYER THREE" : playerNumber == 3 ? "PLAYER FOUR" : std::string_view();
    }

    // Player 3's or 4's first line in the game's text language (its IG_CORE_LANGUAGE value, language.cpp), worded as
    // the game's own ("PLAYER ONE", "JOUEUR UN"), in the letters its 3D font has (A to Z): English where none is known.
    inline std::string_view PlayerLine(uint32_t language, int player)
    {
        struct Words
        {
            uint32_t language;
            std::string_view three, four;
        };
        constexpr Words words[] = {
            { 8, "JOUEUR TROIS", "JOUEUR QUATRE" },
            { 9, "SPIELER DREI", "SPIELER VIER" },
            { 5, "SPELER DRIE", "SPELER VIER" },
            { 21, "JUGADOR TRES", "JUGADOR CUATRO" },
            { 22, "JUGADOR TRES", "JUGADOR CUATRO" },
            { 14, "GIOCATORE TRE", "GIOCATORE QUATTRO" },
            { 19, "JOGADOR TRES", "JOGADOR QUATRO" },
            { 23, "SPELARE TRE", "SPELARE FYRA" },
            { 17, "SPILLER TRE", "SPILLER FIRE" },
            { 4, "SPILLER TRE", "SPILLER FIRE" },
            { 18, "GRACZ TRZY", "GRACZ CZTERY" },
        };
        for (const Words& w : words)
            if (w.language == language)
                return player == 3 ? w.three : w.four;
        return player == 3 ? "PLAYER THREE" : "PLAYER FOUR";
    }

    // The height above which the top line of a two-line 3D text sits: the middle of the widest gap between its
    // vertices' heights, if that gap is an eighth of the text's height or more (else no line to cut: +infinity).
    inline float TopLineFloor(std::span<const float> heights)
    {
        std::vector<float> sorted(heights.begin(), heights.end());
        std::sort(sorted.begin(), sorted.end());
        float gap = 0, floor = 1e30f;
        for (size_t k = 1; k < sorted.size(); k++)
            if (sorted[k] - sorted[k - 1] > gap)
            {
                gap = sorted[k] - sorted[k - 1];
                floor = (sorted[k] + sorted[k - 1]) / 2;
            }
        return sorted.size() > 1 && gap * 8 >= sorted.back() - sorted.front() ? floor : 1e30f;
    }

    // The prompt as the game shows it now (the adapter's ReadPortalPrompt).
    portalprompt::Prompt ReadPortalPrompt();
    // Every frame with Players 3 and 4 on, when CaptionNameFlat: while the portal screen asks Player 3 or 4, ours over
    // the game, covering its 3D text (Player 1's or 2's: ToyboxSetCaption).
    void PortalCaption();

    // Players 3 and 4's portal screen text in the game's own 3D letters (games/trap-team/trapteam/docs/players.md, "Portal
    // screen"). CaptionNameOp: before each 'use macro' op, the op to run in its place; CaptionNameSet: after each 'set
    // reference' op; CaptionNameStep: every frame, before the script runs.
    uint32_t CaptionNameOp(uint32_t op);
    void CaptionNameSet(uint32_t op);
    void CaptionNameStep();
    // The 3D text cannot be made (an unknown menu script): PortalCaption draws ours flat.
    bool CaptionNameFlat();
}
