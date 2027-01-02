#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>

// frame_rate.cpp's parts that need no game.
namespace lostislands
{
    // The main loop's wait: from one deadline to the next, so that a late frame does not slow the ones after it.
    class FramePace
    {
    public:
        explicit FramePace(int rate) : m_frame(1'000'000'000 / uint64_t(rate)) {}
        // Nanoseconds to wait before the next frame starts. A loop already more than a frame late starts over from now.
        uint64_t Wait(uint64_t now)
        {
            m_next += m_frame;
            if (m_next + m_frame < now || m_next > now + 2 * m_frame)
                m_next = now;
            return m_next > now ? m_next - now : 0;
        }

    private:
        uint64_t m_frame, m_next = 0;
    };

    // A menu's list keeps its speed in pixels a frame: at 60 it moves in one frame of two, as it would at 30.
    class ListPace
    {
    public:
        // Whether the lists move in this frame. `seconds` is then the time since they last did.
        bool Step(uint64_t now)
        {
            const uint64_t passed = now - m_last;
            if (passed < 25'000'000) // nearer to one frame of 60 than to two
                return false;
            seconds = std::min(float(double(passed) / 1e9), 0.1f);
            m_last = now;
            return true;
        }
        float seconds = 0;

    private:
        uint64_t m_last = 0;
    };

    // Replaces a number in a script method's CIL: every "ldc.r4 from", a 32-bit float.
    inline int ReplaceFloat(std::span<uint8_t> code, float from, float to)
    {
        int found = 0;
        for (size_t i = 0; i + 5 <= code.size(); i++)
            if (float value; code[i] == 0x22 && (memcpy(&value, &code[i + 1], 4), value == from))
            {
                memcpy(&code[i + 1], &to, 4);
                found++;
            }
        return found;
    }
    // The same for "ldc.i4.s from", a small integer.
    inline int ReplaceInteger(std::span<uint8_t> code, int8_t from, int8_t to)
    {
        int found = 0;
        for (size_t i = 0; i + 2 <= code.size(); i++)
            if (code[i] == 0x1F && code[i + 1] == uint8_t(from))
            {
                code[i + 1] = uint8_t(to);
                found++;
            }
        return found;
    }
    // And for "ldc.i4.0" to "ldc.i4.8" before a division.
    inline int ReplaceDivisor(std::span<uint8_t> code, int from, int to)
    {
        int found = 0;
        for (size_t i = 0; i + 2 <= code.size(); i++)
            if (code[i] == 0x16 + from && code[i + 1] == 0x5B)
            {
                code[i] = uint8_t(0x16 + to);
                found++;
            }
        return found;
    }
}
