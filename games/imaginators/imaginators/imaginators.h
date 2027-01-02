#pragma once

#include <cstdint>
#include <string_view>

struct PPCContext;

// Imaginators' own code, shared by the files of games/imaginators/imaginators/.
namespace imaginators
{
    // The text and the voices in one of the disc's languages (language.cpp): "fr" or "nl"; false for any other.
    bool SetTextLanguage(std::string_view code);
    bool SetVoiceLanguage(std::string_view code);
    // The Academy entered with a slot in play (complete_save.cpp): takes a "Complete this save" request.
    void CompleteSaveAcademy(PPCContext& ctx, uint8_t* base);
    // The shared collection's turn as a slot enters a zone (complete_save.cpp).
    void ShareCollection(PPCContext& ctx, uint8_t* base);
}

// [imaginators] nightmare_from_start (engines/alchemy/nightmare.cpp): the difficulty menu offers Nightmare before the
// story is beaten.
void AlchemySetNightmareFromStart(bool on);
