#include "host/audio.h"
#include "host/audio_device.h"
#include "host/portal_speaker.h"
#include "host/speakers.h"
#include "host/windows_devices.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "host/env.h"

namespace
{
    std::atomic<SDL_AudioStream*> g_stream;
    std::atomic<bool> g_bound; // the stream feeds an output (else HostAudioSubmit drops the frames)
    std::atomic<uint32_t> g_volume{ 100 };
    speakers::Mode g_layout = speakers::Stereo; // set once, before the title's first frame
    speakers::LfeLowPass g_lfe;

    // The main thread's (HostAudioInit, HostAudioCheckOutput). The stream is bound to a device opened by its physical
    // id, never to SDL's default: SDL moves a default-opened stream to the new default by itself, and Windows makes a
    // portal with a speaker the default when it is plugged in (host/audio_device.h).
    SDL_AudioDeviceID g_device = 0;   // the logical device the stream is bound to
    SDL_AudioDeviceID g_physical = 0; // its physical device
    std::string g_defaultName;        // the system's default when the output was chosen
    uint64_t g_nextCheck = 0;

    // The portal speaker's voice on an output of its own ([<game>.audio] portal_sound_device, a controller's speaker),
    // while that output is connected; the main thread's, like g_device. Its own stream, so that HostAudioSubmit stays
    // the speaker stream's one consumer.
    std::atomic<SDL_AudioStream*> g_voiceStream;
    std::atomic<bool> g_voiceBound; // the voice goes to g_voiceStream, not into the game's frame
    std::string g_voiceName;
    SDL_AudioDeviceID g_voiceDevice = 0;
    SDL_AudioDeviceID g_voicePhysical = 0; // 0 while the voice is in the game's sound
    constexpr SDL_AudioSpec VoiceSpec = { SDL_AUDIO_F32, 2, int(SpeakerStream::OutputRate) };

    std::string DefaultName()
    {
        const char* name = SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
        return name != nullptr ? name : "";
    }

    std::vector<audio_device::Output> ListOutputs()
    {
        std::vector<audio_device::Output> outputs;
        int count = 0;
        if (SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count))
        {
            for (int i = 0; i < count; i++)
            {
                const char* name = SDL_GetAudioDeviceName(ids[i]);
                outputs.push_back({ ids[i], name != nullptr ? name : "" });
            }
            SDL_free(ids);
        }
        return outputs;
    }

    audio_device::Choice ChooseOutput()
    {
        std::vector<audio_device::Output> outputs = ListOutputs();
        g_defaultName = DefaultName();
        if (outputs.empty()) // a driver that lists none: its default, unless that is a portal's
            outputs.push_back({ SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, g_defaultName });
        return audio_device::Choose(g_defaultName, outputs, windows_devices::PortalAudioOutputNames());
    }

    // Binds the stream to `choice` (unbound when it is none), and says so.
    void Bind(const audio_device::Choice& choice, const SDL_AudioSpec& spec, const char* when)
    {
        SDL_AudioStream* stream = g_stream;
        for (const std::string& name : choice.skipped)
            fprintf(stderr, "[audio] skipped \"%s\": a portal's speaker, the portal's business\n", name.c_str());
        if (choice.id == 0)
            fprintf(stderr, "[audio] %s: no output but a portal's: no sound\n", when);
        else
            fprintf(stderr, "[audio] %s: \"%s\"%s\n", when, choice.name.c_str(),
                choice.isDefault ? " (the default)" : (" (the default is \"" + g_defaultName + "\")").c_str());

        g_bound = false;
        SDL_UnbindAudioStream(stream);
        if (g_device != 0)
            SDL_CloseAudioDevice(g_device);
        g_device = 0;
        g_physical = 0;
        if (choice.id == 0)
            return;
        g_device = SDL_OpenAudioDevice(choice.id, &spec);
        if (g_device == 0 || !SDL_BindAudioStream(g_device, stream))
        {
            fprintf(stderr, "[audio] cannot open \"%s\": %s\n", choice.name.c_str(), SDL_GetError());
            return;
        }
        g_physical = choice.id;
        SDL_ClearAudioStream(stream);
        g_bound = true;
    }

    SDL_AudioSpec StreamSpec() { return { SDL_AUDIO_F32, int(speakers::Channels(g_layout)), 48000 }; }

    // Moves the voice to its own output when that is connected, back into the game's sound when it is not. `first`:
    // says where it goes even when nothing changed.
    void BindVoice(bool first)
    {
        SDL_AudioStream* stream = g_voiceStream;
        if (stream == nullptr)
            return;
        const SDL_AudioDeviceID id =
            audio_device::FindNamed(g_voiceName, ListOutputs(), windows_devices::PortalAudioOutputNames());
        if (!first && id == g_voicePhysical)
            return; // still the same output, or still none
        g_voiceBound = false;
        SDL_UnbindAudioStream(stream);
        if (g_voiceDevice != 0)
            SDL_CloseAudioDevice(g_voiceDevice);
        g_voiceDevice = 0;
        g_voicePhysical = 0;
        if (id == 0)
        {
            fprintf(stderr, "[audio] portal sound: \"%s\" not connected, in the game's sound\n", g_voiceName.c_str());
            return;
        }
        g_voiceDevice = SDL_OpenAudioDevice(id, &VoiceSpec);
        if (g_voiceDevice == 0 || !SDL_BindAudioStream(g_voiceDevice, stream))
        {
            fprintf(stderr, "[audio] portal sound: cannot open \"%s\": %s; in the game's sound\n", g_voiceName.c_str(),
                SDL_GetError());
            return;
        }
        g_voicePhysical = id;
        SDL_ClearAudioStream(stream);
        g_voiceBound = true;
        fprintf(stderr, "[audio] portal sound on \"%s\"\n", g_voiceName.c_str());
    }

    // The voice's output keeps its own clock, not the game's: as online (host/audio.h), some silence first when its
    // queue ran dry and a frame dropped when it is too far ahead, so the voice neither crackles nor drifts late.
    void PutVoice(SDL_AudioStream* stream, float* voice, float gain)
    {
        static const float silence[AudioFrameSamples * 2] = {};
        constexpr int frameBytes = int(sizeof(silence));
        const int32_t before = AudioOnlineSilenceBefore(uint32_t(SDL_GetAudioStreamQueued(stream)) / frameBytes);
        if (before < 0)
            return;
        for (int32_t i = 0; i < before; i++)
            SDL_PutAudioStreamData(stream, silence, frameBytes);
        speakers::ApplyGain(voice, AudioFrameSamples * 2, gain);
        SDL_PutAudioStreamData(stream, voice, frameBytes);
    }
}

void HostAudioInit(speakers::Mode mode, const std::string& portalSoundDevice)
{
    // The chosen device's own channel count decides auto (SDL's disk driver reports 2: tests force 5.1).
    const audio_device::Choice choice = ChooseOutput();
    SDL_AudioSpec device{};
    int deviceChannels = choice.id != 0 && SDL_GetAudioDeviceFormat(choice.id, &device, nullptr) ? device.channels : 0;
    g_layout = speakers::Resolve(mode, deviceChannels);
    const char* driver = SDL_GetCurrentAudioDriver();
    fprintf(stderr, "[audio] driver %s, device rate %d Hz\n", driver != nullptr ? driver : "none",
        deviceChannels != 0 ? device.freq : 0);
    fprintf(stderr, "[audio] speakers %s: %s (device: %d channels)\n", speakers::Name(mode), speakers::Name(g_layout),
        deviceChannels);

    const SDL_AudioSpec spec = StreamSpec();
    SDL_AudioStream* stream = SDL_CreateAudioStream(&spec, nullptr);
    if (stream == nullptr)
        return;
    g_stream = stream;
    Bind(choice, spec, "output");

    if (portalSoundDevice.empty())
        return;
    g_voiceName = portalSoundDevice;
    g_voiceStream = SDL_CreateAudioStream(&VoiceSpec, nullptr);
    BindVoice(true);
}

void HostAudioCheckOutput(const SDL_Event* event)
{
    if (g_stream == nullptr)
        return;
    bool check = false;
    if (event != nullptr)
    {
        // A device came or went (our own one gone: its logical id), or a format changed.
        check = event->type == SDL_EVENT_AUDIO_DEVICE_ADDED || event->type == SDL_EVENT_AUDIO_DEVICE_REMOVED ||
                event->type == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED;
        if (check && event->adevice.recording)
            check = false;
    }
    else
    {
        // The default can change with no event (the system's settings): its name, once a second (no allocation).
        const uint64_t now = SDL_GetTicks();
        if (now < g_nextCheck)
            return;
        g_nextCheck = now + 1000;
        const char* name = SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
        check = name != nullptr && g_defaultName != name;
    }
    if (!check)
        return;
    BindVoice(false);
    const std::string before = g_defaultName;
    const audio_device::Choice choice = ChooseOutput();
    if (choice.id != 0 && choice.id == g_physical && g_bound)
    {
        if (g_defaultName != before && !choice.isDefault)
            fprintf(stderr, "[audio] skipped \"%s\", the new default: a portal's speaker; still \"%s\"\n",
                g_defaultName.c_str(), choice.name.c_str());
        return; // still the right one
    }
    if (choice.id == 0 && g_device == 0)
        return; // still none
    Bind(choice, StreamSpec(), "output now");
}

void HostAudioSubmit(const float* planarFrame)
{
    // ARKEYAN_AUDIO_DUMP=<path> also writes the output there as raw float32, 48 kHz, interleaved (2 channels, or 6 in 5.1),
    // to check it without speakers.
    static FILE* dump =
        arkeyanenv::Get("ARKEYAN_AUDIO_DUMP") ? fopen(arkeyanenv::Get("ARKEYAN_AUDIO_DUMP"), "wb") : nullptr;
    SDL_AudioStream* stream = g_stream;
    if (stream == nullptr && dump == nullptr)
        return;

    const float gain = float(g_volume.load()) / 100.0f; // linear: 100 leaves the samples as the game mixed them
    float out[AudioFrameSamples * AudioFrameChannels];
    uint32_t count = AudioFrameSamples * 2;
    // The portal speaker's voice when the computer plays it (host/portal_speaker.h), under the same volume: on its own
    // output when the player chose one and it is connected, else in the game's front pair.
    float voice[AudioFrameSamples * 2] = {};
    HostSpeakerStream().MixInto(voice, AudioFrameSamples);
    SDL_AudioStream* voiceStream = g_voiceBound ? g_voiceStream.load() : nullptr;
    if (g_layout == speakers::Surround)
    {
        speakers::Interleave(planarFrame, out);
        g_lfe.Process(out);
        if (voiceStream == nullptr)
            speakers::AddToFront(voice, out);
        count = AudioFrameSamples * AudioFrameChannels;
    }
    else
    {
        speakers::FoldToStereo(planarFrame, out);
        if (voiceStream == nullptr)
        {
            for (uint32_t i = 0; i < AudioFrameSamples * 2; i++)
                out[i] += voice[i];
        }
    }
    speakers::ApplyGain(out, count, gain);
    if (stream != nullptr && g_bound)
        SDL_PutAudioStreamData(stream, out, int(count * sizeof(float)));
    if (voiceStream != nullptr)
        PutVoice(voiceStream, voice, gain);
    if (dump != nullptr && fwrite(out, count * sizeof(float), 1, dump) != 1)
    {
        fclose(dump);
        dump = nullptr; // disk full: stop dumping, keep playing
    }
}

bool HostAudioActive() { return g_bound; }

speakers::Mode HostAudioLayout() { return g_layout; }

void HostAudioSetSpeed(float speed)
{
    if (SDL_AudioStream* stream = g_stream)
        SDL_SetAudioStreamFrequencyRatio(stream, speed);
}

uint32_t HostAudioQueuedFrames()
{
    SDL_AudioStream* stream = g_stream;
    if (stream == nullptr || !g_bound)
        return 0;
    return uint32_t(SDL_GetAudioStreamQueued(stream)) /
           (AudioFrameSamples * speakers::Channels(g_layout) * sizeof(float));
}

void HostAudioSetVolume(uint32_t percent) { g_volume = std::min<uint32_t>(percent, 100); }

uint32_t HostAudioVolume() { return g_volume; }
