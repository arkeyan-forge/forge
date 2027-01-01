#include "host/game_options.h"

#include "host/cheats.h"
#include "host/gamemenu.h"
#include "host/recomp_achievements.h"
#include "language.h"
#include "netplay/session_runtime.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace gameoptions
{
    namespace
    {
        // arkeyanenv reads the C runtime's environment, which SDL's setters do not reach on Windows: both are cleared.
        void Unset(const char* name)
        {
            SDL_UnsetEnvironmentVariable(SDL_GetEnvironment(), name);
#ifdef _WIN32
            _putenv_s(name, "");
#else
            unsetenv(name); // NOLINT(concurrency-mt-unsafe): before the game's threads start
#endif
        }
    }

    void Apply(const game::Adapter& adapter, RuntimeSettings& settings, bool capFps)
    {
        if (netplay::Online())
        {
            if (!netplay::Hosting()) // the guest plays on the host's save
                recompachievements::Casual("online_guest");
            // A scripted test of a session sets ARKEYAN_NETPLAY_TEST=1 on both games, so its switches are the same on both.
            const char* testing = arkeyanenv::Get("ARKEYAN_NETPLAY_TEST");
            const bool test = testing != nullptr && std::string_view(testing) == "1";
            // These switches inject host choices into guest execution before any guest thread starts. Pads (ARKEYAN_PRESS*)
            // and the Toy Box's script are not among them: they reach the game as exchanged inputs and portal events.
            constexpr const char* Blocked[] = { "ARKEYAN_LEVEL", "ARKEYAN_LEVEL_FROM", "ARKEYAN_NEXT_LEVEL",
                "ARKEYAN_LEVEL_COMPLETE", "ARKEYAN_COMPLETE_SAVE", "ARKEYAN_LEVEL_CHAIN", "ARKEYAN_LEVEL_CHAIN_WAIT",
                "ARKEYAN_MOVIE_SWAP", "ARKEYAN_SKIP_MOVIES", "ARKEYAN_CLOCK_STEP", "ARKEYAN_FPS_TEST_LATE_MS",
                "ARKEYAN_HOST_LZMA", "ARKEYAN_SWAP_WAIT", "ARKEYAN_TEST_READ_FAIL", "ARKEYAN_RESOLVE_DEFER",
                "ARKEYAN_CLEAR_NEW_TEXTURES", "ARKEYAN_SKIP_PS", "ARKEYAN_PORTAL_MODEL", "ARKEYAN_TOYBOX_CLOCK",
                "ARKEYAN_TOYBOX_REAL_VIEW", "ARKEYAN_CRASH_TEST", "ARKEYAN_NETPLAY_TEST_DESYNC",
                "ARKEYAN_NETPLAY_TEST_NET", "ARKEYAN_NETPLAY_TEST_SLOW", "ARKEYAN_NETPLAY_TEST_DEPTH_NOISE",
                "ARKEYAN_NETPLAY_TEST_XMA_NATIVE", "ARKEYAN_NETPLAY_TEST_HOST_RANDOM" };
            for (const char* variable : Blocked)
            {
                if (test)
                    break;
                for (const std::string& spelling : arkeyanenv::AllNames(variable))
                    if (!spelling.empty())
                        Unset(spelling.c_str());
            }
            // The launcher gives both games the host's Nightmare choice; the guest's own settings do not count.
            const char* nightmare = arkeyanenv::Get("ARKEYAN_NIGHTMARE_FROM_START");
            settings.nightmareFromStart = nightmare != nullptr && std::string_view(nightmare) == "1";
            // The host's cheats too (none when it gives none).
            const char* hostCheats = arkeyanenv::Get("ARKEYAN_CHEATS");
            settings.cheats = cheats::Parse(hostCheats != nullptr ? hostCheats : "");
            if (!test)
                settings.skipIntroMovies = false;
        }
        if (const uint32_t capped = gamemenu::CapFrameRate(settings.fpsLimit, adapter.maxFpsLimit);
            capFps && !netplay::Online() && capped != settings.fpsLimit)
        {
            fprintf(stderr, "[settings] fps_limit=%u: this game is capped at %u FPS, using %u\n", settings.fpsLimit,
                adapter.maxFpsLimit, capped);
            settings.fpsLimit = capped;
        }
        if (!settings.language.empty())
        {
            bool known = SetTextLanguage(settings.language);
            if (adapter.SetTextLanguage != nullptr)
                known = adapter.SetTextLanguage(settings.language) || known;
            if (!known)
                fprintf(stderr, "unknown text language \"%s\", using French\n", settings.language.c_str());
        }
        if (!settings.voiceLanguage.empty())
        {
            if (adapter.SetVoiceLanguage == nullptr)
                fprintf(stderr, "%s has no voice language setting yet, ignoring \"%s\"\n", adapter.info.name,
                    settings.voiceLanguage.c_str());
            else if (!adapter.SetVoiceLanguage(settings.voiceLanguage))
                fprintf(stderr, "unknown voice language \"%s\", following the text\n", settings.voiceLanguage.c_str());
        }
        if (settings.nightmareFromStart)
        {
            if (adapter.SetNightmareFromStart == nullptr)
                fprintf(stderr, "%s has no locked difficulty, ignoring nightmare_from_start\n", adapter.info.name);
            else
                adapter.SetNightmareFromStart(true);
        }
        if (const uint32_t unknown = settings.cheats & ~adapter.cheats; unknown != 0)
            fprintf(
                stderr, "%s has no cheat %s yet, ignoring it\n", adapter.info.name, cheats::Format(unknown).c_str());
        settings.cheats &= adapter.cheats;
        cheats::Set(settings.cheats);
        if (settings.cheats != 0)
        {
            recompachievements::Casual("cheats");
            fprintf(stderr, "[cheats] on: %s (%s)\n", cheats::Format(settings.cheats).c_str(),
                (settings.cheats & cheats::Gold) != 0 ? "the figures keep the gold" : "the saves are not changed");
        }
        if (settings.cheatMultiplier != 1 && (adapter.cheats & cheats::Multiplier) == 0)
        {
            fprintf(stderr, "%s has no XP and gold multiplier yet, ignoring it\n", adapter.info.name);
            settings.cheatMultiplier = 1;
        }
        if (settings.cheatXpLock && (adapter.cheats & cheats::Multiplier) == 0)
        {
            fprintf(stderr, "%s has no XP lock yet, ignoring it\n", adapter.info.name);
            settings.cheatXpLock = false;
        }
        cheats::SetMultiplier(settings.cheatMultiplier);
        cheats::SetXpLock(settings.cheatXpLock);
        if (settings.cheatMultiplier != 1)
        {
            recompachievements::Casual("cheats");
            fprintf(stderr, "[cheats] xp and gold x%u (the figures keep what they earn)\n", settings.cheatMultiplier);
        }
        if (settings.cheatXpLock)
        {
            recompachievements::Casual("cheats");
            fprintf(stderr, "[cheats] no xp (the gold is not changed)\n");
        }
    }
}
