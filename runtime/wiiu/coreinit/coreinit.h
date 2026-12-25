#pragma once

// The operating system's side of the Wii U host: threads, synchronisation, heaps, time (docs/runtime/wiiu/).
#include <cstdint>
#include <string>
#include <vector>

namespace wiiu::coreinit
{
    // Once the image is loaded and its glue registered: the heaps and the library data the game reads.
    void Init();
    // Starts the game's main thread at `entry` (core 1, priority 16, as the console's loader). The game ends when it
    // returns.
    void StartMain(uint32_t entry, const std::vector<std::string>& arguments);

    // The live guest threads: name, state, what each waits on, where it was called from. For a stall report.
    void PrintThreads(const char* tag);
    // The calling guest thread's line, for a crash report.
    void PrintCurrentThread(const char* tag);
    uint32_t RunningThreads(); // started and not ended
}
