#pragma once

// A request to a service, as the calling thread wrote it at its thread-local storage + 0x80, and the answer written
// over it: the header (command id, normal words, translated words), then the words.
#include "kernel.h"
#include <initializer_list>

namespace ctr
{
    class Ipc
    {
    public:
        Ipc(uint8_t* base, uint32_t threadLocal) : m_base(base), m_at(threadLocal + 0x80) {}

        uint32_t Header() const { return Word(0); }
        uint16_t Command() const { return uint16_t(Word(0) >> 16); }
        uint32_t Word(uint32_t i) const { return arm::Load<uint32_t>(m_base, m_at + i * 4); }
        uint64_t Double(uint32_t i) const { return Word(i) | uint64_t(Word(i + 1)) << 32; }
        uint8_t* Base() const { return m_base; }

        // The answer: result, then the normal words, then the translated ones (handle descriptors, buffers).
        void Reply(uint32_t result, std::initializer_list<uint32_t> normal = {},
            std::initializer_list<uint32_t> translated = {})
        {
            arm::Store<uint32_t>(m_base, m_at,
                uint32_t(Command()) << 16 | uint32_t(normal.size() + 1) << 6 | uint32_t(translated.size()));
            uint32_t i = 1;
            arm::Store<uint32_t>(m_base, m_at + 4 * i++, result);
            for (const uint32_t word : normal)
                arm::Store<uint32_t>(m_base, m_at + 4 * i++, word);
            for (const uint32_t word : translated)
                arm::Store<uint32_t>(m_base, m_at + 4 * i++, word);
        }

        // Descriptors: handles copied or moved (count of them), a static buffer, a mapped buffer.
        static constexpr uint32_t CopyHandles(uint32_t count) { return (count - 1) << 26; }
        static constexpr uint32_t MoveHandles(uint32_t count) { return (count - 1) << 26 | 0x10; }
        static constexpr uint32_t StaticBuffer(uint32_t size, uint32_t id) { return size << 14 | id << 10 | 2; }

        // A request's buffer: the address after a static or mapped descriptor at word i, and its size.
        uint32_t BufferAddress(uint32_t i) const { return Word(i + 1); }
        uint32_t BufferSize(uint32_t i) const
        {
            const uint32_t descriptor = Word(i);
            return (descriptor & 0xF) == 2 ? descriptor >> 14 : descriptor >> 4;
        }

        // Where the calling thread receives static buffer id (its descriptors at thread-local storage + 0x180).
        uint32_t ReceiveBuffer(uint32_t id) const { return Word(0x40 + id * 2 + 1); }

    private:
        uint8_t* m_base;
        uint32_t m_at;
    };
}
