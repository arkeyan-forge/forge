#include "wii/gx_thread.h"
#include "host/env.h"
#include <algorithm>
#include <cstring>
#include <memory>

namespace wii::gx
{
    GpQueue::GpQueue(CommandProcessor& processor, bool threaded, size_t capacity)
        : m_processor(processor), m_threaded(threaded), m_entries(threaded ? std::max(size_t(1), capacity) : 0)
    {
        if (m_threaded)
            m_worker = std::thread([this] { Run(); });
    }

    GpQueue::~GpQueue() { Shutdown(); }

    uint64_t GpQueue::Push(const Entry& entry)
    {
        if (!m_threaded)
        {
            std::lock_guard lock(m_mutex);
            if (m_closing)
                return 0;
            const uint64_t sequence = ++m_submitted;
            Execute(entry);
            m_completed = sequence;
            return sequence;
        }
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this] { return m_closing || m_size < m_entries.size(); });
        if (m_closing)
            return 0;
        m_entries[m_write] = entry;
        m_write = (m_write + 1) % m_entries.size();
        ++m_size;
        const uint64_t sequence = ++m_submitted;
        lock.unlock();
        m_changed.notify_all();
        return sequence;
    }

    bool GpQueue::Line(uint8_t* base, std::span<const uint8_t, GatherLine> bytes, bool linked)
    {
        Entry entry;
        std::copy(bytes.begin(), bytes.end(), entry.bytes);
        entry.context = base;
        entry.line = true;
        entry.linked = linked;
        return Push(entry) != 0;
    }

    uint64_t GpQueue::Marker(Callback callback, void* context, uint32_t value)
    {
        Entry entry;
        entry.callback = callback;
        entry.context = context;
        entry.value = value;
        return Push(entry);
    }

    void GpQueue::Execute(const Entry& entry)
    {
        if (entry.line)
        {
            m_processor.CountLine();
            if (entry.linked)
                m_processor.Feed(static_cast<uint8_t*>(entry.context), entry.bytes, GatherLine);
        }
        else
        {
            if (m_processor.onFinish)
                m_processor.onFinish();
            if (entry.callback != nullptr)
                entry.callback(entry.context, entry.value);
        }
    }

    void GpQueue::Run()
    {
        std::unique_lock lock(m_mutex);
        for (;;)
        {
            m_changed.wait(lock, [this] { return m_closing || m_size != 0; });
            if (m_size == 0)
                return;
            const Entry entry = m_entries[m_read];
            m_read = (m_read + 1) % m_entries.size();
            --m_size;
            lock.unlock();
            m_changed.notify_all();
            Execute(entry);
            lock.lock();
            ++m_completed;
            m_changed.notify_all();
        }
    }

    void GpQueue::Wait(uint64_t sequence)
    {
        if (sequence == 0 || !m_threaded)
            return;
        std::unique_lock lock(m_mutex);
        m_changed.wait(lock, [this, sequence] { return m_completed >= sequence; });
    }

    void GpQueue::Drain()
    {
        std::unique_lock lock(m_mutex);
        const uint64_t sequence = m_submitted;
        m_changed.wait(lock, [this, sequence] { return m_completed >= sequence; });
    }

    void GpQueue::Shutdown()
    {
        std::lock_guard shutdownLock(m_shutdownMutex);
        {
            std::lock_guard lock(m_mutex);
            m_closing = true;
        }
        m_changed.notify_all();
        if (m_worker.joinable())
            m_worker.join();
    }

    GpQueue& Queue()
    {
        // Guest host threads remain alive until process exit, beyond static destruction.
        static auto* queue = std::make_unique<GpQueue>(Processor(),
            [] {
                const char* value = arkeyanenv::Get("ARKEYAN_WII_GP_THREAD");
                return value == nullptr || strcmp(value, "0") != 0;
            }())
                                 .release();
        return *queue;
    }

    void DrawDone()
    {
        FlushGather();
        const uint64_t marker = Queue().Marker(nullptr, nullptr, 0);
        Queue().Wait(marker);
    }

    void QueueMarker(uint8_t* base, GpQueue::Callback callback, uint32_t value)
    {
        FlushGather();
        Queue().Marker(callback, base, value);
    }

    void SetDrawSync(uint8_t* base, uint16_t token)
    {
        QueueMarker(
            base,
            [](void* context, uint32_t value) {
                constexpr uint32_t PixelEngineToken = 0xCC00100E;
                auto* memory = static_cast<uint8_t*>(context);
                memory[PixelEngineToken] = uint8_t(value >> 8);
                memory[PixelEngineToken + 1] = uint8_t(value);
            },
            token);
    }
}
