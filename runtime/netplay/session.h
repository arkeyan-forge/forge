#pragma once

#include "netplay/protocol.h"
#include "netplay/session_end.h"
#include "netplay/state_hash.h"
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace netplay
{
    class Transport
    {
    public:
        static constexpr size_t NoDatagram = SIZE_MAX;
        virtual ~Transport() = default;
        virtual bool Send(std::span<const uint8_t> bytes) = 0;
        virtual size_t Receive(std::span<uint8_t> bytes) = 0;
        // The last datagram's sender becomes the peer; true when that changed the peer's address.
        virtual bool AcceptPeer() { return false; }
        // A host that knows the guest's public address (the launcher punched through to it) sends it a tiny datagram
        // until the guest's first packet arrives, so the host's own router lets that guest in.
        virtual void Knock() {}
        virtual bool Healthy() const { return true; }
        virtual uint16_t Port() const { return 0; }
    };
    struct UdpOptions
    {
        uint16_t localPort = 0;      // a joiner binds this port first (the port its launcher punched through)
        std::string knockHost;       // a host knocks at this address (the joiner's public one) until it is reached
        uint16_t knockPort = 0;
    };
    std::unique_ptr<Transport> OpenUdp(
        std::string_view host, uint16_t port, bool listen, std::string& error, const UdpOptions& options = {});
    bool ParseEndpoint(std::string_view text, std::string& host, uint16_t& port);
    struct SessionFailure
    {
        EndReason reason = EndReason::None;
        uint64_t frame = 0, localHash = 0, remoteHash = 0;
        // For the log: the other game said it first, the frame this one was at, and how long the other had been silent.
        bool fromPeer = false, established = false;
        uint64_t atFrame = 0, silentMs = 0;
    };
    // From this round trip on the link itself is slow (the game shows it in a corner chip).
    inline constexpr uint64_t SlowRoundTripMs = 120;
    // Which PC holds an online game below its frame rate: lockstep makes both games follow the slower one.
    enum class SlowPc : uint8_t
    {
        None,
        ThisPc,
        OtherPc,
    };
    // The last three whole seconds' frames and this side's input waits: under 80 % of the frame rate, with a frame in
    // every second (a load or a held game is the Waiting banner's), a side that barely waits is the slow one, and a side
    // that waits most of the time on a clean link sees the other one; the network or both PCs name nobody.
    SlowPc JudgePace(const std::array<uint64_t, 3>& frames, uint64_t waitMs, uint32_t fps, bool cleanLink);
    // The verdict the game shows, from each second's JudgePace on both sides (the other side's rides on its inputs): a
    // side that finds itself slow (ThisPc) is named on both sides unless the other side finds itself slow too, so two
    // slow PCs name nobody; a side that only waits (OtherPc) names nobody on its own, as a faster PC waits anywhere from
    // a third to all of the time. It changes only after three checks in a row, so a pace on the edge does not blink.
    struct SteadyPace
    {
        SlowPc shown = SlowPc::None, pending = SlowPc::None;
        uint32_t repeats = 0;
        bool Next(SlowPc local, SlowPc peer); // true when shown changed
    };
    struct SessionStats
    {
        uint64_t roundTripMs = 0, minPingMs = 0, maxPingMs = 0, goodHash = 0, goodChecks = 0;
        uint64_t lost = 0, rejected = 0, waitedFrames = 0;
        uint64_t resyncs = 0;
        double waitMs = 0, sentPerSecond = 0, receivedPerSecond = 0, sentKB = 0, receivedKB = 0;
        uint32_t delay = 0;
        bool peerMenuOpen = false;
        bool waitingForHost = false; // the joiner's presses wait for the host's first one
        bool repairing = false, backInSync = false, waiting = false;
        // No packet for lostMs: both games hold, the session keeps sending and resumes on the first packet back.
        bool connectionLost = false, askContinue = false;
        uint64_t lostMs = 0, reconnects = 0;
        uint64_t waitedMs = 0;
        uint64_t delayChanges = 0;
        double frameAdvantage = 0; // this side's frames ahead of the other at the last check
        uint64_t balanceSlows = 0;     // how long the game has been held for the other player's input, while waiting
        uint64_t answerMs = 60000; // the wait before the player is asked (SessionConfig::timeoutMs)
        SlowPc slowPc = SlowPc::None;
        std::array<float, 60> pingMs{};
        size_t pingCount = 0;
    };
    struct SessionConfig
    {
        Hello hello{};
        std::string password;
        uint32_t delay = 0;
        uint64_t timeoutMs = 15000, waitingMs = 1000;
        // A silence of lostMs is a lost connection. With askBeforeEnding, a peer silent for timeoutMs, or alive but not
        // advancing, does not end the session: the player is asked (ContinueAlone or KeepWaiting); without it (tests,
        // the handshake) the session ends after timeoutMs as before.
        uint64_t lostMs = 3000;
        bool askBeforeEnding = false;
        // The local input delay follows the round trip and the waits during play (each side its own: the other game
        // reads the pads by frame number); off, it stays the room's.
        bool adaptiveDelay = false;
        // The side ahead (its frame past the other's, counting half the round trip) slows by a little every 30 frames,
        // so that neither runs ahead and then waits in bursts.
        bool balanceAdvantage = false;
        // Resends go once a frame of hello.fps; a test that plays its frames as fast as it can gives its own pace in
        // microseconds (0: the game's frame).
        uint32_t sendPaceUs = 0;
        std::function<uint64_t()> now;
        // The game is loading (a file opened lately): its seconds judge no pace, as a second without a frame.
        std::function<bool()> loading;
        std::function<void(const SessionFailure&)> ended;
        std::array<uint8_t, 16> slotPlayers{};
        std::function<bool(bool, const PortalEvent&)> prepareEvent;
        std::function<bool(const FrameEvents&)> applyEvents;
        BlockSource* blocks = nullptr;
    };
    class Session
    {
    public:
        Session(SessionConfig config, std::unique_ptr<Transport> transport);
        ~Session();
        bool WaitReady();
        bool Exchange(uint64_t frame, const Pad& local, InputFrame& pads, FrameEvents* events = nullptr);
        bool QueueEvents(std::span<const PortalEvent> events);
        uint64_t RoundTripMs() const;
        // A checkpoint in two steps, so that the game never holds for the other player's hash: PostHash at the
        // window's end sends ours (it rides on the inputs), CheckPostedHash a few frames later compares it with theirs,
        // which has come by then, and repairs a difference (`repaired`). CheckHash does both at once. `digest` is the
        // host-side state (threads, scheduler, clock, deliveries, kernel objects): no repair copies it, so a difference
        // there ends the session, as does a memory difference at the checkpoint right after a repair.
        bool PostHash(uint64_t frame, uint64_t hash, uint64_t digest = 0);
        bool CheckPostedHash(uint64_t frame, bool& repaired);
        bool CheckHash(uint64_t frame, uint64_t hash, uint64_t digest = 0);
        uint32_t Delay() const;
        SessionFailure Failure() const;
        uint64_t Dropped() const;
        SessionStats Stats() const;
        void SetMenuOpen(bool open);
        // The player's answer to a lost connection: end the session and play alone, or wait timeoutMs more.
        void ContinueAlone();
        void KeepWaiting();
        bool ContinuingSolo() const;
        void Stop();

    private:
        void Run(const std::stop_token& stop);
        void Receive(const Packet& packet, bool bootstrap);
        bool AcceptSequence(uint64_t sequence);
        void Send(Packet packet, bool bootstrap = false);
        void End(EndReason reason, uint64_t frame = 0, uint64_t local = 0, uint64_t remote = 0);
        void SendEnd();
        void AnswerEnded(std::unique_lock<std::mutex>& lock, std::stop_token stop);
        void SetDelay(uint32_t delay);
        bool Solo(uint64_t frame, const Pad& local, InputFrame& pads, FrameEvents* events);
        struct Repair;
        void StartRepair();
        void ReceiveRepair(const Packet& packet);
        void SendRepair();
        void PrepareRepair();
        void CompleteRepair();
        std::unique_ptr<Repair> m_repair;
        std::array<uint64_t, 2> m_repairTimes{};
        uint64_t m_repairAttempts = 0, m_resyncs = 0, m_lastResync = 0;
        bool m_waiting = false;
        bool m_connectionLost = false, m_askContinue = false;
        uint64_t m_lostSince = 0, m_reconnects = 0, m_waitSince = 0, m_lastKnock = 0;
        void CheckSilence();
        void CheckPace();
        SlowPc m_localPace = SlowPc::None, m_peerPace = SlowPc::None;
        SteadyPace m_pace;
        uint64_t m_paceSecond = 0;
        void AdaptDelay(uint64_t frame);
        void BalanceAdvantage(std::unique_lock<std::mutex>& lock, uint64_t frame);
        uint64_t m_peerFrame = 0, m_balanceSlows = 0;
        double m_advantage = 0, m_advantageSum = 0;
        uint32_t m_advantageCount = 0;
        uint32_t m_localDelay = 0, m_calmChecks = 0, m_calmNeeded = 5, m_checksSinceDrop = 0;
        uint64_t m_recentWaitMs = 0, m_delayChanges = 0;
        struct Second
        {
            uint64_t stamp = UINT64_MAX, sent = 0, received = 0, sentBytes = 0, receivedBytes = 0;
            uint64_t waitMs = 0, frames = 0, waited = 0, minPing = UINT64_MAX, maxPing = 0;
            uint64_t lostBefore = 0; // the loss count when the second began
            bool loading = false;
        };
        Second& Counters();
        void CountInputWait(uint64_t waited);
        void ReportLink();
        void ReportTotals();
        bool Wait(std::unique_lock<std::mutex>& lock, const std::function<bool()>& ready, uint64_t* waited = nullptr);
        SessionConfig m_config;
        std::unique_ptr<Transport> m_transport;
        Key m_password{}, m_key{};
        mutable std::mutex m_mutex;
        std::condition_variable m_changed;
        Hello m_peer{};
        bool m_havePeer = false, m_ready = false, m_peerReady = false, m_notifiedEnd = false;
        bool m_stopping = false, m_established = false, m_menuOpen = false, m_peerMenuOpen = false;
        bool m_hostPressed = false;
        uint64_t m_menuSequence = 0, m_rejected = 0, m_refusals = 0, m_lost = 0, m_firstSequence = 0,
                 m_uniqueReceived = 0;
        uint64_t m_goodChecks = 0, m_started = 0;
        std::array<Second, 60> m_seconds{};
        struct PingSample
        {
            uint64_t time = 0, ms = 0;
        };
        std::array<PingSample, 60> m_pingSamples{};
        size_t m_pingSamplesCount = 0;
        uint32_t m_delay = 0, m_pings = 0, m_endSends = 0;
        uint64_t m_sequence = 0, m_dropped = 0, m_lastReceive = 0, m_rtt = UINT64_MAX;
        uint64_t m_ping = 1, m_pingStart = 0;
        bool m_pingSent = false; // m_ping is out, timed from m_pingStart: sent again, never replaced, until answered
        uint64_t m_next = 0, m_latest = UINT64_MAX, m_ack = 0, m_remoteAck = 0;
        std::array<FramePad, 64> m_local{}, m_remote{};
        struct EventHistory
        {
            EventBatch pending{};
            FrameEvents application{};
            std::array<PortalEvent, 512> local{}, remote{};
        };
        std::unique_ptr<EventHistory> m_history;
        bool m_applyRequested = false, m_applyDone = false;
        uint64_t m_eventSequence = 0, m_eventAck = 0, m_receivedEvent = 0, m_appliedEvent = 0;
        uint64_t m_goodHash = 0;
        uint64_t m_lastPingSent = 0;
        // What the last Frames packet carried, and when (the loop's own clock: a test may hold the session's still).
        std::chrono::steady_clock::time_point m_lastFramesSent{}, m_lastReadySent{}, m_lastHelloSent{}, m_ackMoved{};
        std::chrono::steady_clock::time_point m_lastReport{};
        uint64_t m_reportedLost = 0;
        // The whole session's, for the log's totals: a count of each round trip (the last one: that or more).
        struct Totals
        {
            uint64_t since = 0, waitMs = 0, slowHere = 0, slowThere = 0, longestCut = 0;
            uint32_t lowDelay = 0, highDelay = 0;
            std::array<uint32_t, 1001> roundTrips{};
        } m_totals;
        uint64_t m_sentLatest = UINT64_MAX - 1, m_sentHashFrame = 0, m_sentEventSequence = 0, m_ackSeen = 0;
        bool m_sentMenuOpen = false, m_peerStarted = false;
        uint64_t m_hashFrame = 0, m_hash = 0, m_peerHashFrame = 0, m_peerHash = 0, m_digest = 0, m_peerDigest = 0;
        bool m_justRepaired = false; // the last checkpoint compared was repaired
        uint64_t m_receivedSequence = 0, m_receivedMask = 0;
        SessionFailure m_failure{}, m_peerEnd{};
        std::jthread m_thread;
    };
}
