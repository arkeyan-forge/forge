#include "wiiu/gx2/commands.h"
#include <cstdio>
#include <cstring>

namespace wiiu::gx2
{
    thread_local Recorder t_recorder;

    void Recorder::Begin(uint8_t* buffer, uint32_t bytes) { *this = { buffer, bytes & ~31u, 0, false }; }

    bool Recorder::Write(const uint32_t* words, uint32_t count)
    {
        if (overflowed || count > (capacity - used) / 4)
        {
            if (!overflowed)
                fprintf(
                    stderr, "[wiiu] gx2: a display list of %u bytes is full: the rest of it is dropped\n", capacity);
            overflowed = true;
            return false;
        }
        memcpy(memory + used, words, size_t(count) * 4);
        used += count * 4;
        return true;
    }

    uint32_t Recorder::End()
    {
        const uint32_t bytes = (used + 31) & ~31u;
        memset(memory + used, 0, bytes - used);
        *this = {};
        return bytes;
    }
}
