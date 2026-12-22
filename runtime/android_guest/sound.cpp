// The sound device, through SDL.
#include "guest.h"
#include "host/audio_device.h"
#include "host/pause.h"
#include "host/windows_devices.h"
#include "opensl.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>

namespace
{
    float g_volume = 1;
    size_t (*g_take)(uint8_t*, size_t) = android::opensl::Take;

    void Feed(void*, SDL_AudioStream* stream, int wanted, int)
    {
        std::array<uint8_t, 4096> bytes;
        while (wanted > 0 && !hostpause::Paused())
        {
            const size_t size = std::min(size_t(wanted), bytes.size());
            const size_t taken = g_take(bytes.data(), size);
            if (taken == 0)
                return; // SDL plays silence
            SDL_PutAudioStreamData(stream, bytes.data(), int(taken));
            wanted -= int(taken);
        }
    }

    // The system's default, followed when it changes, unless it is a portal's speaker.
    SDL_AudioDeviceID ChooseOutput()
    {
        std::vector<audio_device::Output> outputs;
        int count = 0;
        SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
        for (int i = 0; i < count; i++)
            if (const char* name = SDL_GetAudioDeviceName(ids[i]); name != nullptr)
                outputs.push_back({ ids[i], name });
        SDL_free(ids);
        const char* name = SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
        const audio_device::Choice choice =
            audio_device::Choose(name != nullptr ? name : "", outputs, windows_devices::PortalAudioOutputNames());
        return choice.skipped.empty() || choice.id == 0 || choice.isDefault ? SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK
                                                                            : choice.id;
    }
}

namespace android::opensl
{
    void SetVolume(float volume) { g_volume = volume; }

    void StartSound(int rate, int channels, size_t (*take)(uint8_t*, size_t))
    {
        g_take = take;
        static SDL_AudioStream* stream;
        const SDL_AudioSpec spec{ SDL_AUDIO_S16LE, channels, rate };
        if (stream != nullptr)
        {
            SDL_SetAudioStreamFormat(stream, &spec, nullptr);
            return;
        }
        auto open = [&] {
            if (SDL_InitSubSystem(SDL_INIT_AUDIO))
                stream = SDL_OpenAudioDeviceStream(ChooseOutput(), &spec, Feed, nullptr);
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
