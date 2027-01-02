#pragma once

#include <string_view>

// SuperChargers' own code, shared by the files of games/superchargers/superchargers/.

// Voices in another language than the text (engines/alchemy/language.cpp), when the disc has it.
bool AlchemySetVoiceLanguage(std::string_view code);
