// Voices in another language than the text, and Dutch text (Swap Force, SuperChargers; games/swap-force/swapforce/docs/boot.md,
// "Text and voice language"). The title has one language for everything, Language_Get: the console language as an
// IG_CORE_LANGUAGE value. The voices are the sound packages "<set>_<abbreviation>.pak" (Language_SoundPak) and one Bink
// track per language in the movies, which the title takes from the disc's own language list (Movie_LanguageIndex): while
// one of the two runs, Language_Get answers with the voice language. No list of the languages of a disc here: the title
// has one, and every edition differs.
#include "game_hooks.h"
#include "language.h"
#include <atomic>
#include <cstdio>
#include <string_view>
#include <ppc_config.h>
#include <ppc_context.h>

#ifdef GAME_HOOK_Movie_LanguageIndex
namespace
{
    struct VoiceLanguage
    {
        std::string_view code;
        uint32_t
            index; // its IG_CORE_LANGUAGE value, the same in every Alchemy game (games/trap-team/trapteam/language.cpp)
    };

    constexpr VoiceLanguage VoiceLanguages[] = {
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

    std::atomic<const VoiceLanguage*> g_voices = nullptr; // nullptr: the game's own (the text language)
    thread_local bool t_choosingVoices = false;
}

bool AlchemySetVoiceLanguage(std::string_view code);

bool AlchemySetVoiceLanguage(std::string_view code)
{
    for (const VoiceLanguage& language : VoiceLanguages)
    {
        if (language.code == code)
        {
            g_voices = &language;
            return true;
        }
    }
    return false;
}

// The console language (XGetLanguage). The host gives these three as an English console in their country, what Spyro's
// Adventure reads (consoles/xbox360/kernel/xconfig.cpp); these titles read the language alone.
PPC_FUNC_IMPL(GAME_IMP(Console_Language));
PPC_FUNC(GAME_HOOK(Console_Language))
{
    GAME_IMP(Console_Language)(ctx, base);
    const std::string_view text = TextLanguage();
    if (text == "nl")
        ctx.r3.u64 = 16;
    else if (text == "sv")
        ctx.r3.u64 = 13;
    else if (text == "no")
        ctx.r3.u64 = 15;
}

PPC_FUNC_IMPL(GAME_IMP(Language_Get));
PPC_FUNC(GAME_HOOK(Language_Get))
{
    GAME_IMP(Language_Get)(ctx, base);
    if (const VoiceLanguage* voices = g_voices; t_choosingVoices && voices != nullptr)
        ctx.r3.u64 = voices->index;
}

// (localization data, language) -> the language's place in the disc's list, -1 when the disc does not have it. The title
// asks it at start-up, the list just read, to replace a console language the disc lacks: the voices are checked there too.
PPC_FUNC_IMPL(GAME_IMP(Language_Find));
PPC_FUNC(GAME_HOOK(Language_Find))
{
    if (const VoiceLanguage* voices = g_voices; voices != nullptr)
    {
        PPCContext find = ctx;
        find.r4.u64 = voices->index;
        GAME_IMP(Language_Find)(find, base);
        if (find.r3.s32 == -1)
        {
            fprintf(stderr, "[language] voices %s unavailable on this disc; following text\n", voices->code.data());
            g_voices = nullptr;
        }
    }
    GAME_IMP(Language_Find)(ctx, base);
}

PPC_FUNC_IMPL(GAME_IMP(Language_SoundPak));
PPC_FUNC(GAME_HOOK(Language_SoundPak))
{
    static std::atomic<bool> logged = false;
    if (const VoiceLanguage* voices = g_voices; voices != nullptr && !logged.exchange(true))
        fprintf(stderr, "[language] sound packages: voices %s (%u)\n", voices->code.data(), voices->index);
    t_choosingVoices = true;
    GAME_IMP(Language_SoundPak)(ctx, base);
    t_choosingVoices = false;
}

// (localization data) -> Language_Find's answer for Language_Get's language; a movie's description takes it + 5 as the
// Bink id of its voice track.
PPC_FUNC_IMPL(GAME_IMP(Movie_LanguageIndex));
PPC_FUNC(GAME_HOOK(Movie_LanguageIndex))
{
    t_choosingVoices = true;
    GAME_IMP(Movie_LanguageIndex)(ctx, base);
    t_choosingVoices = false;
    const VoiceLanguage* voices = g_voices;
    fprintf(stderr, "[language] movie language index %d (%s)\n", ctx.r3.s32,
        voices != nullptr ? voices->code.data() : "the text's");
}
#endif
