#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace ctr::dsp
{
    using Memory = std::function<const uint8_t*(uint32_t physical, size_t size)>;

    // A source's dirty flags, a little-endian u32 at its configuration's start: what the program changed since the
    // last frame.
    enum Dirty : uint32_t
    {
        DirtyFormat = 1u << 0,
        DirtyCoefficients = 1u << 2,
        DirtyRestart = 1u << 4, // a new sound: the buffers the last one left queued are dropped
        DirtyEnable = 1u << 16,
        DirtyInterpolation = 1u << 17,
        DirtyRate = 1u << 18,
        DirtyQueue = 1u << 19,
        DirtyLoop = 1u << 20,
        DirtyPosition = 1u << 21,
        DirtyGains = 7u << 25, // one bit per mix
        DirtySync = 1u << 28,
        DirtyReset = 1u << 29,
        DirtyEmbedded = 1u << 30,
    };

    constexpr uint32_t DirtyMaster = 1u << 16; // of the DSP configuration's flags: its master volume

    class Mixer
    {
    public:
        Mixer(uint8_t* dataRam, Memory memory);
        void Frame(int16_t* out);
        uint32_t Playing() const // sources, after the last frame
        {
            return uint32_t(
                std::ranges::count_if(m_sources, [](const Source& source) { return source.cursor.active; }));
        }

    private:
        struct Buffer
        {
            uint32_t address = 0, count = 0;
            uint16_t id = 0;
            uint8_t predictor = 0;
            int16_t history1 = 0, history2 = 0;
            bool context = false, loop = false, pending = false;
            const uint8_t* bytes = nullptr;
        };
        struct Cursor
        {
            Buffer buffer;
            std::array<Buffer, 4> queue{};
            uint32_t position = 0;
            uint16_t id = 0, last = 0; // of the buffer playing, 0 for none; of the last one that ran out with no next
            unsigned next = 0;
            std::array<int16_t, 2> history1{}, history2{}, initialHistory1{}, initialHistory2{};
            bool active = false, changed = false;
        };
        struct Source
        {
            Cursor cursor;
            std::array<float, 12> gain{};
            std::array<int16_t, 16> coefficients{};
            double phase = 0;
            float rate = 1;
            uint16_t format = 0, sync = 0;
            uint8_t interpolation = 0;
            bool enabled = false;
        };
        uint8_t* m_ram;
        Memory m_memory;
        std::array<Source, 24> m_sources{};
        float m_master = 1;
        int32_t m_published = -1; // the frame counter of the configurations read last

        Buffer ReadBuffer(const uint8_t* p, bool embedded, uint16_t format);
        void Configure(Source& source, uint8_t* config, const uint8_t* coefficients);
        static void Start(Cursor& cursor, const Buffer& buffer);
        static void Next(Cursor& cursor);
        static std::array<int16_t, 2> Decode(const Source& source, Cursor& cursor);
    };
}
