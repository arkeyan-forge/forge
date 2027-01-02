// The host's sound queue: byte order, the bound on what is queued (docs/runtime/wii/audio.md). SDL's dummy audio
// driver, no device needed. No game data.
#include "wii/audio_out.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <vector>

namespace
{
    int checks = 0, failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    using namespace wii::audio_out;

    void ByteOrder()
    {
        const uint8_t bigEndian[8] = { 0x12, 0x34, 0xFF, 0xFE, 0x80, 0x00, 0x7F, 0xFF };
        int16_t out[4] = {};
        ToHost(bigEndian, sizeof(bigEndian), out);
        EXPECT(out[0] == 0x1234 && out[1] == -2 && out[2] == -32768 && out[3] == 32767);
    }

    void Queue()
    {
        std::vector<uint8_t> buffer(384, 0); // one AX frame: 96 stereo samples
        Play(buffer.data(), buffer.size());  // before Start: ignored
        EXPECT(Queued() == 0);
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        EXPECT(Start());
        EXPECT(Start()); // a second Start keeps the device
        // Far more than the device plays meanwhile: the queue stops at its bound, the rest dropped.
        constexpr uint32_t Bound = SampleRate * 4 / 1000 * MostQueuedMs;
        for (int i = 0; i < 1000; i++)
            Play(buffer.data(), buffer.size());
        EXPECT(Dropped() > 0);
        EXPECT(Queued() <= Bound + 384);
        EXPECT(Queued() >= Bound / 2);
        // A buffer larger than the converter's piece goes in whole.
        Stop();
        EXPECT(Start());
        std::vector<uint8_t> large(10000, 0);
        Play(large.data(), large.size());
        EXPECT(Queued() + 4 * 96 >= large.size() / 2); // the device may have taken some already
        Stop();
        EXPECT(Queued() == 0);
    }

    // AX's 3 ms buffers coming late and in bursts, as the timers post them: the device waits for the reserve, plays
    // through the gaps from it, and after running dry waits for the reserve again.
    void Reserve()
    {
        std::vector<uint8_t> buffer(384, 0);
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        EXPECT(Start());
        for (int i = 0; i < 5; i++)
            Play(buffer.data(), buffer.size());
        SDL_Delay(60);
        EXPECT(Queued() == 5 * 384); // 15 ms, under the reserve: nothing played yet
        constexpr uint32_t Reserve = SampleRate * 4 / 1000 * ReserveMs;
        while (Queued() < Reserve)
            Play(buffer.data(), buffer.size());
        SDL_Delay(70); // the guest without a safe point, as in a cutscene: the reserve plays meanwhile
        const uint32_t afterGap = Queued();
        EXPECT(afterGap < Reserve && afterGap >= 384);
        SDL_Delay(200); // far longer: the device runs dry
        const uint32_t dry = Queued(); // the resampler may keep a few bytes
        EXPECT(dry < 384);
        Play(buffer.data(), buffer.size());
        Play(buffer.data(), buffer.size());
        SDL_Delay(60);
        EXPECT(Queued() == dry + 2 * 384); // held again until the reserve is back
        Stop();
    }

    void Rate()
    {
        EXPECT(RateFor(ReserveMs) == 1.0f);
        EXPECT(RateFor(ReserveMs * 1.5f) > 1.0f && RateFor(ReserveMs * 0.5f) < 1.0f); // too much queued: played faster
        EXPECT(RateFor(MostQueuedMs) == 1 + MostTrim && RateFor(0) == 1 - MostTrim);
    }

    void Volume()
    {
        EXPECT(VolumeOf("") == 100 && VolumeOf("40") == 40 && VolumeOf("0") == 0 && VolumeOf("100") == 100);
        EXPECT(VolumeOf("101") == 100 && VolumeOf("-5") == 100 && VolumeOf("40%") == 100 && VolumeOf("loud") == 100);
        SetVolume(40); // before Start: kept for the device
        EXPECT(Gain() == 0.4f);
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
        EXPECT(Start());
        EXPECT(Gain() == 0.4f);
        SetVolume(0); // while playing
        EXPECT(Gain() == 0.0f);
        SetVolume(100);
        EXPECT(Gain() == 1.0f);
        Stop();
    }
}

int main()
{
    ByteOrder();
    Queue();
    Reserve();
    Rate();
    Volume();
    SDL_Quit();
    printf("audio out test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
