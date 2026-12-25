// The online audio reserve (host/audio.h): silence first when the device's queue is empty, a frame dropped when it
// holds too much, the frame as it is in between; the playback speed that keeps the queue at the reserve; and the [perf]
// log's render times (the frames the game rendered later than the queue covers).
// No audio device needed: ./ArkeyanAudioReserveTest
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

    struct Online
    {
        uint32_t gaps = 0; // the device found too little queued, or the queue was empty at a frame, after the start
        double meanMs = 0, slowest = 1, fastest = 1;
    };

    // A minute online against a 48 kHz device that takes 1024 samples at a time (SDL's buffer at 48 kHz) at the speed
    // AudioOnlineSpeed sets. Each flip hands over its frames at once; every `every`th flip comes `lateMs` late, and the
    // next ones are due from then on (netplay::FlipDue). The speed is read after the first 10 s.
    Online Play(uint32_t blanks, uint32_t every, double lateMs)
    {
        Online result;
        AudioOnlineSpeed speed;
        double queued = 0, device = 0, due = 0, ratio = 1, carry = 0, sum = 0;
        uint32_t pulls = 0;
        const double chunk = 1024.0 / 48000.0;
        for (uint32_t flip = 0; due < 60; flip++)
        {
            const double at = due + (flip % every == every - 1 ? lateMs / 1000 : 0);
            for (; device + chunk <= at; device += chunk, pulls++)
            {
                result.gaps += flip > 0 && queued < 1024 * ratio;
                queued = std::max(0.0, queued - 1024 * ratio);
                sum += queued;
            }
            for (carry += 3.125 * blanks; carry >= 1; carry--)
            {
                const uint32_t frames = uint32_t(queued) / AudioFrameSamples;
                ratio = speed.Next(frames);
                if (at > 10)
                {
                    result.slowest = std::min(result.slowest, ratio);
                    result.fastest = std::max(result.fastest, ratio);
                }
                const int32_t silence = AudioOnlineSilenceBefore(frames);
                result.gaps += silence > 0 && flip > 0;
                if (silence >= 0)
                    queued += AudioFrameSamples * double(silence + 1);
            }
            due = at + blanks / 60.0;
        }
        result.meanMs = sum / pulls / 48;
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

    // The playback speed follows the game: a frame 20 ms late each second at 30 FPS, a game at 29 FPS, a frame 16 ms
    // late each second at 60 FPS leave no gap, and the sound stays under 65 ms behind (78 at a fixed speed). A steady
    // game keeps the speed within 1%.
    Online online = Play(2, 30, 20);
    CHECK(online.gaps == 0 && online.meanMs < 65);
    online = Play(2, 1, 1000.0 / 29 - 1000.0 / 30);
    CHECK(online.gaps == 0 && online.meanMs < 65);
    online = Play(1, 60, 16);
    CHECK(online.gaps == 0 && online.meanMs < 65);
    online = Play(2, 1, 0);
    CHECK(online.gaps == 0 && online.meanMs < 65 && online.slowest > 0.99 && online.fastest < 1.01);

    // A 10 s window with two frames past the 32 ms queue: full at its last frame, both counted, the longest kept.
    AudioRenderTimes times{ 32'000'000 };
    bool full = false;
    for (uint32_t frame = 0; frame < AudioRenderTimes::WindowFrames; frame++)
    {
        CHECK(!full);
        full = times.Add(frame == 10 ? 166'000'000 : frame == 20 ? 32'000'001 : frame == 30 ? 32'000'000 : 100'000);
    }
    CHECK(full && times.late == 2 && times.longestNs == 166'000'000);
    times.Clear();
    CHECK(!times.Add(100'000) && times.late == 0 && times.longestNs == 100'000 && times.queueNs == 32'000'000);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
