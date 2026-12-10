#pragma once

// The Wii host's sound (docs/runtime/wii/audio.md): each buffer the audio interface's DMA plays (16-bit big-endian
// stereo at 32 kHz, what AX's final mix writes) queued to the host's audio device through SDL.
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace wii::audio_out
{
    constexpr uint32_t SampleRate = 32000;
    // Past this much queued (the host's timers running ahead of the device), a buffer is dropped rather than letting
    // the delay grow.
    constexpr uint32_t MostQueuedMs = 250;
    // What the device starts from, and refills to after running dry: more than the guest runs without a safe point (up
    // to ~75 ms, waiting on the time base in a cutscene) and the device takes at once (~23 ms, CoreAudio).
    constexpr uint32_t ReserveMs = 100;
    // The most the device's rate is trimmed by to keep the queue at the reserve: 0.2 %, a few cents of pitch.
    constexpr float MostTrim = 0.002f;
    // The device's rate (1: as is) for a queue of `queuedMs` on average.
    float RateFor(float queuedMs);

    // Big-endian 16-bit samples to the host's order.
    void ToHost(const uint8_t* bigEndian, size_t bytes, int16_t* out);

    // The device opened (SDL's audio started if it is not); false, logged, when there is none: the game then runs
    // silent.
    bool Start();
    void Stop();

    // The launcher's volume ([<game>.audio] volume) in percent: 100 when missing, not a number or over 100, as the
    // Xbox 360 host reads it.
    uint32_t VolumeOf(std::string_view setting);
    // The output's volume in percent, linear like the Xbox 360 host's (100 plays the samples as AX mixed them); kept
    // for a later Start.
    void SetVolume(uint32_t percent);

    // One buffer, from any thread; ignored before Start, dropped when MostQueuedMs is queued already. The device plays
    // once ReserveMs is queued, and waits for it again after running dry.
    void Play(const uint8_t* bigEndian, size_t bytes);

    // What the device has not played yet, in bytes of host samples (the tests'); 0 with no device.
    uint32_t Queued();
    uint64_t Dropped();
    float Gain(); // the device's gain (the tests'); the volume's when there is no device
}
