#include "netplay/scheduler.h"
#include "host/env.h"
#include "host/log_problem.h"
#include "netplay/events.h"
#include "netplay/session_runtime.h"
#include "netplay/state_hash.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace netplay
{
    const bool g_cooperative = [] {
        const char* schedule = arkeyanenv::Get("ARKEYAN_NETPLAY_SCHEDULE");
        if (!schedule || std::string_view(schedule) != "cooperative")
            return false;
        const char* deterministic = arkeyanenv::Get("ARKEYAN_NETPLAY_DETERMINISTIC");
        const char* delivery = arkeyanenv::Get("ARKEYAN_NETPLAY_DELIVERY");
        if (!deterministic || std::string_view(deterministic) != "1" || !delivery ||
            std::string_view(delivery) != "frame")
        {
            if (Online())
                return false;
            fprintf(stderr, "[netplay] refused: cooperative scheduling requires deterministic=1 and delivery=frame\n");
            LogExit(1);
        }
        return true;
    }();

    struct Scheduler::Context
    {
        enum class State
        {
            Suspended,
            Runnable,
            Running,
            Blocked,
            Exited
        };
        State state = State::Suspended;
        Id next = None;
        uint64_t deadline = UINT64_MAX;
        uint32_t reads = 0;
        uint64_t heldNs = 0; // time holding the baton since the last [perf] report
        std::function<bool()> ready;
        std::function<void()> location, capture;
        std::condition_variable turn; // notified when this context becomes the holder
    };

    thread_local Scheduler* Scheduler::t_scheduler = nullptr;
    thread_local Scheduler::Id Scheduler::t_context = None;

    Scheduler::Scheduler(Clock& clock, bool enabled)
        : m_clock(clock),
          m_enabled(enabled),
          m_handover(std::chrono::steady_clock::now()),
          m_since(m_handover),
          m_reported(m_handover)
    {
        if (enabled)
            m_watchdog = std::jthread([this](const std::stop_token& stop) {
                std::unique_lock lock(m_mutex);
                while (!stop.stop_requested())
                {
                    m_changed.wait_for(lock, std::chrono::milliseconds(100));
                    ReportHolds();
                    if (m_networkWait || m_contexts.empty() ||
                        std::chrono::steady_clock::now() - m_handover < std::chrono::seconds(2))
                        continue;
                    fprintf(stderr, "[netplay] scheduler watchdog: holder %u, no handover for 2 s\n", m_holder);
                    if (m_holder != None && m_contexts[m_holder - 1]->location)
                        m_contexts[m_holder - 1]->location();
                    constexpr const char* States[] = { "suspended", "runnable", "running", "blocked", "exited" };
                    for (size_t i = 0; i < m_contexts.size(); ++i)
                        fprintf(stderr, "[netplay] context %zu: %s deadline %llu\n", i + 1,
                            States[unsigned(m_contexts[i]->state)],
                            static_cast<unsigned long long>(m_contexts[i]->deadline));
                    m_handover = std::chrono::steady_clock::now();
                }
            });
    }

    Scheduler::~Scheduler()
    {
        m_watchdog.request_stop();
        m_changed.notify_all();
    }

    void Scheduler::NetworkWait(bool waiting)
    {
        std::lock_guard lock(m_mutex);
        // The network deliberately holds the guest baton; a missing peer is diagnosed by the session timeout.
        m_networkWait = waiting;
        m_handover = std::chrono::steady_clock::now();
    }

    bool Scheduler::Active() const { return m_enabled && t_scheduler == this; }

    void Scheduler::Queue(Id id)
    {
        auto& context = *m_contexts[id - 1];
        context.state = Context::State::Runnable;
        context.next = None;
        if (m_tail != None)
            m_contexts[m_tail - 1]->next = id;
        else
            m_head = id;
        m_tail = id;
    }

    Scheduler::Id Scheduler::Register(bool runnable)
    {
        if (!m_enabled)
            return None;
        std::lock_guard lock(m_mutex);
        m_contexts.push_back(std::make_unique<Context>());
        const Id id = Id(m_contexts.size());
        if (runnable)
            Queue(id);
        if (m_holder == None)
            Dispatch();
        return id;
    }

    void Scheduler::Wake()
    {
        // Reserve signals under the signaller's baton; resetting an event cannot undo a completed wait.
        for (Id id = 1; id <= m_contexts.size(); ++id)
        {
            auto& context = *m_contexts[id - 1];
            if (context.state != Context::State::Blocked)
                continue;
            if ((context.ready && context.ready()) || context.deadline <= m_clock.Elapsed())
            {
                context.ready = {};
                context.deadline = UINT64_MAX;
                Queue(id);
            }
        }
    }

    void Scheduler::Signal()
    {
        if (!Active())
            return;
        std::lock_guard lock(m_mutex);
        Wake();
    }

    void Scheduler::AdvanceToNextDeadline()
    {
        uint64_t deadline = UINT64_MAX;
        for (const auto& context : m_contexts)
            if (context->state == Context::State::Blocked)
                deadline = std::min(deadline, context->deadline);
        if (deadline == UINT64_MAX)
            return;
        if (g_events.load(std::memory_order_acquire))
        {
            const uint64_t now = m_clock.Elapsed();
            NoteEvent("idle", std::to_string(deadline > now ? deadline - now : 0));
        }
        m_clock.AdvanceTo(deadline);
        Wake();
    }

    // Every 10 s (ARKEYAN_PERF_LOG=0 turns it off): the share of the wall time each guest context held the baton, the
    // three longest by id, and the share nobody held it (every context waiting for the host: the GPU, a sleep). One
    // context at a time is the serial part a parallel guest would remove.
    void Scheduler::ReportHolds()
    {
        static const bool enabled =
            arkeyanenv::Get("ARKEYAN_PERF_LOG") == nullptr || atoi(arkeyanenv::Get("ARKEYAN_PERF_LOG")) != 0;
        const auto now = std::chrono::steady_clock::now();
        const double window = double(std::chrono::duration_cast<std::chrono::nanoseconds>(now - m_reported).count());
        if (window < 10e9)
            return;
        m_reported = now;
        Id top[3] = {};
        uint64_t held = 0;
        for (Id id = 1; id <= m_contexts.size(); ++id)
        {
            held += m_contexts[id - 1]->heldNs;
            // Insertion into the three longest: a displaced context moves down a slot.
            for (Id candidate = id, i = 0; i < 3 && candidate != None; ++i)
                if (top[i] == None || m_contexts[candidate - 1]->heldNs > m_contexts[top[i] - 1]->heldNs)
                    std::swap(top[i], candidate);
        }
        if (enabled && !m_contexts.empty())
        {
            char tops[96] = "";
            for (size_t i = 0, used = 0; i < 3 && top[i] != None && used < sizeof(tops); ++i)
                used += size_t(snprintf(tops + used, sizeof(tops) - used, "%s%u %.0f %%", i ? ", " : "", top[i],
                    100.0 * double(m_contexts[top[i] - 1]->heldNs) / window));
            fprintf(stderr,
                "[perf] guest contexts: one held the baton %.0f %% of the time (%s; %zu contexts), none %.0f %%\n",
                100.0 * double(held) / window, tops, m_contexts.size(), 100.0 * double(m_idleNs) / window);
        }
        for (const auto& context : m_contexts)
            context->heldNs = 0;
        m_idleNs = 0;
    }

    void Scheduler::Dispatch(Id yielding)
    {
        const Id previousHolder = m_holder;
        const auto now = std::chrono::steady_clock::now();
        (previousHolder != None ? m_contexts[previousHolder - 1]->heldNs : m_idleNs) +=
            uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now - m_since).count());
        m_since = now;
        Wake();
        if (yielding != None)
        {
            // A context that yields while no other can run polls for what a sleeping one will do (Spyro's Adventure
            // at 60 FPS online, starting its front end). On the console time passes while it polls; here the time
            // only moves when every context waits, so the sleeper never woke and the game froze. After SpinYields
            // such yields in a row, time moves to the next deadline; a lone yield now and then moves nothing.
            if (m_head != None)
                m_loneYields = 0;
            else if (++m_loneYields >= SpinYields)
            {
                m_loneYields = 0;
                AdvanceToNextDeadline();
            }
            Queue(yielding);
        }
        if (m_head == None)
            AdvanceToNextDeadline();
        m_holder = m_head;
        if (m_holder != None)
        {
            auto& context = *m_contexts[m_holder - 1];
            m_head = context.next;
            if (m_head == None)
                m_tail = None;
            context.state = Context::State::Running;
            context.reads = 0;
        }
        if (previousHolder != None || m_holder != None)
            m_handover = now;
        // Only the new holder is woken: waking every context at each handover made them all queue on the mutex.
        // With no holder (every context waits for a host completion), all of them poll again.
        if (m_holder != None)
            m_contexts[m_holder - 1]->turn.notify_one();
        else
            for (const auto& context : m_contexts)
                context->turn.notify_one();
    }

    void Scheduler::Await(std::unique_lock<std::mutex>& lock, Id id)
    {
        // Only an idle scheduler polls host completion. No running guest can race with these predicates.
        auto& context = *m_contexts[id - 1];
        while (m_holder != id)
        {
            if (m_holder == None)
                Dispatch();
            if (m_holder == id)
                break;
            // A held baton comes with a notification; without a holder, a host completion is polled for.
            if (m_holder == None)
                context.turn.wait_for(lock, std::chrono::milliseconds(1));
            else
                context.turn.wait(lock);
            if (m_holder != id && m_holder != None)
                m_idleWakes.fetch_add(1, std::memory_order_relaxed);
        }
    }

    void Scheduler::Enter(Id id)
    {
        if (!m_enabled)
            return;
        std::unique_lock lock(m_mutex);
        t_scheduler = this;
        t_context = id;
        Await(lock, id);
    }

    void Scheduler::Resume(Id id)
    {
        if (!m_enabled || id == None)
            return;
        std::lock_guard lock(m_mutex);
        if (m_contexts[id - 1]->state == Context::State::Suspended)
            Queue(id);
        if (m_holder == None)
            Dispatch();
    }

    void Scheduler::Yield()
    {
        if (!Active())
            return;
        std::unique_lock lock(m_mutex);
        auto& context = *m_contexts[t_context - 1];
        if (context.capture)
            context.capture();
        // Signals join ahead of the yielding signaller, behind contexts already runnable.
        context.state = Context::State::Blocked;
        context.deadline = UINT64_MAX;
        Dispatch(t_context);
        Await(lock, t_context);
    }

    void Scheduler::Block(std::function<bool()> ready, uint64_t deadline)
    {
        if (!Active())
            return;
        std::unique_lock lock(m_mutex);
        auto& context = *m_contexts[t_context - 1];
        if (context.capture)
            context.capture();
        context.state = Context::State::Blocked;
        context.ready = std::move(ready);
        context.deadline = deadline;
        Dispatch();
        Await(lock, t_context);
    }

    void Scheduler::Exit()
    {
        if (!Active())
            return;
        std::lock_guard lock(m_mutex);
        m_contexts[t_context - 1]->state = Context::State::Exited;
        Dispatch();
        t_context = None;
        t_scheduler = nullptr;
    }

    void Scheduler::Poll()
    {
        // The budget is reset only at a handover: a call that returns at once is part of the loop that polls.
        if (Active() && ++m_contexts[t_context - 1]->reads >= PollQuantum)
            Yield();
    }

    void Scheduler::Diagnose(const std::function<void()>& location, const std::function<void()>& capture)
    {
        if (!Active())
            return;
        std::lock_guard lock(m_mutex);
        auto& context = *m_contexts[t_context - 1];
        context.location = location;
        context.capture = capture;
        capture();
    }

    uint64_t Scheduler::Digest(uint64_t hash)
    {
        std::lock_guard lock(m_mutex);
        hash = Mix(Mix(Mix(hash, m_contexts.size()), m_holder), m_loneYields);
        for (const auto& context : m_contexts)
            hash = Mix(Mix(Mix(hash, uint64_t(context->state)), context->deadline), context->reads);
        for (Id id = m_head; id != None; id = m_contexts[id - 1]->next)
            hash = Mix(hash, id);
        return hash;
    }

    void Scheduler::RotateQueue()
    {
        std::lock_guard lock(m_mutex);
        if (m_head == None || m_head == m_tail)
            return;
        const Id first = m_head;
        m_head = m_contexts[first - 1]->next;
        Queue(first);
    }

    Scheduler& GuestScheduler()
    {
        static Scheduler scheduler(g_clock, Cooperative());
        return scheduler;
    }
}
