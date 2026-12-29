// The F3 menu's language, [ssa_wiiu] language: the launcher's own. The game has Japanese alone, for its texts and voices.
#include "language.h"
#include "alchemy/wiiu/engine.h"

std::string_view TextLanguage()
{
    const std::string& code = alchemy::Settings().language;
    return code.empty() || code == "game" || code == "ja" ? std::string_view("en") : std::string_view(code);
}
