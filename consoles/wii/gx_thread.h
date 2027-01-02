#pragma once

#include "wii/gx_fifo.h"
#include <condition_variable>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace wii::gx
{
    class GpQueue
    {
    public:
        using Callback = void (*)(void* context, uint32_t value);
        static constexpr size_t DefaultCapacity = 65536;

        explicit GpQueue(CommandProcessor& processor, bool threaded = true, size_t capacity = DefaultCapacity);
        ~GpQueue();
        GpQueue(const GpQueue&) = delete;
        GpQueue& operator=(const GpQueue&) = delete;

        bool Line(uint8_t* base, std::span<const uint8_t, GatherLine> bytes, bool linked);
        // Zero means shutdown has closed admission; accepted markers have increasing sequence numbers.
        uint64_t Marker(Callback callback = nullptr, void* context = nullptr, uint32_t value = 0);
        void Wait(uint64_t sequence);
        void Drain();
        void Shutdown();

    private:
        struct Entry
        {
            uint8_t bytes[GatherLine] = {};
            void* context = nullptr;
            Callback callback = nullptr;
            uint32_t value = 0;
            bool line = false, linked = false;
        };

        uint64_t Push(const Entry& entry);
        void Execute(const Entry& entry);
        void Run();

        CommandProcessor& m_processor;
        const bool m_threaded;
        std::vector<Entry> m_entries;
        std::mutex m_mutex, m_shutdownMutex;
        std::condition_variable m_changed;
        size_t m_read = 0, m_write = 0, m_size = 0;
        uint64_t m_submitted = 0, m_completed = 0;
        bool m_closing = false;
        std::thread m_worker;
    };

    GpQueue& Queue();
    void DrawDone();
    void SetDrawSync(uint8_t* base, uint16_t token);
    void QueueMarker(uint8_t* base, GpQueue::Callback callback, uint32_t value);
    void FlushGather();
}
