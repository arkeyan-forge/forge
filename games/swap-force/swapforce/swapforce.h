#pragma once

#include <string_view>

// Swap Force's own code, shared by the files of games/swap-force/swapforce/.

// Voices in another language than the text (engines/alchemy/language.cpp), when the disc has it.
bool AlchemySetVoiceLanguage(std::string_view code);

// [swapforce] nightmare_from_start (engines/alchemy/nightmare.cpp): the difficulty menu offers Nightmare before the story
// is beaten.
void AlchemySetNightmareFromStart(bool on);
