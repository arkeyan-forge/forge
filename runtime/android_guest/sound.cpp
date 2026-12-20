// The sound device, through SDL.
#include "guest.h"
#include "opensl.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>

namespace
{
    float g_volume = 1;

    void Feed(void*, SDL_AudioStream* stream, int wanted, int)
    {
        std::array<uint8_t, 4096> bytes;
        while (wanted > 0)
        {
            const size_t size = std::min(size_t(wanted), bytes.size());
            const size_t taken = android::opensl::Take(bytes.data(), size);
            if (taken == 0)
                return; // SDL plays silence
            SDL_PutAudioStreamData(stream, bytes.data(), int(taken));
            wanted -= int(taken);
        }
    }
}

namespace android::opensl
{
    void SetVolume(float volume) { g_volume = volume; }

    // shortcut: the system's default device, even a portal's speaker; use host/audio_device.h once figures are read.
    void StartSound(int rate, int channels)
    {
        static SDL_AudioStream* stream;
        const SDL_AudioSpec spec{ SDL_AUDIO_S16LE, channels, rate };
        if (stream != nullptr)
        {
            SDL_SetAudioStreamFormat(stream, &spec, nullptr);
            return;
        }
        auto open = [&] {
            if (SDL_InitSubSystem(SDL_INIT_AUDIO))
                stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Feed, nullptr);
            return stream != nullptr;
        };
        if (!open())
        {
            // The game waits for its sound to advance: without a device, SDL's silent one keeps the time.
            Log("no sound device: %s", SDL_GetError());
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
            if (!open())
                return;
        }
        Log("sound: %s, %d Hz, %d channels", SDL_GetCurrentAudioDriver(), rate, channels);
        SDL_SetAudioStreamGain(stream, g_volume);
        SDL_ResumeAudioStreamDevice(stream);
    }
}
