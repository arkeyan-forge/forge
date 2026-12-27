// The movies: [video] skip_intro_movies leaves out the start-up logos, and the top button ends a story movie.
#include "engine.h"
#include "game.h"
#include "host/input.h"
#include "wiiu/guest.h"
#include "wiiu/input/input.h"
#include <atomic>
#include <cstdio>

namespace
{
    // igMovieInfo and igBinkMovieData, then the Bink movie: its frame count, and the frame it shows (from 1).
    constexpr uint32_t MoviePath = 0x14, MovieData = 0x98, DataBink = 8, BinkFrames = 8, BinkFrame = 12;

    // Whether the player pressed the skip button since the last frame of this same movie (not in the overlay).
    bool SkipPressed(uint32_t bink)
    {
        static std::atomic<uint32_t> movie = 0;
        static std::atomic<bool> held = false;
        uint32_t packet = 0;
        const bool down = (GetGamepad(packet).buttons & game::Current().storyMovieSkipButton) != 0;
        const bool sameMovie = movie.exchange(bink) == bink, wasHeld = held.exchange(down);
        return sameMovie && down && !wasHeld && !wiiu::input::OverlayOpen();
    }
}

// (load thread, movie or null): the loading screen. Its first one shows the logos, unless they were shown.
WIIU_ORIGINAL(Create__11CLoadThreadFPCc);
WIIU_HOOK(Create__11CLoadThreadFPCc)
{
    const uint32_t played = wiiu::SymbolAddress("_playedStartupMovies__11CLoadThread");
    if (played != 0 && superchargers::Settings().skipIntroMovies && g_memory.Read<uint8_t>(played) == 0)
    {
        g_memory.Write<uint8_t>(played, 1);
        // What the last logo's end does: from then on every movie holds the Magic Moment off while it plays.
        const uint32_t manager = superchargers::Global("_Instance__13CMovieManager"),
                       flag = superchargers::FieldOffset("k_playedStartupMovies__Q2_13CMovieManager10MetaFields");
        if (manager != 0 && flag != 0)
            g_memory.Write<uint8_t>(manager + flag, 1);
        fprintf(stderr, "[movie] the start-up logos are skipped\n");
    }
    WIIU_CALL_ORIGINAL(Create__11CLoadThreadFPCc);
}

// (codec, movie): every frame of a movie that plays. A skipped one ends at the frame it shows, as at its end.
WIIU_ORIGINAL(nextFrame__Q2_5Movie16igBinkMovieCodecFPQ2_5Movie11igMovieInfo);
WIIU_HOOK(nextFrame__Q2_5Movie16igBinkMovieCodecFPQ2_5Movie11igMovieInfo)
{
    const uint32_t movie = ctx.r4.u32, data = g_memory.Read<uint32_t>(movie + MovieData);
    const uint32_t bink = data != 0 ? g_memory.Read<uint32_t>(data + DataBink) : 0;
    if (SkipPressed(bink) && bink != 0)
    {
        const auto frame = g_memory.Read<uint32_t>(bink + BinkFrame),
                   frames = g_memory.Read<uint32_t>(bink + BinkFrames);
        if (frame < frames)
        {
            const std::string_view name = superchargers::Text(g_memory.Read<uint32_t>(movie + MoviePath));
            fprintf(stderr, "[movie] %.*s skipped at frame %u of %u\n", int(name.size()), name.data(), frame, frames);
            g_memory.Write<uint32_t>(bink + BinkFrames, frame);
        }
    }
    WIIU_CALL_ORIGINAL(nextFrame__Q2_5Movie16igBinkMovieCodecFPQ2_5Movie11igMovieInfo);
}
