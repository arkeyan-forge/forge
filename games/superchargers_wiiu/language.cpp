// The languages: the text's ([superchargers_wiiu] language) and the voices' (voice_language). The game has one for
// both, igGetLanguage, from the console's setting; a European console's asks it on a screen of its own at every start.
#include "language.h"
#include "engine.h"
#include "game.h"
#include "wiiu/guest.h"
#include <cstdio>

namespace
{
    struct Language
    {
        std::string_view code;
        uint32_t value; // IG_CORE_LANGUAGE
    };
    constexpr Language Languages[] = {
        { "en", 6 },
        { "fr", 8 },
        { "de", 9 },
        { "es", 21 },
        { "es-419", 22 },
        { "it", 14 },
        { "nl", 5 },
        { "pt", 19 },
        { "sv", 23 },
        { "no", 17 },
        { "da", 4 },
        { "fi", 7 },
    };

    // The language of a setting; 0: none chosen, or not one of the game's.
    uint32_t Chosen(const std::string& code, const char* what)
    {
        if (code.empty() || code == "game")
            return 0;
        for (const Language& language : Languages)
            if (language.code == code)
            {
                fprintf(stderr, "[language] %s: %s\n", what, code.c_str());
                return language.value;
            }
        fprintf(stderr, "[language] the game has no %s \"%s\"\n", what, code.c_str());
        return 0;
    }

    thread_local bool t_voices = false; // the game asks for a voice's language
}

// The F3 menu's language.
std::string_view TextLanguage()
{
    const std::string& code = superchargers::Settings().language;
    return code.empty() || code == "game" ? std::string_view("en") : std::string_view(code);
}

// (client) -> whether the start asks for the language.
WIIU_HOOK(shouldUseLanguageSelect__7CClientCFv)
{
    (void)base;
    wiiu::Return(ctx, 0);
}

WIIU_ORIGINAL(igGetLanguage__4CoreFv);
WIIU_HOOK(igGetLanguage__4CoreFv)
{
    static const uint32_t text = Chosen(superchargers::Settings().language, "text");
    static const uint32_t voices = Chosen(superchargers::Settings().voiceLanguage, "voices");
    WIIU_CALL_ORIGINAL(igGetLanguage__4CoreFv);
    if (const uint32_t language = t_voices && voices != 0 ? voices : text; language != 0)
        wiiu::Return(ctx, language);
}

// The voices' packages, <set>_<language>.pak.
WIIU_ORIGINAL(getSoundBankArchiveFileName__12CSoundSystemFP13CAudioArchive);
WIIU_HOOK(getSoundBankArchiveFileName__12CSoundSystemFP13CAudioArchive)
{
    t_voices = true;
    WIIU_CALL_ORIGINAL(getSoundBankArchiveFileName__12CSoundSystemFP13CAudioArchive);
    t_voices = false;
}

// A movie's voice track, the language's place in the game's list.
WIIU_ORIGINAL(getCurrentLanguageIndex__13CLocalizationFv);
WIIU_HOOK(getCurrentLanguageIndex__13CLocalizationFv)
{
    t_voices = true;
    WIIU_CALL_ORIGINAL(getCurrentLanguageIndex__13CLocalizationFv);
    t_voices = false;
}
