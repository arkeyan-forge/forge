#pragma once

// Players 3 and 4's portal prompt (asked for through the text hooks of games/spyros-adventure/ssa/stick_text.cpp): the game's Player 2
// line in the game's language, with its number changed. No game text here.
#include <cstdint>
#include <string>
#include <string_view>

namespace ssaplayers
{
    // The portal prompt's text keys: the game's Player 2 key, and keys of our own for Players 3 and 4 (CRC-32 of
    // "ARKEYAN_PORTAL_PLAYER3" and "ARKEYAN_PORTAL_PLAYER4", which the game's text does not have).
    constexpr uint32_t Player2Prompt = 0x9D92D27E, Player3Prompt = 0x917AD4EC, Player4Prompt = 0x0F1E414F;

    // The player (3 or 4) a key is the prompt of, 0 for any other key.
    int PromptPlayer(uint32_t key);

    // While Player 3 or 4 joins through Player 2's slot (extra_players.cpp), the game's Player 2 prompt is theirs: the
    // player (3 or 4), 0 when nobody does.
    void SetPromptStandIn(int player);
    int PromptStandIn();

    // `line` (Player 2's raw text) with its first 2 outside the markup (&NAME, &NAME(...), &&, $NAME$) and not next to
    // another digit made `player`: an ASCII digit or a full-width one (U+FF12). Empty when the line has none.
    std::string WithPlayerNumber(std::string_view line, int player);

    // The line of our own for a language whose Player 2 line has no number to change.
    std::string OwnLine(int player);
}
