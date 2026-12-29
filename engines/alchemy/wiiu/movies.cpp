// The movies: [video] skip_intro_movies ends a start-up logo at its first frame, and the adapter's storyMovieSkipButton
// ends a story movie.
#include "alchemy/wiiu/engine.h"
#include "game.h"
#include "host/input.h"
#include "wiiu/guest.h"
#include "wiiu/input/input.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>

namespace
{
    // igBinkMovieData, then the Bink movie: its frame count, and the frame it shows (from 1).
    constexpr uint32_t DataBink = 8, BinkFrames = 8, BinkFrame = 12;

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

    // Whether the path is a start-up logo's (Adapter::introMovies: lower-case names, no folder, no extension).
    bool IsLogo(std::string_view path)
    {
        path.remove_prefix(path.find_last_of("\\/") + 1); // npos + 1: no folder
        path = path.substr(0, path.rfind('.'));
        return std::ranges::any_of(game::Current().introMovies, [&](std::string_view logo) {
            return std::ranges::equal(logo, path, [](char a, char b) { return a == std::tolower(uint8_t(b)); });
        });
    }
}

// (codec, movie): every frame of a movie that plays. A skipped one ends at the frame it shows, as at its end.
WIIU_ORIGINAL(nextFrame__Q2_5Movie16igBinkMovieCodecFPQ2_5Movie11igMovieInfo);
WIIU_HOOK(nextFrame__Q2_5Movie16igBinkMovieCodecFPQ2_5Movie11igMovieInfo)
{
    static const uint32_t pathField = alchemy::FieldOffset("k_path__Q3_5Movie11igMovieInfo10MetaFields"),
                          dataField = alchemy::FieldOffset("k_userdata__Q3_5Movie11igMovieInfo10MetaFields");
    const uint32_t movie = ctx.r4.u32, data = g_memory.Read<uint32_t>(movie + dataField);
    const uint32_t bink = data != 0 ? g_memory.Read<uint32_t>(data + DataBink) : 0;
    const bool pressed = SkipPressed(bink);
    if (bink != 0)
    {
        const auto frame = g_memory.Read<uint32_t>(bink + BinkFrame),
                   frames = g_memory.Read<uint32_t>(bink + BinkFrames);
        const std::string_view path = alchemy::Text(g_memory.Read<uint32_t>(movie + pathField));
        if (frame < frames && (pressed || (alchemy::Settings().skipIntroMovies && IsLogo(path))))
        {
            fprintf(stderr, "[movie] %.*s skipped at frame %u of %u\n", int(path.size()), path.data(), frame, frames);
            g_memory.Write<uint32_t>(bink + BinkFrames, frame);
        }
    }
    WIIU_CALL_ORIGINAL(nextFrame__Q2_5Movie16igBinkMovieCodecFPQ2_5Movie11igMovieInfo);
}
