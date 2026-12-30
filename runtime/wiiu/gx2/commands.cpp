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

    bool ReadRegisterList(const uint8_t* list, uint32_t bytes, RegisterList& out)
    {
        constexpr uint32_t SetContextRegister = 0x69, DepthScale = 0x113, DepthOffset = 0x114, ClipControl = 0x204;
        const auto word = [&](uint32_t i) {
            uint32_t value;
            memcpy(&value, list + i * 4, 4);
            return __builtin_bswap32(value);
        };
        float scale = 0, offset = 0;
        const uint32_t count = bytes / 4;
        for (uint32_t i = 0; i < count;)
        {
            const uint32_t header = word(i);
            const uint32_t length = ((header >> 16) & 0x3FFF) + 1;
            if (header >> 30 != 3 || ((header >> 8) & 0xFF) != SetContextRegister || i + 1 + length > count)
                return false;
            for (uint32_t j = 0; j + 1 < length; j++)
            {
                const uint32_t value = word(i + 2 + j);
                switch (word(i + 1) + j)
                {
                case DepthScale:
                    memcpy(&scale, &value, 4);
                    out.depth = true;
                    break;
                case DepthOffset: memcpy(&offset, &value, 4); break;
                case ClipControl:
                    out.clip = true;
                    out.clipControl = ((value >> 22 & 1) ^ 1) | ((value >> 26 & 1) ^ 1) << 1 | (value >> 19 & 1) << 2;
                    break;
                default: return false;
                }
            }
            i += 1 + length;
        }
        out.nearZ = offset - scale;
        out.farZ = offset + scale;
        return true;
    }
}
