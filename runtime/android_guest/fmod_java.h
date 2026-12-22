#pragma once

#include <cstddef>
#include <cstdint>

// FMOD's Java output (org.fmod.FMODAudioDevice), played on the sound device once FMOD opens it.
namespace android::fmodjava
{
    void Start(); // once the game registered the class's natives
    size_t Take(uint8_t* to, size_t size); // for the sound device's thread: 16-bit stereo, less when FMOD is late
}
