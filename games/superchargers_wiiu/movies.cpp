// The start-up logos: [video] skip_intro_movies leaves them out.
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include <cstdio>

// (load thread, movie or null): the loading screen. Its first one shows the logos, unless they were shown.
WIIU_ORIGINAL(Create__11CLoadThreadFPCc);
WIIU_HOOK(Create__11CLoadThreadFPCc)
{
    const uint32_t played = wiiu::SymbolAddress("_playedStartupMovies__11CLoadThread");
    if (played != 0 && alchemy::Settings().skipIntroMovies && g_memory.Read<uint8_t>(played) == 0)
    {
        g_memory.Write<uint8_t>(played, 1);
        // What the last logo's end does: from then on every movie holds the Magic Moment off while it plays.
        const uint32_t manager = alchemy::Global("_Instance__13CMovieManager"),
                       flag = alchemy::FieldOffset("k_playedStartupMovies__Q2_13CMovieManager10MetaFields");
        if (manager != 0 && flag != 0)
            g_memory.Write<uint8_t>(manager + flag, 1);
        fprintf(stderr, "[movie] the start-up logos are skipped\n");
    }
    WIIU_CALL_ORIGINAL(Create__11CLoadThreadFPCc);
}
