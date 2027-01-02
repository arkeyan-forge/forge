#pragma once

#include <cstddef>
#include <cstdint>

// OpenSL ES, Android's sound library: what a game needs to play one stream of PCM through a buffer queue.
namespace android::opensl
{
    constexpr const char* Library = "libOpenSLES.so";
    uint32_t Symbol(const char* name); // dlsym's answer, 0 when it is not here

    // Takes what the game queued, for the sound device's thread. Less than `size` bytes when the game is late.
    size_t Take(uint8_t* to, size_t size);

    // sound.cpp: plays what `take` gives, 16-bit samples.
    void SetVolume(float volume); // 0 to 1, before StartSound
    void StartSound(int rate, int channels, size_t (*take)(uint8_t* to, size_t size) = Take);
}
