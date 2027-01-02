#pragma once

// The whole of a piece of a game file, or false. A read that fails for a moment is tried again (read_fully.h): the
// games take a failed read of their disc for good, and wait or go on with an empty buffer.
#include "platform/platform.h"
#include "read_fully.h"
#include <atomic>
#include <cstdio>

namespace disc
{
    inline std::atomic<uint32_t> g_testReadFailures{ 0 }; // a test's: the next reads that fail

    inline bool ReadWhole(PlatformFile file, uint64_t offset, uint8_t* out, uint64_t size)
    {
        while (size != 0)
        {
            const uint32_t piece = uint32_t(std::min<uint64_t>(size, 1u << 30));
            const readfully::Result result = readfully::Read(
                out, piece, offset,
                [&](uint8_t* into, uint32_t bytes, uint64_t at) -> int64_t {
                    if (g_testReadFailures != 0)
                        return g_testReadFailures--, -1;
                    return PlatformReadFile(file, into, bytes, at);
                },
                PlatformLastError);
            static std::atomic<uint32_t> logged{ 0 };
            if (result.failures != 0 && logged++ < 50)
                fprintf(stderr, "[file] read @%llu len %u: %u failed attempt(s), system error %d; %s\n",
                    static_cast<unsigned long long>(offset), piece, result.failures, result.error,
                    result.bytes == piece ? "read in full on a retry"
                                          : "not read: is the game file's drive still there?");
            if (result.bytes != piece)
                return false;
            out += piece;
            offset += piece;
            size -= piece;
        }
        return true;
    }
}
