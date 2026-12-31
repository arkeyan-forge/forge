// The game's language, [trapteam_wiiu] language. It asks the console's once and picks its language packs, texts and voices,
// by the engine's own numbers; the console's settings have no Danish, Finnish, Norwegian or Swedish, which the disc has.
#include "language.h"
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"

namespace
{
    // IG_CORE_LANGUAGE, sorted by the languages' English names.
    constexpr struct
    {
        std::string_view code;
        uint32_t number;
    } Languages[] = { { "da", 4 }, { "nl", 5 }, { "en", 6 }, { "fi", 7 }, { "fr", 8 }, { "de", 9 }, { "it", 14 },
        { "no", 17 }, { "es", 21 }, { "sv", 23 } };
}

std::string_view TextLanguage()
{
    const std::string& code = alchemy::Settings().language;
    return code.empty() || code == "game" ? std::string_view("en") : std::string_view(code);
}

WIIU_ORIGINAL(igGetLanguage__4CoreFv);
WIIU_HOOK(igGetLanguage__4CoreFv)
{
    for (const auto& language : Languages)
        if (language.code == TextLanguage().substr(0, 2))
            return wiiu::Return(ctx, language.number);
    WIIU_CALL_ORIGINAL(igGetLanguage__4CoreFv);
}
