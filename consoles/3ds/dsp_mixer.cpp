#include "dsp_mixer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace ctr::dsp
{
    namespace
    {
        uint16_t Word(const uint8_t* p) { return uint16_t(p[0] | (uint16_t(p[1]) << 8)); }
        // Addresses, counts and positions keep their high half first; the flags and floats do not.
        uint32_t Long(const uint8_t* p) { return (uint32_t(Word(p)) << 16) | Word(p + 2); }
        uint32_t Flags(const uint8_t* p) { return Word(p) | (uint32_t(Word(p + 2)) << 16); }
        float Float(const uint8_t* p)
        {
            uint32_t bits = Flags(p);
            float value;
            std::memcpy(&value, &bits, sizeof(value));
            return std::isfinite(value) ? value : 0;
        }
        void PutWord(uint8_t* p, uint16_t value)
        {
            p[0] = uint8_t(value);
            p[1] = uint8_t(value >> 8);
        }
        void PutLong(uint8_t* p, uint32_t value)
        {
            PutWord(p, uint16_t(value >> 16));
            PutWord(p + 2, uint16_t(value));
        }
        int16_t Clip(double value) { return int16_t(std::clamp(value, -32768.0, 32767.0)); }
    }

    Mixer::Mixer(uint8_t* dataRam, Memory memory) : m_ram(dataRam), m_memory(std::move(memory)) {}

    Mixer::Buffer Mixer::ReadBuffer(const uint8_t* p, bool embedded, uint16_t format)
    {
        Buffer b;
        b.address = Long(p) & ~3u; // the low bits are flags: some programs set one on every ADPCM buffer
        b.count = Long(p + 4);
        b.predictor = p[8];
        b.history1 = int16_t(Word(p + 10));
        b.history2 = int16_t(Word(p + 12));
        b.context = embedded ? (Word(p + 14) & 1) != 0 : p[14] != 0;
        b.loop = embedded ? (Word(p + 14) & 2) != 0 : p[15] != 0;
        b.id = Word(p + 16);
        unsigned channels = (format & 3) == 2 ? 2 : 1;
        unsigned codec = (format >> 2) & 3;
        uint64_t size = codec == 2 ? ((uint64_t(b.count) + 13) / 14) * 8 * channels
                                   : uint64_t(b.count) * channels * (codec == 1 ? 2 : 1);
        if (codec < 3 && b.count && b.address >= 0x20000000 && b.address < 0x28000000 &&
            size <= uint64_t(0x28000000 - b.address) && m_memory)
            b.bytes = m_memory(b.address, size_t(size));
        b.pending = b.bytes != nullptr;
        return b;
    }

    void Mixer::Start(Cursor& c, const Buffer& b)
    {
        c.buffer = b;
        c.position = 0;
        c.id = b.id;
        c.active = b.bytes && b.count;
        if (b.context)
        {
            c.history1.fill(b.history1);
            c.history2.fill(b.history2);
        }
        c.initialHistory1 = c.history1;
        c.initialHistory2 = c.history2;
    }

    void Mixer::Next(Cursor& c)
    {
        if (c.buffer.bytes && c.position < c.buffer.count)
        {
            c.position++;
            if (c.position < c.buffer.count)
                return;
        }
        if (c.buffer.loop && c.buffer.count)
        {
            Start(c, c.buffer);
            return;
        }
        for (unsigned i = 0; i < 4; ++i)
        {
            unsigned slot = (c.next + i) % 4;
            if (c.queue[slot].pending)
            {
                Buffer b = c.queue[slot];
                c.queue[slot].pending = false;
                c.next = (slot + 1) % 4;
                Start(c, b);
                c.changed = true;
                return;
            }
        }
        c.active = false;
        c.changed = true;
        c.last = std::exchange(c.id, uint16_t(0));
    }

    std::array<int16_t, 2> Mixer::Decode(const Source& s, Cursor& c)
    {
        std::array<int16_t, 2> result{};
        if (!c.active)
            return result;
        unsigned channels = (s.format & 3) == 2 ? 2 : 1;
        unsigned codec = (s.format >> 2) & 3;
        for (unsigned ch = 0; ch < channels; ++ch)
        {
            size_t index = size_t(c.position) * channels + ch;
            if (codec == 0)
                result[ch] = int16_t(int8_t(c.buffer.bytes[index]) * 256);
            else if (codec == 1)
                result[ch] = int16_t(Word(c.buffer.bytes + index * 2));
            else if (codec == 2)
            {
                size_t block = size_t(c.position / 14) * channels + ch;
                const uint8_t* bytes = c.buffer.bytes + block * 8;
                uint8_t ps = c.position < 14 && c.buffer.context ? c.buffer.predictor : bytes[0];
                unsigned predictor = (ps >> 4) & 7;
                unsigned sample = c.position % 14;
                int nibble = (bytes[1 + sample / 2] >> ((sample & 1) ? 0 : 4)) & 15;
                if (nibble >= 8)
                    nibble -= 16;
                int64_t value = int64_t(nibble) * (1 << (ps & 15)) * 2048 +
                                int64_t(s.coefficients[predictor * 2]) * c.history1[ch] +
                                int64_t(s.coefficients[predictor * 2 + 1]) * c.history2[ch] + 1024;
                // Floor division preserves the DSP's signed shift for negative predictions.
                int64_t rounded = value >= 0 ? value / 2048 : -((-value + 2047) / 2048);
                result[ch] = Clip(double(rounded));
                c.history2[ch] = c.history1[ch];
                c.history1[ch] = result[ch];
            }
        }
        if (channels == 1)
            result[1] = result[0];
        return result;
    }

    void Mixer::Configure(Source& s, uint8_t* p, const uint8_t* coefficients)
    {
        uint32_t dirty = Flags(p);
        auto& c = s.cursor;
        if (dirty & (DirtyFormat | DirtyEmbedded)) // programs send the format with the embedded buffer alone
            s.format = Word(p + 180);
        if (dirty & DirtyCoefficients)
            for (unsigned i = 0; i < 16; ++i)
                s.coefficients[i] = int16_t(Word(coefficients + i * 2));
        if (dirty & DirtyReset)
        {
            c = {};
            s.phase = 0;
        }
        if (dirty & DirtyRestart)
            c.queue = {};
        if (dirty & DirtyInterpolation)
            s.interpolation = p[56];
        if (dirty & DirtyRate)
            s.rate = std::clamp(Float(p + 52), 0.0f, 32.0f);
        for (unsigned mix = 0; mix < 3; ++mix)
            if (dirty & (1u << (25 + mix)))
                for (unsigned ch = 0; ch < 4; ++ch)
                    s.gain[mix * 4 + ch] = std::clamp(Float(p + 4 + (mix * 4 + ch) * 4), -16.0f, 16.0f);
        if (dirty & DirtySync)
            s.sync = Word(p + 162);
        if (dirty & DirtyEmbedded)
        {
            // The embedded format lies between the size and its context.
            uint8_t buffer[20]{};
            std::memcpy(buffer, p + 172, 8);
            std::memcpy(buffer + 8, p + 182, 10);
            Start(c, ReadBuffer(buffer, true, s.format));
            c.next = 0;
            s.phase = 0;
        }
        if (dirty & DirtyQueue)
        {
            uint16_t slots = Word(p + 74);
            for (unsigned i = 0; i < 4; ++i)
                if (slots & (1u << i))
                    c.queue[i] = ReadBuffer(p + 76 + i * 20, false, s.format);
            PutWord(p + 74, 0);
        }
        if (dirty & DirtyLoop)
            c.buffer.loop = (Word(p + 188) & 2) != 0;
        if (dirty & DirtyPosition)
        {
            uint32_t position = std::min(Long(p + 164), c.buffer.count);
            c.history1 = c.initialHistory1;
            c.history2 = c.initialHistory2;
            Start(c, c.buffer);
            if (((s.format >> 2) & 3) == 2)
                while (c.position < position)
                {
                    Decode(s, c);
                    ++c.position;
                }
            else
                c.position = position;
            if (c.position == c.buffer.count)
                c.active = false;
            s.phase = 0;
        }
        if (dirty & DirtyEnable)
            s.enabled = Word(p + 160) != 0;
        if (s.enabled)
        {
            c.active = c.buffer.bytes && c.position < c.buffer.count;
            if (!c.active &&
                std::any_of(c.queue.begin(), c.queue.end(), [](const Buffer& buffer) { return buffer.pending; }))
                Next(c);
        }
        else
            c.active = false;
        PutLong(p, 0);
    }

    void Mixer::Frame(int16_t* out)
    {
        std::fill_n(out, 320, int16_t(0));
        if (!m_ram)
            return;
        uint16_t a = Word(m_ram + 0xBFFF * 2), b = Word(m_ram + 0x1BFFF * 2);
        unsigned read = uint16_t(b - a) < 0x8000 && a != b ? 0x20000 : 0;
        unsigned write = read ^ 0x20000;
        uint8_t* input = m_ram + read;
        uint8_t* output = m_ram + write;
        uint8_t* config = input + 0x9430 * 2;
        const bool published = m_published != (read ? b : a);
        m_published = read ? b : a;
        // The program writes only the fields it flags: in either region the others are stale, or still zero.
        if (Flags(config) & DirtyMaster)
            m_master = std::clamp(Float(config + 4), 0.0f, 16.0f);
        PutLong(config, 0);
        std::array<std::array<double, 2>, 160> mix{};
        for (unsigned i = 0; i < m_sources.size(); ++i)
        {
            auto& s = m_sources[i];
            auto& c = s.cursor;
            Configure(s, input + 0x9E92 * 2 + i * 192, input + 0xA792 * 2 + i * 32);
            for (unsigned n = 0; n < 160 && c.active; ++n)
            {
                Cursor preview = c;
                auto first = Decode(s, preview);
                std::array<int16_t, 2> second = first;
                if (s.interpolation != 2 && s.phase != 0)
                {
                    Next(preview);
                    second = Decode(s, preview);
                }
                for (unsigned ch = 0; ch < 2; ++ch)
                {
                    double sample = first[ch] + (second[ch] - first[ch]) * (s.interpolation == 2 ? 0 : s.phase);
                    // The main mix's front and back; the two auxiliary mixes feed effects that are not done.
                    const double gain = double(s.gain[ch]) + s.gain[ch + 2];
                    mix[n][ch] += sample * gain;
                }
                s.phase += s.rate;
                while (s.phase >= 1 && c.active)
                {
                    Decode(s, c);
                    Next(c);
                    s.phase -= 1;
                }
            }
            // One status for each configuration: a late program may still be reading the last. Rewritten under it, the
            // two sides of a stereo sound would tell it of different buffers.
            if (!published)
                continue;
            uint8_t* status = output + 0x8680 * 2 + i * 12;
            status[0] = uint8_t(c.active);
            status[1] = uint8_t(c.changed);
            PutWord(status + 2, s.sync);
            PutLong(status + 4, c.position);
            PutWord(status + 8, c.id);
            PutWord(status + 10, c.last);
            c.changed = false;
        }
        for (unsigned n = 0; n < 160; ++n)
        {
            double left = mix[n][0] * m_master, right = mix[n][1] * m_master;
            out[n * 2] = Clip(left);
            out[n * 2 + 1] = Clip(right);
            PutWord(output + 0x8540 * 2 + n * 2, uint16_t(out[n * 2]));
            PutWord(output + 0x8540 * 2 + 320 + n * 2, uint16_t(out[n * 2 + 1]));
        }
        // The counters are the program's: it raises a region's once it has written it whole.
        std::fill_n(output + 0x8400 * 2, 32, uint8_t(0));
    }
}
