#include "netplay/delivery.h"
#include "host/env.h"
#include "netplay/clock.h"
#include "netplay/scheduler.h"
#include "netplay/state_hash.h"
#include <algorithm>
#include <string_view>

namespace netplay
{
    std::atomic<bool> g_flipping{ false };
    Deliveries g_vblankDeliveries(60, 1);
    Deliveries g_audioDeliveries(48000, 256); // one audio period is 256 samples at 48 kHz

    void DeliverFrame(uint32_t blanks, Clock& clock, Scheduler& scheduler, Deliveries& vblanks, Deliveries& audio,
        const std::function<bool()>& interruptsDone)
    {
        for (uint32_t part = 0; part < std::max(blanks, 1u) * Clock::BlankParts; part++)
        {
            if (part > 0)
                clock.NextPart();
            const uint64_t audioGranted = audio.GrantParts(1);
            const uint64_t vblanksGranted = vblanks.Grant(part % Clock::BlankParts == 0 ? 1 : 0);
            const auto done = [&] {
                return interruptsDone() && vblanks.Complete(vblanksGranted) && audio.Complete(audioGranted);
            };
            scheduler.Block([&done] { return done(); }); // one reference: std::function allocates for more
        }
    }

    bool FrameDelivery()
    {
        static const bool frame = [] {
            const char* value = arkeyanenv::Get("ARKEYAN_NETPLAY_DELIVERY");
            return Enabled() && value && std::string_view(value) == "frame";
        }();
        return frame;
    }

    uint64_t Deliveries::Digest(uint64_t hash)
    {
        std::lock_guard lock(m_mutex);
        for (const uint64_t word : { uint64_t(m_started), m_granted, m_taken, m_done, m_remainder })
            hash = Mix(hash, word);
        return hash;
    }

    void Deliveries::Start()
    {
        {
            std::lock_guard lock(m_mutex);
            m_started = true;
            m_taken = m_done = m_granted;
        }
        m_doneSignal.notify_all();
    }

    uint64_t Deliveries::GrantSteps(uint64_t steps) { return GrantParts(steps * Clock::BlankParts); }

    uint64_t Deliveries::GrantParts(uint64_t parts)
    {
        std::lock_guard lock(m_mutex);
        m_remainder += parts * m_numerator;
        const uint64_t unit = 60 * Clock::BlankParts * m_divisor;
        m_granted += m_remainder / unit;
        m_remainder %= unit;
        return m_granted;
    }

    uint64_t Deliveries::Grant(uint64_t count)
    {
        std::lock_guard lock(m_mutex);
        m_granted += count;
        return m_granted;
    }

    bool Deliveries::TryTake()
    {
        std::lock_guard lock(m_mutex);
        if (m_taken == m_granted)
            return false;
        ++m_taken;
        return true;
    }

    void Deliveries::Done()
    {
        {
            std::lock_guard lock(m_mutex);
            ++m_done;
        }
        m_doneSignal.notify_all();
    }

    bool Deliveries::Complete(uint64_t granted)
    {
        std::lock_guard lock(m_mutex);
        return !m_started || m_done >= granted;
    }

    bool Deliveries::WaitDone(uint64_t granted, std::chrono::nanoseconds timeout)
    {
        std::unique_lock lock(m_mutex);
        return m_doneSignal.wait_for(lock, timeout, [&] { return !m_started || m_done >= granted; });
    }
}
