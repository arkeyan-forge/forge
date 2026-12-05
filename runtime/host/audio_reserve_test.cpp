// The online audio reserve (host/audio.h): silence first when the device's queue is empty, a frame dropped when it
// holds too much, the frame as it is in between. No audio device needed: ./ArkeyanAudioReserveTest
#include "host/audio.h"
#include <algorithm>
#include <cstdio>

namespace
{
    int g_checks = 0, g_failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            g_failures++;                                                                                              \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);                                       \
        }                                                                                                              \
    } while (0)

    struct Result
    {
        uint32_t empties = 0, dropped = 0, most = 0;
    };

    // The device's queue over a session: each flip hands it `burst` frames, then it plays `played` frames until the
    // next flip. Every 50th flip hands its frames `late` frames later than due (the next one on time again).
    // `empties` counts the times it found the queue empty after the first.
    Result Session(uint32_t burst, uint32_t played, uint32_t late)
    {
        Result result;
        uint32_t queued = 0;
        for (uint32_t flip = 0; flip < 1000; flip++)
        {
            for (uint32_t frame = 0; frame < burst; frame++)
            {
                const int32_t silence = AudioOnlineSilenceBefore(queued);
                result.empties += queued == 0 && flip > 0;
                if (silence < 0)
                    result.dropped++;
                else
                    queued += uint32_t(silence) + 1;
                result.most = std::max(result.most, queued);
            }
            const uint32_t play = flip % 50 == 48 ? played + late : flip % 50 == 49 ? played - late : played;
            queued = queued > play ? queued - play : 0;
        }
        return result;
    }
}

int main()
{
    CHECK(AudioOnlineSilenceBefore(0) == int32_t(AudioOnlineReserve));
    CHECK(AudioOnlineSilenceBefore(1) == 0);
    CHECK(AudioOnlineSilenceBefore(AudioOnlineMost) == 0);
    CHECK(AudioOnlineSilenceBefore(AudioOnlineMost + 1) == -1);

    // 30 FPS (6 frames a flip) with flips 32 ms late, 60 FPS (3 frames) with flips 16 ms late: the reserve covers them,
    // nothing is dropped.
    Result result = Session(6, 6, 6);
    CHECK(result.empties == 0 && result.dropped == 0);
    result = Session(3, 3, 3);
    CHECK(result.empties == 0 && result.dropped == 0);
    // A device far slower than the session (5 frames played of 6): frames are dropped, the queue stays within the
    // XAudio2 voice's 32 buffers (host/audio_xaudio2.cpp drops beyond).
    result = Session(6, 5, 0);
    CHECK(result.empties == 0 && result.dropped > 0 && result.most <= 32);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
