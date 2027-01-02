// The text and voice language of Swap Force and SuperChargers on each disc edition (engines/alchemy/language.cpp).
// Synthetic guest calls: the title's functions are stand-ins with its rules; no disc, translated code or player files.
#include "game_hooks.h"
#include "language.h"
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>
#include <ppc_config.h>
#include <ppc_context.h>

PPC_EXTERN_FUNC(GAME_HOOK(Console_Language));
PPC_EXTERN_FUNC(GAME_HOOK(Language_Get));
PPC_EXTERN_FUNC(GAME_HOOK(Language_Find));
PPC_EXTERN_FUNC(GAME_HOOK(Language_SoundPak));
PPC_EXTERN_FUNC(GAME_HOOK(Movie_LanguageIndex));
bool AlchemySetVoiceLanguage(std::string_view code);

namespace
{
    constexpr uint32_t Dutch = 5, English = 6, French = 8, German = 9, Italian = 14, Spanish = 21;

    std::vector<uint32_t> g_disc; // the disc's languages, in its order
    std::string g_text;
    uint32_t g_fallback = 0; // the language the title forced at start-up, 0: none
    uint32_t g_soundPak = 0; // the language of the last sound package

    int32_t Index(uint32_t language)
    {
        for (size_t i = 0; i < g_disc.size(); ++i)
            if (g_disc[i] == language)
                return int32_t(i);
        return -1;
    }

    uint32_t Call(PPCFunc* function, uint32_t r4 = 0)
    {
        PPCContext ctx{};
        ctx.r4.u64 = r4;
        function(ctx, nullptr);
        return ctx.r3.u32;
    }

    struct Edition
    {
        const char* name;
        std::vector<uint32_t> languages;
    };

    struct Case
    {
        const Edition& disc;
        const char* text;
        const char* voices; // nullptr: not set
        uint32_t textLanguage, voiceLanguage, movieTrack;
    };

    bool Run(const Case& c)
    {
        g_disc = c.disc.languages;
        g_text = c.text;
        g_fallback = 0;
        const bool accepted = c.voices == nullptr || AlchemySetVoiceLanguage(c.voices);
        // The title's start-up: a console language the disc lacks becomes the disc's first.
        if (int32_t(Call(GAME_HOOK(Language_Find), Call(GAME_HOOK(Language_Get)))) == -1)
            g_fallback = g_disc[0];
        const uint32_t text = Call(GAME_HOOK(Language_Get));
        Call(GAME_HOOK(Language_SoundPak));
        const int32_t index = int32_t(Call(GAME_HOOK(Movie_LanguageIndex)));
        const uint32_t track = index == -1 ? 5 : uint32_t(index) + 5;
        const bool good = accepted && text == c.textLanguage && g_soundPak == c.voiceLanguage &&
                          track == c.movieTrack && Call(GAME_HOOK(Language_Get)) == text;
        if (!good)
            fprintf(stderr, "FAIL: %s, text %s, voices %s: %s, text %u, sound packages %u, movie track %u\n",
                c.disc.name, c.text, c.voices != nullptr ? c.voices : "unset", accepted ? "accepted" : "refused", text,
                g_soundPak, track);
        return good;
    }
}

std::string_view TextLanguage() { return g_text; }

// consoles/xbox360/kernel/xconfig.cpp: Dutch and Swedish are an English console.
PPC_FUNC_IMPL(GAME_IMP(Console_Language))
{
    ctx.r3.u64 = g_text == "de" ? 3 : g_text == "fr" ? 4 : g_text == "es" ? 5 : g_text == "it" ? 6 : 1;
}

PPC_FUNC_IMPL(GAME_IMP(Language_Get))
{
    GAME_HOOK(Console_Language)(ctx, base);
    const uint32_t console = ctx.r3.u32;
    ctx.r3.u64 = g_fallback != 0 ? g_fallback
                 : console == 3  ? German
                 : console == 4  ? French
                 : console == 5  ? Spanish
                 : console == 6  ? Italian
                 : console == 13 ? 23u
                 : console == 16 ? Dutch
                                 : English;
}

PPC_FUNC_IMPL(GAME_IMP(Language_Find)) { ctx.r3.s64 = Index(ctx.r4.u32); }

PPC_FUNC_IMPL(GAME_IMP(Language_SoundPak))
{
    GAME_HOOK(Language_Get)(ctx, base);
    g_soundPak = ctx.r3.u32;
}

PPC_FUNC_IMPL(GAME_IMP(Movie_LanguageIndex))
{
    GAME_HOOK(Language_Get)(ctx, base);
    ctx.r3.s64 = Index(ctx.r3.u32);
}

int main()
{
    const Edition enFr{ "(En,Fr)", { English, French } }, frNl{ "(Fr,Nl)", { French, Dutch } },
        enDe{ "(En,De)", { English, German } }, esIt{ "(Es,It)", { Spanish, Italian } };
    // The first of each group: no voices set, before any call sets them.
    const Case cases[] = {
        { enFr, "en", nullptr, English, English, 5 },
        { enFr, "fr", nullptr, French, French, 6 },
        { frNl, "fr", nullptr, French, French, 5 },
        { frNl, "nl", nullptr, Dutch, Dutch, 6 },
        { enFr, "en", "en", English, English, 5 },
        { enFr, "en", "fr", English, French, 6 },
        { enFr, "fr", "en", French, English, 5 },
        { enFr, "fr", "fr", French, French, 6 },
        { frNl, "fr", "fr", French, French, 5 },
        { frNl, "fr", "nl", French, Dutch, 6 },
        { frNl, "nl", "fr", Dutch, French, 5 },
        { frNl, "nl", "nl", Dutch, Dutch, 6 },
        { enDe, "en", "de", English, German, 6 },
        { enDe, "de", "en", German, English, 5 },
        { esIt, "es", "it", Spanish, Italian, 6 },
        { esIt, "it", "es", Italian, Spanish, 5 },
        // A language the disc lacks: the title's fallback, the voices with it.
        { enFr, "nl", "nl", English, English, 5 },
        { enFr, "sv", "fr", English, French, 6 },
        { frNl, "en", "en", French, French, 5 },
        { frNl, "nl", "en", Dutch, Dutch, 6 },
        { enDe, "de", "fr", German, German, 6 },
    };
    int failures = 0;
    for (const Case& c : cases)
        failures += !Run(c);
    if (AlchemySetVoiceLanguage("xx"))
    {
        fprintf(stderr, "FAIL: an unknown code accepted\n");
        ++failures;
    }
    printf("Alchemy languages: %s\n", failures != 0 ? "FAIL" : "pass");
    return failures != 0 ? 1 : 0;
}
