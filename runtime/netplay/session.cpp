#include "netplay/session.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <utility>

namespace netplay
{
    namespace
    {
        uint64_t Now()
        {
            return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                    .count());
        }
        void Append(std::vector<uint8_t>& bytes, uint64_t value, size_t size)
        {
            for (size_t i = 0; i < size; ++i)
                bytes.push_back(uint8_t(value >> (8 * i)));
        }
        uint64_t Take(std::span<const uint8_t> bytes, size_t& at, size_t size)
        {
            uint64_t value = 0;
            for (size_t i = 0; i < size; ++i)
                value |= uint64_t(bytes[at++]) << (8 * i);
            return value;
        }
    }
    struct Session::Repair
    {
        uint64_t frame = 0, start = 0, total = 0;
        uint64_t hold = 0; // the frame both games hold at: the checkpoint's, or the late check's after it
        std::vector<size_t> changed; // the blocks put back, for the log
        std::vector<Block> blocks;
        std::vector<uint8_t> outgoing, incoming, received;
        uint64_t sinceRequest = UINT64_MAX;
        // Chunks this side may still send in answer: a window more each loop, at most the four windows one round of
        // requests asks for (a round is at least five loops apart), so that a peer asking again and again cannot flood.
        uint32_t answers = 4 * 64;
        bool prepared = false, verified = false, done = false;
    };
    Session::Session(SessionConfig config, std::unique_ptr<Transport> transport)
        : m_config(std::move(config)),
          m_transport(std::move(transport)),
          m_password(PasswordKey(m_config.password)),
          m_history(std::make_unique<EventHistory>())
    {
        if (!m_config.now)
            m_config.now = Now;
        m_lastReceive = m_config.now();
        m_started = m_pingStart = m_lastReceive;
        m_thread = std::jthread([this](const std::stop_token& stop) { Run(stop); });
    }
    Session::~Session()
    {
        Stop();
        m_thread.request_stop();
        m_changed.notify_all();
        m_thread.join();
    }
    uint32_t Session::Delay() const
    {
        std::lock_guard lock(m_mutex);
        return m_localDelay ? m_localDelay : m_delay;
    }
    SessionFailure Session::Failure() const
    {
        std::lock_guard lock(m_mutex);
        return m_failure;
    }
    uint64_t Session::Dropped() const
    {
        std::lock_guard lock(m_mutex);
        return m_dropped;
    }
    Session::Second& Session::Counters()
    {
        const auto second = m_config.now() / 1000;
        auto& bucket = m_seconds[second % m_seconds.size()];
        if (bucket.stamp != second)
        {
            bucket = {};
            bucket.stamp = second;
            bucket.lostBefore = m_lost;
        }
        return bucket;
    }
    SlowPc JudgePace(const std::array<uint64_t, 3>& frames, uint64_t waitMs, uint32_t fps, bool cleanLink)
    {
        uint64_t total = 0;
        for (const uint64_t count : frames)
        {
            if (count == 0)
                return SlowPc::None;
            total += count;
        }
        if (total * 10 >= uint64_t(fps) * 3 * 8)
            return SlowPc::None;
        if (waitMs * 5 < 3000)
            return SlowPc::ThisPc;
        return cleanLink && waitMs * 2 > 3000 ? SlowPc::OtherPc : SlowPc::None;
    }
    bool SteadyPace::Next(SlowPc local, SlowPc peer)
    {
        const SlowPc check = local == SlowPc::ThisPc && peer != SlowPc::ThisPc   ? SlowPc::ThisPc
                             : peer == SlowPc::ThisPc && local != SlowPc::ThisPc ? SlowPc::OtherPc
                                                                                 : SlowPc::None;
        repeats = check == pending ? repeats + 1 : 1;
        pending = check;
        if (repeats < 3 || check == shown)
            return false;
        shown = check;
        return true;
    }
    // Once a second, on the session's own thread: the verdict on the last three whole seconds, logged when it changes.
    void Session::CheckPace()
    {
        const uint64_t second = m_config.now() / 1000;
        if (second == m_paceSecond || second < 3 || !m_established)
            return;
        m_paceSecond = second;
        std::array<uint64_t, 3> frames{};
        uint64_t waitMs = 0, lostBefore = m_lost;
        for (uint64_t back = 1; back <= 3; ++back)
        {
            const auto& bucket = m_seconds[(second - back) % m_seconds.size()];
            if (bucket.stamp != second - back)
                continue;
            frames[back - 1] = bucket.loading ? 0 : bucket.frames;
            waitMs += bucket.waitMs;
            lostBefore = bucket.lostBefore;
        }
        const bool clean =
            m_rtt < SlowRoundTripMs && m_lost <= lostBefore && !m_connectionLost && !m_menuOpen && !m_peerMenuOpen;
        m_localPace = m_failure.reason == EndReason::None
                          ? JudgePace(frames, waitMs, std::max<uint32_t>(m_config.hello.fps, 1), clean)
                          : SlowPc::None;
        const bool changed = m_pace.Next(m_localPace, m_peerPace);
        m_totals.slowHere += m_pace.shown == SlowPc::ThisPc;
        m_totals.slowThere += m_pace.shown == SlowPc::OtherPc;
        if (!changed)
            return;
        const SlowPc verdict = m_pace.shown;
        static constexpr const char* Verdicts[] = { "no PC named", "this PC is slowing the game down",
            "the other player's PC is slowing the game down" };
        fprintf(stderr, "[netplay] %llu FPS of %u, waited %llu %% of the time: %s (frame %llu)\n",
            static_cast<unsigned long long>((frames[0] + frames[1] + frames[2]) / 3), m_config.hello.fps,
            static_cast<unsigned long long>(std::min<uint64_t>(waitMs / 30, 100)), Verdicts[size_t(verdict)],
            static_cast<unsigned long long>(m_next));
    }
    // Every 30 s of a session, one line of how the link went, in words and counts (players share their logs): a
    // report of a slow online game then shows whether the network, the loss or the other PC held it.
    void Session::ReportLink()
    {
        const auto second = m_config.now() / 1000;
        uint64_t sent = 0, received = 0, sentBytes = 0, receivedBytes = 0, waitMs = 0, frames = 0;
        uint64_t minPing = UINT64_MAX, maxPing = 0;
        for (const auto& bucket : m_seconds)
            if (bucket.stamp <= second && second - bucket.stamp < 30)
            {
                sent += bucket.sent;
                received += bucket.received;
                sentBytes += bucket.sentBytes;
                receivedBytes += bucket.receivedBytes;
                waitMs += bucket.waitMs;
                frames += bucket.frames;
                minPing = std::min(minPing, bucket.minPing);
                maxPing = std::max(maxPing, bucket.maxPing);
            }
        const uint64_t lost = m_lost - std::min(m_lost, m_reportedLost);
        m_reportedLost = m_lost;
        fprintf(stderr,
            "[netplay] link: round trip %llu ms (%llu to %llu), input delay %u, sent %llu packets and %llu KB, "
            "received "
            "%llu and %llu KB, lost %llu, waited %llu ms in %llu frames (30 s, to frame %llu)\n",
            static_cast<unsigned long long>(m_rtt == UINT64_MAX ? 0 : m_rtt),
            static_cast<unsigned long long>(minPing == UINT64_MAX ? 0 : minPing),
            static_cast<unsigned long long>(maxPing), m_localDelay ? m_localDelay : m_delay,
            static_cast<unsigned long long>(sent), static_cast<unsigned long long>(sentBytes / 1024),
            static_cast<unsigned long long>(received), static_cast<unsigned long long>(receivedBytes / 1024),
            static_cast<unsigned long long>(lost), static_cast<unsigned long long>(waitMs),
            static_cast<unsigned long long>(frames), static_cast<unsigned long long>(m_next));
        ReportTotals();
    }
    // The whole session until now, each 30 s and at its end: a report's summary shows the last one (host/log_text.cpp),
    // so a game that was killed has it too.
    void Session::ReportTotals()
    {
        const auto count = [](uint64_t value) { return static_cast<unsigned long long>(value); };
        const uint64_t now = m_config.now(), played = std::max<uint64_t>(now - m_totals.since, 1);
        const uint64_t cut = std::max(m_totals.longestCut, m_connectionLost ? now - m_lostSince : 0);
        const uint64_t cuts = m_reconnects + m_connectionLost;
        uint64_t pings = 0, seen = 0, typical = 0, worst = 0;
        for (const uint32_t times : m_totals.roundTrips)
            pings += times;
        for (size_t ms = 0; ms < m_totals.roundTrips.size(); ++ms)
            if (const uint32_t times = m_totals.roundTrips[ms])
            {
                if (seen * 2 < pings)
                    typical = ms;
                seen += times;
                worst = ms;
            }
        char slow[96] = "", lost[96] = "", repairs[48] = "";
        if (m_totals.slowHere || m_totals.slowThere)
            snprintf(slow, sizeof slow, "; slowed down by this PC for %llu s, by the other PC for %llu s",
                count(m_totals.slowHere), count(m_totals.slowThere));
        if (cuts)
            snprintf(lost, sizeof lost, "; connection cut %llu time%s, %llu.%llu s at the longest", count(cuts),
                cuts == 1 ? "" : "s", count(cut / 1000), count(cut / 100 % 10));
        if (m_resyncs)
            snprintf(repairs, sizeof repairs, "; %llu desync%s repaired", count(m_resyncs), m_resyncs == 1 ? "" : "s");
        fprintf(stderr,
            "[netplay] totals: %llu min %llu s, %llu frames; round trip %llu ms, %llu%s at worst; input delay %u "
            "frames "
            "(%u to %u, %llu changes); waited %llu %% of the time for the other player; %llu packets lost%s%s%s\n",
            count(played / 60000), count(played / 1000 % 60), count(m_next), count(typical), count(worst),
            worst + 1 == m_totals.roundTrips.size() ? " or more" : "", m_localDelay, m_totals.lowDelay,
            m_totals.highDelay, count(m_delayChanges), count(std::min<uint64_t>(m_totals.waitMs * 100 / played, 100)),
            count(m_lost), slow, lost, repairs);
    }
    void Session::CountInputWait(uint64_t waited)
    {
        auto& counters = Counters();
        ++counters.frames;
        counters.loading = counters.loading || (m_config.loading && m_config.loading());
        counters.waitMs += waited;
        m_totals.waitMs += waited;
        counters.waited += waited > 0;
    }
    SessionStats Session::Stats() const
    {
        std::lock_guard lock(m_mutex);
        SessionStats stats;
        stats.roundTripMs = m_rtt == UINT64_MAX ? 0 : m_rtt;
        stats.goodHash = m_goodHash;
        stats.goodChecks = m_goodChecks;
        stats.delay = m_localDelay ? m_localDelay : m_delay;
        stats.delayChanges = m_delayChanges;
        stats.frameAdvantage = m_advantage;
        stats.balanceSlows = m_balanceSlows;
        stats.peerMenuOpen = m_peerMenuOpen;
        stats.waitingForHost = !m_config.hello.host && !m_hostPressed;
        stats.lost = m_lost;
        stats.rejected = m_rejected;
        const auto now = m_config.now();
        stats.resyncs = m_resyncs;
        stats.backInSync = m_resyncs && now - m_lastResync < 2000 && m_failure.reason == EndReason::None;
        stats.repairing = m_repair && !m_repair->done && m_failure.reason == EndReason::None;
        stats.waiting = m_waiting && m_failure.reason == EndReason::None;
        stats.connectionLost = m_connectionLost && m_failure.reason == EndReason::None;
        stats.askContinue = m_askContinue && m_failure.reason == EndReason::None;
        stats.lostMs = m_connectionLost ? now - m_lostSince : 0;
        stats.reconnects = m_reconnects;
        stats.waitedMs = stats.waiting ? now - m_waitSince : 0;
        stats.answerMs = m_config.timeoutMs;
        stats.slowPc = m_pace.shown;
        const auto second = now / 1000;
        uint64_t frames = 0, wait = 0, minPing = UINT64_MAX;
        for (const auto& bucket : m_seconds)
            if (bucket.stamp <= second && second - bucket.stamp < 60)
            {
                frames += bucket.frames;
                wait += bucket.waitMs;
                stats.waitedFrames += bucket.waited;
                minPing = std::min(minPing, bucket.minPing);
                stats.maxPingMs = std::max(stats.maxPingMs, bucket.maxPing);
                if (second - bucket.stamp <= 1)
                {
                    stats.sentPerSecond += double(bucket.sent);
                    stats.receivedPerSecond += double(bucket.received);
                    stats.sentKB += double(bucket.sentBytes) / 1024.0;
                    stats.receivedKB += double(bucket.receivedBytes) / 1024.0;
                }
            }
        const double rateSeconds =
            std::max(0.001, double(now - std::max(m_started, second ? (second - 1) * 1000 : 0)) / 1000);
        stats.sentPerSecond /= rateSeconds;
        stats.receivedPerSecond /= rateSeconds;
        stats.sentKB /= rateSeconds;
        stats.receivedKB /= rateSeconds;
        stats.waitMs = frames ? double(wait) / double(frames) : 0;
        stats.minPingMs = minPing == UINT64_MAX ? 0 : minPing;
        const auto begin = m_pingSamplesCount > m_pingSamples.size() ? m_pingSamplesCount - m_pingSamples.size() : 0;
        for (size_t i = begin; i < m_pingSamplesCount; ++i)
        {
            const auto& ping = m_pingSamples[i % m_pingSamples.size()];
            if (now >= ping.time && now - ping.time < 60000)
                stats.pingMs[stats.pingCount++] = float(ping.ms);
        }
        return stats;
    }
    void Session::ContinueAlone()
    {
        std::lock_guard lock(m_mutex);
        if (m_failure.reason != EndReason::None)
            return;
        fprintf(stderr, "[netplay] the player chose to continue alone\n");
        End(EndReason::Timeout);
    }

    void Session::KeepWaiting()
    {
        std::lock_guard lock(m_mutex);
        if (!m_askContinue)
            return;
        m_askContinue = false;
        m_lostSince = m_config.now();
        fprintf(stderr, "[netplay] the player waits %llu s more for the other player\n",
            static_cast<unsigned long long>(m_config.timeoutMs / 1000));
    }

    // Under the lock, from the session thread: a silent peer is a lost connection, not the end of the session.
    void Session::CheckSilence()
    {
        if (m_failure.reason != EndReason::None)
            return;
        const uint64_t now = m_config.now(), silent = now - m_lastReceive;
        if (!m_ready || !m_config.askBeforeEnding)
        {
            if (silent >= m_config.timeoutMs)
                End(EndReason::Timeout);
            return;
        }
        if (!m_connectionLost && silent >= m_config.lostMs)
        {
            m_connectionLost = true;
            m_lostSince = m_lastReceive;
            fprintf(stderr,
                "[netplay] connection lost: nothing received for %llu ms; trying to reconnect (frame %llu)\n",
                static_cast<unsigned long long>(silent), static_cast<unsigned long long>(m_next));
            m_changed.notify_all();
        }
        if (m_connectionLost && !m_askContinue && now - m_lostSince >= m_config.timeoutMs)
        {
            m_askContinue = true;
            fprintf(stderr, "[netplay] still no answer after %llu s: asking the player\n",
                static_cast<unsigned long long>((now - m_lostSince) / 1000));
            m_changed.notify_all();
        }
    }

    void Session::SetMenuOpen(bool open)
    {
        std::lock_guard lock(m_mutex);
        if (m_menuOpen != open)
        {
            m_menuOpen = open;
            m_changed.notify_all();
        }
    }
    bool Session::ContinuingSolo() const
    {
        std::lock_guard lock(m_mutex);
        return ContinueSolo(m_established, m_failure.reason, m_stopping);
    }
    bool Session::Solo(uint64_t frame, const Pad& local, InputFrame& pads, FrameEvents* events)
    {
        if (!ContinueSolo(m_established, m_failure.reason, m_stopping))
            return false;
        pads = {};
        pads[m_config.hello.host ? 0 : 1] = local;
        if (events)
            for (auto& player : events->players)
                player.count = 0;
        m_history->pending.count = 0;
        m_next = frame + 1;
        return true;
    }
    void Session::End(EndReason reason, uint64_t frame, uint64_t local, uint64_t remote)
    {
        if (m_failure.reason == EndReason::None)
        {
            m_failure = { reason, frame, local, remote, false, m_established, m_next, m_config.now() - m_lastReceive };
            if (m_established)
                ReportTotals();
            m_changed.notify_all();
        }
    }
    void Session::Stop()
    {
        std::unique_lock lock(m_mutex);
        m_stopping = true;
        End(EndReason::Quit);
        m_changed.wait(lock, [&] { return m_endSends >= 16; });
    }
    bool Session::Wait(std::unique_lock<std::mutex>& lock, const std::function<bool()>& ready, uint64_t* waited)
    {
        const uint64_t start = m_config.now();
        bool warned = false;
        for (;;)
        {
            if (m_failure.reason != EndReason::None && m_endSends >= 16)
            {
                m_waiting = false;
                return false;
            }
            if (m_failure.reason == EndReason::None && ready())
            {
                m_waiting = false;
                return true;
            }
            const uint64_t elapsed = m_config.now() - start;
            // A peer that answers but does not advance (a long load on a slower PC) is waited for when the player
            // decides; a repair keeps its own limit.
            const bool repairing = m_repair && !m_repair->done;
            if (m_failure.reason == EndReason::None && elapsed >= m_config.timeoutMs &&
                (repairing || !m_config.askBeforeEnding))
                End(repairing ? EndReason::Desync : EndReason::Timeout, m_hashFrame, m_hash, m_peerHash);
            if (!warned && m_failure.reason == EndReason::None && elapsed >= m_config.waitingMs)
            {
                fprintf(stderr, "[netplay] waiting for the other player (frame %llu)\n",
                    static_cast<unsigned long long>(m_next));
                warned = true;
                m_waiting = true;
                m_waitSince = start;
            }
            const auto before = m_config.now();
            m_changed.wait_for(lock, std::chrono::milliseconds(2));
            if (waited)
                *waited += m_config.now() - before;
        }
    }
    bool Session::WaitReady()
    {
        std::unique_lock lock(m_mutex);
        if (!Wait(lock, [&] { return m_ready && (!m_config.hello.host || m_peerReady); }))
            return false;
        if (!m_established)
        {
            m_totals.since = m_config.now();
            m_totals.lowDelay = m_totals.highDelay = m_localDelay;
            fprintf(stderr, "[netplay] connected after %.1f s: round trip %llu ms, input delay %u frames\n",
                double(m_totals.since - m_started) / 1000.0,
                static_cast<unsigned long long>(m_rtt == UINT64_MAX ? 0 : m_rtt), m_localDelay);
        }
        m_established = true;
        return true;
    }
    // Every 30 frames: up by one at once when the round trip or the waits ask for it, down by one after five calm
    // checks, more after drops the waits undid. The worst of the last three round trips covers the jitter.
    void Session::AdaptDelay(uint64_t frame)
    {
        if (!m_config.adaptiveDelay || frame % 30 || frame == 0)
            return;
        uint64_t worst = 0;
        for (size_t i = 0; i < std::min<size_t>(3, m_pingSamplesCount); ++i)
            worst = std::max(worst, m_pingSamples[(m_pingSamplesCount - 1 - i) % m_pingSamples.size()].ms);
        const uint32_t fps = std::max<uint32_t>(m_config.hello.fps, 1);
        const uint32_t network = ChooseDelay(worst, fps);
        uint32_t wanted = network;
        // Waits beyond the round trip's share are jitter: one frame more absorbs them. A slower PC waits all the time;
        // a longer delay would not help it (the pace does), so the waits never add more than that frame.
        const uint64_t frameMs = 1000 / fps;
        if (m_recentWaitMs > 3 * frameMs)
            wanted = std::min(std::max(wanted, m_localDelay + 1), network + 1);
        const uint32_t before = m_localDelay;
        if (wanted > m_localDelay && m_localDelay < MaxInputDelay)
        {
            ++m_localDelay;
            m_calmChecks = 0;
            // A drop undone sooner than the calm it took: the lower delay brings the waits back, so the higher one is
            // kept twice as long before the next try, 40 checks at most.
            if (m_checksSinceDrop && m_checksSinceDrop <= m_calmNeeded)
                m_calmNeeded = std::min<uint32_t>(m_calmNeeded * 2, 40);
            m_checksSinceDrop = 0;
        }
        else if (wanted < m_localDelay && m_localDelay > 1)
        {
            if (++m_calmChecks >= m_calmNeeded)
            {
                --m_localDelay;
                m_calmChecks = 0;
                m_checksSinceDrop = 1;
            }
        }
        else
            m_calmChecks = 0;
        // A lower delay that holds for 40 checks: the waits are gone, the next drop needs five calm checks again.
        if (m_checksSinceDrop && m_localDelay == before)
        {
            m_checksSinceDrop++;
            if (m_checksSinceDrop > 40)
            {
                m_calmNeeded = 5;
                m_checksSinceDrop = 0;
            }
        }
        if (m_localDelay != before)
        {
            ++m_delayChanges;
            m_totals.lowDelay = std::min(m_totals.lowDelay, m_localDelay);
            m_totals.highDelay = std::max(m_totals.highDelay, m_localDelay);
            fprintf(stderr,
                "[netplay] input delay %u -> %u frames (round trip %llu ms, waited %llu ms in 30 frames, frame %llu)\n",
                before, m_localDelay, static_cast<unsigned long long>(worst),
                static_cast<unsigned long long>(m_recentWaitMs), static_cast<unsigned long long>(frame));
        }
        m_recentWaitMs = 0;
    }

    void Session::BalanceAdvantage(std::unique_lock<std::mutex>& lock, uint64_t frame)
    {
        if (!m_config.balanceAdvantage || m_peerFrame == 0)
            return;
        const double frameMs = 1000.0 / std::max<uint32_t>(m_config.hello.fps, 1);
        const double transit = m_rtt == UINT64_MAX ? 0 : double(m_rtt) / 2 / frameMs;
        // Sampled every frame, judged on the average of 30: one late packet (jitter) does not slow a side that is not
        // ahead, which would only make both sides slower.
        m_advantageSum += double(frame) - (double(m_peerFrame) + transit);
        if (++m_advantageCount < 30)
            return;
        m_advantage = m_advantageSum / double(m_advantageCount);
        m_advantageSum = 0;
        m_advantageCount = 0;
        if (m_advantage <= 1.5)
            return;
        // Half the advantage, two frames at most: the other side closes the rest in its own frames.
        const auto until = std::chrono::steady_clock::now() +
                           std::chrono::microseconds(int64_t(std::min(m_advantage / 2, 2.0) * frameMs * 1000));
        ++m_balanceSlows;
        while (m_failure.reason == EndReason::None && std::chrono::steady_clock::now() < until)
            m_changed.wait_until(lock, until);
    }

    void Session::SetDelay(uint32_t delay)
    {
        if (m_delay)
            return;
        m_delay = delay;
        m_localDelay = delay;
        m_ack = m_remoteAck = delay - 1;
        m_ready = true;
        m_changed.notify_all();
    }
    uint64_t Session::RoundTripMs() const
    {
        std::lock_guard lock(m_mutex);
        return m_rtt == UINT64_MAX ? 0 : m_rtt;
    }
    bool Session::QueueEvents(std::span<const PortalEvent> events)
    {
        std::lock_guard lock(m_mutex);
        if (m_failure.reason != EndReason::None || events.empty() || !events.back().last ||
            events.size() > MaxFrameEvents - m_history->pending.count)
            return false;
        for (const auto& event : events)
            if (event.slot >= 16 || !SeatAllowed(m_config.hello.host, m_config.slotPlayers[event.slot]))
                return false;
        for (const auto& event : events)
            m_history->pending.events[m_history->pending.count++] = event;
        return true;
    }
    bool Session::Exchange(uint64_t frame, const Pad& local, InputFrame& pads, FrameEvents* events)
    {
        std::unique_lock lock(m_mutex);
        if (!m_ready || frame != m_next || frame > UINT64_MAX - 64)
        {
            End(EndReason::Invalid);
            return false;
        }
        if (m_failure.reason != EndReason::None)
            return Solo(frame, local, pads, events);
        uint64_t inputWait = 0;
        BalanceAdvantage(lock, frame);
        if (m_failure.reason != EndReason::None)
            return Solo(frame, local, pads, events);
        AdaptDelay(frame);
        const uint64_t target = frame + m_localDelay;
        if (!Wait(
                lock,
                [&] {
                    return target <= m_ack + MaxFramesInFlight &&
                           m_eventSequence - m_eventAck <= m_history->local.size() - m_history->pending.count;
                },
                &inputWait))
        {
            CountInputWait(inputWait);
            return Solo(frame, local, pads, events);
        }
        // A lower delay lands this frame's input on a frame already sent: it is dropped and its events wait for the
        // next one. A higher delay leaves frames without input: they repeat the last one sent, as the other game sees.
        if (m_latest == UINT64_MAX || target > m_latest)
        {
            if (m_latest != UINT64_MAX)
                for (uint64_t gap = m_latest + 1; gap < target; ++gap)
                {
                    const auto& last = m_local[m_latest % m_local.size()];
                    m_local[gap % m_local.size()] = { gap, last.pad, last.events };
                }
            for (size_t i = 0; i < m_history->pending.count; ++i)
            {
                auto event = m_history->pending.events[i];
                event.sequence = ++m_eventSequence;
                event.frame = target;
                m_history->local[event.sequence % m_history->local.size()] = event;
            }
            m_history->pending.count = 0;
            m_local[target % m_local.size()] = { target, local, m_eventSequence };
            m_latest = target;
            m_changed.notify_all();
        }
        if (!Wait(
                lock,
                [&] {
                    const auto& remote = m_remote[frame % m_remote.size()];
                    return frame < m_delay || (remote.frame == frame && remote.events <= m_receivedEvent);
                },
                &inputWait))
        {
            CountInputWait(inputWait);
            return Solo(frame, local, pads, events);
        }
        CountInputWait(inputWait);
        m_recentWaitMs += inputWait;
        pads = {};
        if (!events && m_config.applyEvents)
            events = &m_history->application;
        if (events)
            for (auto& player : events->players)
                player.count = 0;
        if (frame >= m_delay)
        {
            const size_t seat = m_config.hello.host ? 0 : 1;
            pads[seat] = m_local[frame % m_local.size()].pad;
            pads[1 - seat] = m_remote[frame % m_remote.size()].pad;
            // The games give Player 1 to the first pad pressed at the title: the joiner's wait for the host's first press.
            // shortcut: a host press during the startup logos opens it early; gate on the title if players hit that.
            m_hostPressed |= pads[0].state.buttons != 0;
            if (!m_hostPressed)
                pads[1].state = {};
            const uint64_t remoteEnd = m_remote[frame % m_remote.size()].events;
            if (remoteEnd < m_appliedEvent || remoteEnd - m_appliedEvent > MaxFrameEvents)
            {
                End(EndReason::Invalid);
                return false;
            }
            for (uint64_t sequence = m_appliedEvent + 1; sequence <= remoteEnd; ++sequence)
            {
                const auto& event = m_history->remote[sequence % m_history->remote.size()];
                if (event.sequence != sequence || event.frame != frame || (sequence == remoteEnd && !event.last))
                {
                    End(EndReason::Invalid);
                    return false;
                }
                if (events)
                    events->players[1 - seat].events[events->players[1 - seat].count++] = event;
            }
            m_appliedEvent = remoteEnd;
            if (events)
            {
                const uint64_t localEnd = m_local[frame % m_local.size()].events;
                const uint64_t localBegin = frame == m_delay ? 0 : m_local[(frame - 1) % m_local.size()].events;
                for (uint64_t sequence = localBegin + 1; sequence <= localEnd; ++sequence)
                    events->players[seat].events[events->players[seat].count++] =
                        m_history->local[sequence % m_history->local.size()];
            }
        }
        if (m_config.applyEvents && events && (events->players[0].count || events->players[1].count))
        {
            if (events != &m_history->application)
                m_history->application = *events;
            m_applyDone = false;
            m_applyRequested = true;
            m_changed.notify_all();
            if (!Wait(lock, [&] { return m_applyDone; }))
                return Solo(frame, local, pads, events);
        }
        ++m_next;
        return true;
    }
    bool Session::PostHash(uint64_t frame, uint64_t hash, uint64_t digest)
    {
        std::unique_lock lock(m_mutex);
        if (!frame || frame % 30 || frame != m_next || frame <= m_hashFrame)
        {
            End(EndReason::Invalid);
            return false;
        }
        m_hashFrame = frame;
        m_hash = hash;
        m_digest = digest;
        if (m_peerEnd.reason == EndReason::Desync && m_peerEnd.frame == frame)
            End(EndReason::Desync, frame, hash, m_peerEnd.remoteHash);
        m_changed.notify_all();
        return m_failure.reason == EndReason::None;
    }
    bool Session::CheckPostedHash(uint64_t frame, bool& repaired)
    {
        std::unique_lock lock(m_mutex);
        repaired = false;
        if (!frame || frame != m_hashFrame || frame > m_next)
        {
            End(EndReason::Invalid);
            return false;
        }
        // The other player is at most its input delay ahead (MaxInputDelay), so it cannot post the next checkpoint first.
        if (!Wait(lock, [&] { return m_peerHashFrame >= frame; }))
            return false;
        if (m_peerHashFrame != frame)
        {
            End(EndReason::Invalid);
            return false;
        }
        if (m_peerDigest != m_digest || (m_peerHash != m_hash && m_justRepaired))
        {
            fprintf(stderr, "[netplay] %s at frame %llu: no repair\n",
                m_peerDigest != m_digest ? "host-side state differs" : "memory differs again after a repair",
                static_cast<unsigned long long>(frame));
            End(EndReason::Desync, frame, m_hash, m_peerHash);
            return false;
        }
        if (m_peerHash != m_hash)
        {
            StartRepair();
            if (!Wait(lock, [&] { return m_repair && m_repair->done; }))
                return false;
            repaired = true;
        }
        m_justRepaired = repaired;
        m_goodHash = frame;
        ++m_goodChecks;
        return true;
    }
    bool Session::CheckHash(uint64_t frame, uint64_t hash, uint64_t digest)
    {
        bool repaired = false;
        return PostHash(frame, hash, digest) && CheckPostedHash(frame, repaired);
    }
    void Session::StartRepair()
    {
        const uint64_t now = m_config.now();
        if (!m_config.blocks || (m_repairAttempts >= 2 && now - m_repairTimes[m_repairAttempts % 2] < 60000))
        {
            End(EndReason::Desync, m_hashFrame, m_hash, m_peerHash);
            return;
        }
        m_repairTimes[m_repairAttempts++ % 2] = now;
        m_repair = std::make_unique<Repair>();
        auto& repair = *m_repair;
        repair.frame = m_hashFrame;
        repair.hold = m_next;
        repair.start = now;
        const auto blocks = m_config.blocks->ListBlocks();
        // The barrier's own total: the checkpoint's hash may have been made over the window's frames (the probe spreads
        // it), while the repair compares the memory as it is now.
        repair.total = CombineBlocks(blocks);
        if (blocks.size() > (MaxBlockListBytes - 4) / 16)
        {
            End(EndReason::Desync, m_hashFrame, m_hash, m_peerHash);
            return;
        }
        repair.blocks.assign(blocks.begin(), blocks.end());
        if (!m_config.hello.host)
        {
            Append(repair.outgoing, blocks.size(), 4);
            for (const auto& block : blocks)
            {
                Append(repair.outgoing, block.address, 4);
                Append(repair.outgoing, uint32_t(block.heap), 4);
                Append(repair.outgoing, block.hash, 8);
            }
        }
    }
    void Session::CompleteRepair()
    {
        if (m_repair->done)
            return;
        m_repair->done = true;
        ++m_resyncs;
        // Where the games differed (guest addresses, the same on both computers): what to look for in a player's log.
        std::string where;
        for (size_t i = 0; i < m_repair->changed.size() && i < 8; ++i)
        {
            char text[16];
            snprintf(text, sizeof text, " %08llx",
                static_cast<unsigned long long>(m_repair->blocks[m_repair->changed[i]].address));
            where += text;
        }
        fprintf(stderr, "[netplay] state repaired at frame %llu (%zu bytes sent): %zu blocks, at%s%s\n",
            static_cast<unsigned long long>(m_repair->frame),
            m_config.hello.host ? m_repair->outgoing.size() : m_repair->incoming.size(), m_repair->changed.size(),
            where.c_str(), m_repair->changed.size() > 8 ? " ..." : "");
        m_lastResync = m_config.now();
        m_changed.notify_all();
    }
    void Session::PrepareRepair()
    {
        auto& repair = *m_repair;
        size_t at = 0;
        const auto fail = [&] { End(EndReason::Desync, repair.frame, m_hash, m_peerHash); };
        if (m_config.hello.host)
        {
            if (repair.incoming.size() != 4 + repair.blocks.size() * 16 ||
                Take(repair.incoming, at, 4) != repair.blocks.size())
                return fail();
            std::vector<size_t> different;
            for (size_t i = 0; i < repair.blocks.size(); ++i)
            {
                const auto address = Take(repair.incoming, at, 4), heap = Take(repair.incoming, at, 4);
                const auto hash = Take(repair.incoming, at, 8);
                if (address != repair.blocks[i].address || heap != uint32_t(repair.blocks[i].heap))
                    return fail();
                if (hash != repair.blocks[i].hash)
                    different.push_back(i);
                if (different.size() > MaxRepairBlocks)
                    return fail();
            }
            repair.changed = different;
            Append(repair.outgoing, different.size(), 4);
            std::vector<uint8_t> bytes;
            for (const auto index : different)
            {
                bytes.clear();
                if (!m_config.blocks->ReadBlock(index, bytes) || bytes.empty() || bytes.size() > 65536)
                    return fail();
                Append(repair.outgoing, index, 4);
                Append(repair.outgoing, bytes.size(), 4);
                repair.outgoing.insert(repair.outgoing.end(), bytes.begin(), bytes.end());
            }
        }
        else
        {
            if (repair.incoming.size() < 4)
                return fail();
            const auto count = Take(repair.incoming, at, 4);
            if (count > MaxRepairBlocks)
                return fail();
            // Validate the whole transfer before the first write; peer bytes never choose a guest address.
            size_t previous = 0;
            for (uint64_t i = 0; i < count; ++i)
            {
                if (repair.incoming.size() - at < 8)
                    return fail();
                const auto index = Take(repair.incoming, at, 4), size = Take(repair.incoming, at, 4);
                // A size that is not this computer's would fail its write after earlier blocks were written.
                if (index >= repair.blocks.size() || (i && index <= previous) || !size || size > 65536 ||
                    size > repair.incoming.size() - at || size != m_config.blocks->BlockBytes(size_t(index)))
                    return fail();
                previous = size_t(index);
                at += size_t(size);
            }
            if (at != repair.incoming.size())
                return fail();
            at = 4;
            for (uint64_t i = 0; i < count; ++i)
            {
                const auto index = Take(repair.incoming, at, 4), size = Take(repair.incoming, at, 4);
                if (!m_config.blocks->WriteBlock(size_t(index), std::span(repair.incoming).subspan(at, size_t(size))))
                    return fail();
                repair.changed.push_back(size_t(index));
                at += size_t(size);
            }
            repair.total = m_config.blocks->RepairedTotal();
        }
        repair.prepared = true;
    }
    void Session::ReceiveRepair(const Packet& packet)
    {
        if (!m_repair || packet.hashFrame != m_repair->frame || m_failure.reason != EndReason::None)
            return;
        auto& repair = *m_repair;
        if (!repair.done && m_config.now() - repair.start >= 5000)
        {
            End(EndReason::Desync, repair.frame, m_hash, m_peerHash);
            return;
        }
        if (packet.type == PacketType::BlockRequest)
        {
            const auto stream = m_config.hello.host ? RepairStream::Data : RepairStream::List;
            // Once the repair is over the other side has every chunk: a request then is stale or forged.
            if (packet.stream != stream || repair.outgoing.empty() || repair.done)
                return;
            for (uint32_t bit = 0; bit < 64; ++bit)
            {
                const uint64_t offset = uint64_t(packet.chunk.index + bit) * RepairChunkBytes;
                if (!(packet.value & (uint64_t(1) << bit)) || offset >= repair.outgoing.size())
                    continue;
                if (!repair.answers)
                    return;
                --repair.answers;
                Packet chunk;
                chunk.type = m_config.hello.host ? PacketType::BlockData : PacketType::BlockList;
                chunk.hashFrame = repair.frame;
                chunk.chunk.total = uint32_t(repair.outgoing.size());
                chunk.chunk.index = packet.chunk.index + bit;
                chunk.chunk.size = uint16_t(std::min(uint64_t(RepairChunkBytes), repair.outgoing.size() - offset));
                std::copy_n(repair.outgoing.begin() + ptrdiff_t(offset), chunk.chunk.size, chunk.chunk.bytes.begin());
                Send(chunk);
            }
        }
        else if (packet.type == (m_config.hello.host ? PacketType::BlockList : PacketType::BlockData))
        {
            if (repair.prepared)
                return;
            const auto& chunk = packet.chunk;
            if (repair.incoming.empty())
            {
                if (m_config.hello.host && chunk.total != 4 + repair.blocks.size() * 16)
                {
                    End(EndReason::Desync, repair.frame, m_hash, m_peerHash);
                    return;
                }
                repair.incoming.resize(chunk.total);
                repair.received.resize((chunk.total + RepairChunkBytes - 1) / RepairChunkBytes);
            }
            if (repair.incoming.size() != chunk.total)
            {
                End(EndReason::Desync, repair.frame, m_hash, m_peerHash);
                return;
            }
            if (!repair.received[chunk.index])
            {
                std::copy_n(chunk.bytes.begin(), chunk.size,
                    repair.incoming.begin() + ptrdiff_t(chunk.index) * ptrdiff_t(RepairChunkBytes));
                repair.received[chunk.index] = 1;
                if (std::all_of(
                        repair.received.begin(), repair.received.end(), [](uint8_t value) { return value != 0; }))
                    PrepareRepair();
            }
        }
        else if (packet.type == PacketType::RepairResult && repair.prepared)
        {
            if (m_config.hello.host && packet.phase == RepairPhase::Verify)
            {
                if (packet.hash != repair.total)
                    End(EndReason::Desync, repair.frame, repair.total, packet.hash);
                else
                    repair.verified = true;
            }
            else if (!m_config.hello.host && packet.phase == RepairPhase::Commit && packet.hash == repair.total)
            {
                repair.verified = true;
                CompleteRepair();
            }
            else if (m_config.hello.host && packet.phase == RepairPhase::Ack && repair.verified &&
                     packet.hash == repair.total)
                CompleteRepair();
        }
    }
    void Session::SendRepair()
    {
        if (!m_repair || m_failure.reason != EndReason::None)
            return;
        auto& repair = *m_repair;
        repair.answers = std::min<uint32_t>(repair.answers + 64, 4 * 64);
        // The host past the held frame proves it received the commit acknowledgement and released its barrier. (Its
        // inputs are no proof: those it sent before holding reach the held frame plus its delay, which may be longer
        // than the session's first one.)
        if (repair.done && (m_config.hello.host || m_peerFrame > repair.hold))
            return;
        if (!repair.done && m_config.now() - repair.start >= 5000)
        {
            End(EndReason::Desync, repair.frame, m_hash, m_peerHash);
            return;
        }
        Packet packet;
        packet.hashFrame = repair.frame;
        if (!repair.prepared)
        {
            // Asked again only once the chunks asked for had a round trip to come: asking every loop (2 ms) would
            // have the sender repeat each chunk dozens of times over a slow link. Counted in loops, not in the
            // session's clock, which a test may hold still.
            const uint64_t loops = std::clamp<uint64_t>(m_rtt == UINT64_MAX ? 25 : (m_rtt + 10) / 2, 5, 125);
            if (repair.sinceRequest != UINT64_MAX)
            {
                ++repair.sinceRequest;
                if (repair.sinceRequest < loops)
                    return;
            }
            repair.sinceRequest = 0;
            packet.type = PacketType::BlockRequest;
            packet.stream = m_config.hello.host ? RepairStream::List : RepairStream::Data;
            if (repair.received.empty())
            {
                packet.value = 1;
                Send(packet);
                return;
            }
            // Up to four windows of 64 chunks in flight per round trip.
            size_t from = 0;
            for (int window = 0; window < 4; ++window)
            {
                const auto missing = std::find(repair.received.begin() + ptrdiff_t(from), repair.received.end(), 0);
                if (missing == repair.received.end())
                    break;
                packet.chunk.index = uint32_t(missing - repair.received.begin());
                packet.value = 0;
                for (size_t i = 0; i < 64 && packet.chunk.index + i < repair.received.size(); ++i)
                    if (!repair.received[packet.chunk.index + i])
                        packet.value |= uint64_t(1) << i;
                Send(packet);
                from = size_t(packet.chunk.index) + 64;
                if (from >= repair.received.size())
                    break;
            }
        }
        else if (!m_config.hello.host || repair.verified)
        {
            packet.type = PacketType::RepairResult;
            packet.hash = repair.total;
            packet.phase =
                m_config.hello.host ? RepairPhase::Commit : (repair.verified ? RepairPhase::Ack : RepairPhase::Verify);
            Send(packet);
        }
    }
    void Session::Send(Packet packet, bool bootstrap)
    {
        Datagram bytes;
        packet.sequence = ++m_sequence;
        packet.ack = m_remoteAck;
        const Cipher cipher = bootstrap ? Cipher::None : m_config.hello.host ? Cipher::FromHost : Cipher::FromGuest;
        if (EncodePacket(packet, bootstrap ? HelloKey(m_password, packet.hello) : m_key, bytes, cipher))
        {
            if (!m_transport->Send(bytes.View()))
            {
                // A network that drops for a moment fails the send: once playing, CheckSilence holds and reconnects.
                if (!m_ready || !m_config.askBeforeEnding)
                    End(EndReason::Transport);
            }
            else
            {
                auto& counters = Counters();
                ++counters.sent;
                counters.sentBytes += bytes.size;
            }
        }
    }
    bool Session::AcceptSequence(uint64_t sequence)
    {
        if (!sequence)
        {
            ++m_dropped;
            return false;
        }
        if (sequence > m_receivedSequence)
        {
            const uint64_t delta = sequence - m_receivedSequence;
            m_receivedMask = (delta >= 64 ? 0 : m_receivedMask << delta) | 1;
            m_receivedSequence = sequence;
        }
        else
        {
            const uint64_t delta = m_receivedSequence - sequence;
            if (delta >= 64 || (m_receivedMask & (uint64_t(1) << delta)))
            {
                ++m_dropped;
                return false;
            }
            m_receivedMask |= uint64_t(1) << delta;
        }
        m_firstSequence = m_firstSequence ? std::min(m_firstSequence, sequence) : sequence;
        ++m_uniqueReceived;
        const auto span = m_receivedSequence - m_firstSequence + 1;
        const auto width = std::min(span, uint64_t(64));
        const auto mask = width == 64 ? UINT64_MAX : (uint64_t(1) << width) - 1;
        const auto pendingLoss = width - uint64_t(std::popcount(m_receivedMask & mask));
        m_lost = span - m_uniqueReceived - pendingLoss;
        return true;
    }
    void Session::Receive(const Packet& packet, bool bootstrap)
    {
        if (bootstrap)
        {
            if (packet.type != PacketType::Hello || (m_havePeer && packet.hello.nonce != m_peer.nonce) ||
                (packet.hello.echo != Nonce{} && packet.hello.echo != m_config.hello.nonce))
            {
                ++m_dropped;
                return;
            }
            if (!AcceptSequence(packet.sequence))
                return;
            m_transport->AcceptPeer();
            m_peer = packet.hello;
            const bool known = std::exchange(m_havePeer, true);
            m_key = m_config.hello.host ? SessionKey(m_password, m_config.hello.nonce, m_peer.nonce)
                                        : SessionKey(m_password, m_peer.nonce, m_config.hello.nonce);
            if (!known)
                fprintf(stderr, "[netplay] mark %s: the other game answered after %.1f s: %s\n",
                    (m_config.hello.host ? LogMark(m_config.hello.nonce, m_peer.nonce)
                                         : LogMark(m_peer.nonce, m_config.hello.nonce))
                        .c_str(),
                    double(m_config.now() - m_started) / 1000.0, DescribeHello(m_peer).c_str());
            const auto problem =
                m_config.hello.host == m_peer.host ? EndReason::Seats : CompareHello(m_config.hello, m_peer);
            if (problem != EndReason::None)
                End(problem);
            m_lastReceive = m_config.now();
            return;
        }
        if (!m_havePeer)
            return;
        if (!AcceptSequence(packet.sequence))
            return;
        // An authenticated, new packet from another address: the peer's address changed (a router that restarted).
        if (m_transport->AcceptPeer())
            fprintf(stderr, "[netplay] the other player's address changed; following it\n");
        m_lastReceive = m_config.now();
        if (m_connectionLost)
        {
            fprintf(stderr, "[netplay] reconnected after %.1f s (frame %llu)\n",
                double(m_lastReceive - m_lostSince) / 1000.0, static_cast<unsigned long long>(m_next));
            m_totals.longestCut = std::max(m_totals.longestCut, m_lastReceive - m_lostSince);
            m_connectionLost = m_askContinue = false;
            ++m_reconnects;
            m_changed.notify_all();
        }
        switch (packet.type)
        {
        case PacketType::BlockList:
        case PacketType::BlockData:
        case PacketType::BlockRequest:
        case PacketType::RepairResult: ReceiveRepair(packet); break;
        case PacketType::Hello:
        case PacketType::Refused: ++m_dropped; break;
        case PacketType::Ping:
        {
            Packet pong;
            pong.type = PacketType::Pong;
            pong.value = packet.value;
            Send(pong);
        }
        break;
        case PacketType::Pong:
            if ((m_config.hello.host || m_ready) && packet.value == m_ping)
            {
                m_rtt = m_ready ? m_config.now() - m_pingStart : std::min(m_rtt, m_config.now() - m_pingStart);
                auto& counters = Counters();
                counters.minPing = std::min(counters.minPing, m_rtt);
                counters.maxPing = std::max(counters.maxPing, m_rtt);
                ++m_totals.roundTrips[size_t(std::min<uint64_t>(m_rtt, m_totals.roundTrips.size() - 1))];
                m_pingSamples[m_pingSamplesCount++ % m_pingSamples.size()] = { m_config.now(), m_rtt };
                ++m_pings;
                ++m_ping;
                m_pingSent = false;
                if (!m_ready && m_pings == 5)
                    SetDelay(m_config.delay ? m_config.delay : ChooseDelay(m_rtt, m_config.hello.fps));
            }
            break;
        case PacketType::Ready:
            if (packet.value < 1 || packet.value > MaxInputDelay || (m_delay && m_delay != packet.value) ||
                (m_config.hello.host && !m_ready))
            {
                ++m_dropped;
                break;
            }
            if (!m_config.hello.host)
                SetDelay(uint32_t(packet.value));
            m_peerReady = true;
            break;
        case PacketType::Frames:
            if (!m_ready || packet.eventAck > m_eventSequence ||
                packet.ack > (m_latest == UINT64_MAX ? m_delay - 1 : m_latest))
            {
                ++m_dropped;
                break;
            }
            for (size_t i = 0; i < packet.count; ++i)
                if (packet.pads[i].frame < m_delay || packet.pads[i].frame >= m_next + 32 ||
                    (i && packet.pads[i].frame != packet.pads[i - 1].frame + 1))
                {
                    ++m_dropped;
                    return;
                }
            if (packet.hashFrame && (packet.hashFrame % 30 || packet.hashFrame > m_next + 32))
            {
                ++m_dropped;
                break;
            }
            if (packet.sequence > m_menuSequence)
            {
                m_menuSequence = packet.sequence;
                m_peerMenuOpen = packet.menuOpen;
                m_peerPace = SlowPc(packet.pace);
            }
            m_ack = std::max(m_ack, packet.ack);
            m_eventAck = std::max(m_eventAck, packet.eventAck);
            m_peerStarted = m_peerStarted || packet.count > 0;
            if (packet.value < m_next + 1024)
                m_peerFrame = std::max(m_peerFrame, packet.value);
            for (size_t i = 0; i < packet.count; ++i)
            {
                const auto& entry = packet.pads[i];
                if (entry.frame >= m_next)
                    m_remote[entry.frame % m_remote.size()] = entry;
            }
            while (m_remote[(m_remoteAck + 1) % m_remote.size()].frame == m_remoteAck + 1)
                ++m_remoteAck;
            if (packet.hashFrame >= m_peerHashFrame)
            {
                m_peerHashFrame = packet.hashFrame;
                m_peerHash = packet.hash;
                m_peerDigest = packet.digest;
            }
            break;
        case PacketType::Event:
        {
            const auto& event = packet.event;
            if (!m_ready || event.sequence <= m_receivedEvent)
                break;
            if (event.sequence != m_receivedEvent + 1)
                break;
            if (event.frame < m_next || event.frame >= m_next + 32 ||
                event.sequence - m_appliedEvent > m_history->remote.size() ||
                !SeatAllowed(!m_config.hello.host, m_config.slotPlayers[event.slot]) ||
                (m_config.prepareEvent && !m_config.prepareEvent(!m_config.hello.host, event)))
            {
                End(EndReason::Invalid);
                break;
            }
            m_history->remote[event.sequence % m_history->remote.size()] = event;
            m_receivedEvent = event.sequence;
            break;
        }
        case PacketType::End:
            if (packet.reason == EndReason::Desync &&
                (!packet.hashFrame || packet.hashFrame % 30 || packet.hashFrame > m_next + 32))
            {
                ++m_dropped;
                break;
            }
            // Kept only for a checkpoint still to come: one already passed is never posted again.
            if (packet.reason == EndReason::Desync && packet.hashFrame > m_hashFrame)
                m_peerEnd = { packet.reason, packet.hashFrame, packet.value, packet.hash };
            else if (m_failure.reason == EndReason::None)
            {
                End(packet.reason, packet.hashFrame, packet.value, packet.hash);
                m_failure.fromPeer = true;
            }
            break;
        }
        m_changed.notify_all();
    }
    void Session::Run(const std::stop_token& stop)
    {
        std::unique_lock lock(m_mutex);
        while (!stop.stop_requested())
        {
            if (m_applyRequested && m_failure.reason == EndReason::None)
            {
                if (!m_config.applyEvents(m_history->application))
                    End(EndReason::Invalid);
                m_applyRequested = false;
                m_applyDone = true;
                m_changed.notify_all();
            }
            for (unsigned i = 0; i < 64; ++i)
            {
                Datagram bytes;
                const size_t size = m_transport->Receive(bytes.bytes);
                if (size == Transport::NoDatagram)
                    break;
                auto& counters = Counters();
                ++counters.received;
                counters.receivedBytes += std::min(size, bytes.bytes.size());
                if (size > bytes.bytes.size())
                {
                    ++m_dropped;
                    continue;
                }
                Packet packet;
                const bool bootstrap = size > 10 && bytes.bytes[10] == uint8_t(PacketType::Hello);
                const auto view = std::span(bytes.bytes).first(size);
                if (size > 10 && bytes.bytes[10] == uint8_t(PacketType::Refused))
                {
                    // Several, so that one hello damaged on the way (its tag then fails too) does not end the join.
                    if (m_config.hello.host || m_havePeer)
                        ++m_dropped;
                    else if (DecodeRefusal(view, m_config.hello.nonce, m_dropped) && ++m_refusals == 10)
                        End(EndReason::Password);
                    continue;
                }
                const uint64_t rejected = m_rejected;
                if (bootstrap ? DecodeHello(view, m_password, packet, m_dropped, &m_rejected)
                              : DecodePacket(view, m_key, packet, m_dropped, &m_rejected,
                                    m_config.hello.host ? Cipher::FromGuest : Cipher::FromHost))
                    Receive(packet, bootstrap);
                else if (bootstrap && m_config.hello.host && !m_havePeer && m_rejected != rejected)
                {
                    // Sent back to that hello's sender alone (no peer yet), and smaller than it: nothing to amplify.
                    Datagram refusal;
                    if (EncodeRefusal(view, refusal))
                        m_transport->Send(refusal.View());
                }
            }
            if (!m_transport->Healthy() && (!m_ready || !m_config.askBeforeEnding))
                End(EndReason::Transport);
            if (m_config.hello.host && !m_havePeer && m_config.now() - m_lastKnock >= 100)
            {
                m_transport->Knock();
                m_lastKnock = m_config.now();
            }
            SendRepair();
            CheckSilence();
            CheckPace();
            // Sends follow the game, not this 2 ms loop: a Frames packet when there is something new to say, else one
            // a frame to resend what is not acknowledged. One every loop (500 a second each way, up to 1 KB each)
            // filled the queue of a slow uplink's router: round trips of 600 ms, then bursts of loss.
            const auto clock = std::chrono::steady_clock::now();
            const auto frameTime = std::chrono::microseconds(
                m_config.sendPaceUs ? m_config.sendPaceUs : 1000000 / std::max<uint32_t>(m_config.hello.fps, 1));
            const bool fresh = m_latest != m_sentLatest || m_hashFrame != m_sentHashFrame ||
                               m_menuOpen != m_sentMenuOpen || m_eventSequence != m_sentEventSequence;
            // The other side acknowledges with every packet, about one a frame: no acknowledgement for three frames
            // while ours are in flight is loss (a Wi-Fi burst). Until it ends, the frames go three times as often, so
            // that the few packets that cross still bring them; a clean link never pays for it.
            if (m_latest == UINT64_MAX || m_latest <= m_ack || m_ack != m_ackSeen)
            {
                m_ackSeen = m_ack;
                m_ackMoved = clock;
            }
            const bool losing = clock - m_ackMoved >= 3 * frameTime;
            const bool framesDue = fresh || clock - m_lastFramesSent >= (losing ? frameTime / 3 : frameTime);
            if (m_established && m_failure.reason == EndReason::None &&
                clock - m_lastReport >= std::chrono::seconds(30))
            {
                if (m_lastReport != std::chrono::steady_clock::time_point{})
                    ReportLink();
                m_lastReport = clock;
            }
            const bool helloDue = clock - m_lastHelloSent >= std::chrono::milliseconds(10);
            if ((!m_ready || m_failure.reason != EndReason::None) && (m_havePeer || !m_config.hello.host) &&
                (helloDue || m_failure.reason != EndReason::None))
            {
                m_lastHelloSent = clock;
                Packet hello;
                hello.hello = m_config.hello;
                if (m_havePeer)
                    hello.hello.echo = m_peer.nonce;
                Send(hello, true);
            }
            if (m_havePeer)
            {
                if (m_failure.reason == EndReason::None &&
                    ((m_config.hello.host && !m_ready) || (m_ready && m_config.now() - m_lastPingSent >= 1000)))
                {
                    if (!m_pingSent)
                    {
                        m_pingSent = true;
                        m_pingStart = m_config.now();
                    }
                    m_lastPingSent = m_config.now();
                    Packet ping;
                    ping.type = PacketType::Ping;
                    ping.value = m_ping;
                    Send(ping);
                }
                if (m_ready && framesDue)
                {
                    m_lastFramesSent = clock;
                    m_sentLatest = m_latest;
                    m_sentHashFrame = m_hashFrame;
                    m_sentMenuOpen = m_menuOpen;
                    m_sentEventSequence = m_eventSequence;
                    // Until the other game has played a frame it may still be waiting for ours (the host for the
                    // guest's, the guest for the delay); then once a second, as the pings.
                    if (!m_peerStarted || clock - m_lastReadySent >= std::chrono::seconds(1))
                    {
                        m_lastReadySent = clock;
                        Packet ready;
                        ready.type = PacketType::Ready;
                        ready.value = m_delay;
                        Send(ready);
                    }
                    Packet frames;
                    frames.type = PacketType::Frames;
                    // Only the frames not acknowledged yet: each packet carries them all, so the first one through
                    // after a burst of loss brings every frame lost in it.
                    if (m_latest != UINT64_MAX && m_latest > m_ack)
                    {
                        const uint64_t begin = std::max({ uint64_t(m_delay), m_ack + 1,
                            m_latest >= MaxFramesInFlight ? m_latest - MaxFramesInFlight + 1 : 0 });
                        for (uint64_t frame = begin; frame <= m_latest; ++frame)
                            frames.pads[frames.count++] = m_local[frame % m_local.size()];
                    }
                    frames.hashFrame = m_hashFrame;
                    frames.hash = m_hash;
                    frames.digest = m_digest;
                    frames.eventAck = m_receivedEvent;
                    frames.menuOpen = m_menuOpen;
                    frames.pace = uint8_t(m_localPace);
                    frames.value = m_next;
                    Send(frames);
                    const uint64_t end = std::min(m_eventSequence, m_eventAck + 8);
                    for (uint64_t sequence = m_eventAck + 1; sequence <= end; ++sequence)
                    {
                        Packet event;
                        event.type = PacketType::Event;
                        event.event = m_history->local[sequence % m_history->local.size()];
                        Send(event);
                    }
                }
                if (m_failure.reason != EndReason::None)
                    SendEnd();
            }
            if (m_failure.reason != EndReason::None)
            {
                m_endSends = std::min(m_endSends + 1, 16u);
                m_changed.notify_all();
                if (m_endSends >= 16 && !m_notifiedEnd && !m_stopping && m_config.ended)
                {
                    m_notifiedEnd = true;
                    const auto failure = m_failure;
                    lock.unlock();
                    m_config.ended(failure);
                    lock.lock();
                }
            }
            if (m_failure.reason != EndReason::None && m_endSends >= 16)
                AnswerEnded(lock, stop);
            else
                m_changed.wait_for(lock, std::chrono::milliseconds(2));
        }
    }
    void Session::SendEnd()
    {
        Packet end;
        end.type = PacketType::End;
        end.reason = m_failure.reason;
        end.hashFrame = m_failure.frame;
        end.hash = m_failure.localHash;
        end.value = m_failure.remoteHash;
        Send(end);
    }
    void Session::AnswerEnded(std::unique_lock<std::mutex>& lock, std::stop_token stop)
    {
        // The first sends can all be lost (a short Wi-Fi drop): until this game closes, each tick in which the other
        // one is still talking gets one more end, so it ends as a quit instead of a lost connection.
        while (!stop.stop_requested())
        {
            bool heard = false;
            for (unsigned i = 0; i < 64; ++i)
            {
                Datagram bytes;
                const size_t size = m_transport->Receive(bytes.bytes);
                if (size == Transport::NoDatagram)
                    break;
                Packet packet;
                heard |= size <= bytes.bytes.size() && (size <= 10 || bytes.bytes[10] != uint8_t(PacketType::Hello)) &&
                         DecodePacket(std::span(bytes.bytes).first(size), m_key, packet, m_dropped, &m_rejected,
                             m_config.hello.host ? Cipher::FromGuest : Cipher::FromHost);
            }
            if (heard)
                SendEnd();
            m_changed.wait_for(lock, std::chrono::milliseconds(50), [&] { return stop.stop_requested(); });
        }
    }
}
