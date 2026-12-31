#include "netplay/session.h"
#include "netplay/net_sim.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>
#endif

namespace
{
    void Check(bool value, const char* message)
    {
        if (!value)
        {
            fprintf(stderr, "FAIL: %s\n", message);
            std::_Exit(1);
        }
    }
    struct Link
    {
        std::mutex mutex;
        std::array<std::deque<netplay::Datagram>, 2> queues;
        std::mt19937 random{ 283 };
        bool chaos = false, silent = false, virtualTime = false, corrupt = false;
        bool stallRepair = false;
        std::array<bool, 2> muted{};
        uint64_t repairRequests = 0, repairChunks = 0, dataChunks = 0;
        std::atomic<uint64_t> time{ 2000 };
        std::array<std::atomic<bool>, 2> healthy{ true, true };
        // Rewrites what the host sends, under the lock (a forged host): false drops the packet.
        std::function<bool(netplay::Datagram&)> rewriteHost;
    };
    class Wire : public netplay::Transport
    {
    public:
        Wire(Link& link, size_t seat) : m_link(link), m_seat(seat) {}
        bool Send(std::span<const uint8_t> bytes) override
        {
            std::lock_guard lock(m_link.mutex);
            if (!m_link.healthy[m_seat])
                return false;
            if (m_link.virtualTime)
                ++m_link.time;
            if (bytes.size() > 10)
            {
                const auto type = netplay::PacketType(bytes[10]);
                m_link.repairRequests += type == netplay::PacketType::BlockRequest;
                if (type == netplay::PacketType::BlockList || type == netplay::PacketType::BlockData)
                {
                    ++m_link.repairChunks;
                    m_link.dataChunks += type == netplay::PacketType::BlockData;
                    if (m_link.stallRepair)
                        return true;
                }
            }
            if (m_link.silent || m_link.muted[m_seat] || (m_link.chaos && m_link.random() % 5 == 0))
                return true;
            netplay::Datagram packet{};
            packet.size = uint16_t(bytes.size());
            std::copy(bytes.begin(), bytes.end(), packet.bytes.begin());
            if (m_seat == 0 && m_link.rewriteHost && !m_link.rewriteHost(packet))
                return true;
            if (m_link.corrupt && m_link.random() % 7 == 0)
                packet.bytes[packet.size - 1] ^= 1;
            auto& queue = m_link.queues[1 - m_seat];
            if (m_link.chaos && m_link.random() % 3 == 0)
                queue.push_front(packet);
            else
                queue.push_back(packet);
            if (m_link.chaos && m_link.random() % 5 == 0)
                queue.push_back(packet);
            return true;
        }
        bool Healthy() const override { return m_link.healthy[m_seat].load(); }
        size_t Receive(std::span<uint8_t> bytes) override
        {
            std::lock_guard lock(m_link.mutex);
            auto& queue = m_link.queues[m_seat];
            if (queue.empty())
                return NoDatagram;
            const auto packet = queue.front();
            queue.pop_front();
            std::copy(packet.View().begin(), packet.View().end(), bytes.begin());
            return packet.size;
        }

    private:
        Link& m_link;
        size_t m_seat;
    };
    netplay::SessionConfig Config(bool host)
    {
        netplay::SessionConfig config;
        config.hello = netplay::MakeHello("test", std::string(64, 'b'), "test-runtime", "test-cpu", 30, false, host);
        config.hello.nonce[0] = host ? 12 : 27;
        config.password = "room";
        config.delay = host ? 4 : 8;
        config.timeoutMs = 5000;
        config.slotPlayers[0] = 1;
        config.slotPlayers[1] = 2;
        return config;
    }
    // Scenarios that call Exchange in a tight loop resend at the session loop's 2 ms, not once a 30 FPS frame: their
    // lost packets would otherwise each hold both sides 33 ms (Bursts took 49 s instead of 3).
    constexpr uint32_t TightLoopPaceUs = 2000;
    netplay::Pad Pad(uint64_t frame, size_t seat)
    {
        return { { uint16_t(1 + frame + seat * 1000), uint8_t(frame), uint8_t(frame >> 1), int16_t(-int64_t(frame)),
                     int16_t(seat), 123, -456 },
            true };
    }
    void Run(std::unique_ptr<netplay::Transport> host, std::unique_ptr<netplay::Transport> join, bool desync,
        uint32_t delay = 4)
    {
        auto config = Config(true);
        config.delay = delay;
        std::array<std::atomic<uint64_t>, 2> applied{};
        const auto apply = [&](size_t peer, const netplay::FrameEvents& events) {
            for (size_t player = 0; player < 2; ++player)
                for (size_t index = 0; index < events.players[player].count; ++index)
                {
                    const auto& event = events.players[player].events[index];
                    Check(event.frame >= delay && (event.frame - delay) % 7 == 0 && event.slot == player,
                        "event application runs at its frame barrier");
                    ++applied[peer];
                }
            return true;
        };
        config.applyEvents = [&](const netplay::FrameEvents& events) { return apply(0, events); };
        auto joinConfig = Config(false);
        joinConfig.applyEvents = [&](const netplay::FrameEvents& events) { return apply(1, events); };
        config.sendPaceUs = joinConfig.sendPaceUs = TightLoopPaceUs;
        netplay::Session first(config, std::move(host));
        netplay::Session second(joinConfig, std::move(join));
        std::array<std::array<netplay::InputFrame, 600>, 2> results{};
        std::array<uint64_t, 2> stopped{};
        auto eventResults = std::make_unique<std::array<std::array<netplay::FrameEvents, 600>, 2>>();
        const auto play = [&](netplay::Session& session, size_t seat) {
            Check(session.WaitReady(), "session ready");
            Check(session.Delay() == delay, "host delay wins");
            for (uint64_t frame = 0; frame < 600; ++frame)
            {
                netplay::PortalEvent event;
                event.slot = uint8_t(seat);
                event.figure = frame + 1;
                event.hasDump = true;
                event.last = true;
                event.dump.fill(uint8_t(frame + seat));
                if (frame % 7 == 0)
                    Check(session.QueueEvents(std::span(&event, 1)), "queue event");
                if (frame == 0 && seat == 1)
                {
                    event.slot = 0;
                    Check(!session.QueueEvents(std::span(&event, 1)), "guest cannot change player one seat");
                }
                Check(session.Exchange(frame, Pad(frame, seat), results[seat][frame], &(*eventResults)[seat][frame]),
                    "exchange frame and reliable events");
                if ((frame + 1) % 30 == 0 &&
                    !session.CheckHash(frame + 1, desync && seat == 1 && frame == 299 ? 999 : frame + 1))
                {
                    stopped[seat] = frame + 1;
                    const auto failure = session.Failure();
                    fprintf(stderr, "session stopped: seat=%zu frame=%llu reason=%s\n", seat,
                        static_cast<unsigned long long>(frame) + 1, ReasonText(failure.reason));
                    Check(failure.reason == netplay::EndReason::Desync, "desync reason");
                    Check(failure.frame == 300 && failure.localHash == (seat == 0 ? 300u : 999u) &&
                              failure.remoteHash == (seat == 0 ? 999u : 300u),
                        "desync frame and both hashes");
                    return;
                }
            }
        };
        std::thread a([&] { play(first, 0); });
        std::thread b([&] { play(second, 1); });
        a.join();
        b.join();
        const uint64_t frames = desync ? 300 : 600;
        Check(applied[0] == 2 * ((frames - delay + 6) / 7) && applied[1] == applied[0],
            "both event sinks apply each event exactly once");
        Check(first.Stats().goodChecks == (desync ? 9u : 20u) && second.Stats().goodChecks == first.Stats().goodChecks,
            "successful hash checks counted exactly");
        if (desync)
            Check(stopped[0] == 300 && stopped[1] == 300, "both stop at hash frame 300");
        for (uint64_t frame = 0; frame < frames; ++frame)
        {
            Check(netplay::EncodeFrame(results[0][frame]) == netplay::EncodeFrame(results[1][frame]), "same pad pair");
            for (size_t player = 0; player < 2; ++player)
            {
                const bool due = frame >= delay && (frame - delay) % 7 == 0;
                const auto& aEvents = (*eventResults)[0][frame].players[player];
                const auto& bEvents = (*eventResults)[1][frame].players[player];
                Check(aEvents.count == (due ? 1 : 0) && bEvents.count == aEvents.count,
                    "events delivered exactly once at N plus D on both peers");
                if (due)
                {
                    const auto& aEvent = aEvents.events[0];
                    const auto& bEvent = bEvents.events[0];
                    Check(aEvent.figure == frame - delay + 1 && aEvent.frame == frame &&
                              aEvent.sequence == (frame - delay) / 7 + 1 && aEvent.slot == player &&
                              aEvent.dump == bEvent.dump && aEvent.dump[0] == uint8_t(frame - delay + player),
                        "ordered event identity, frame and dump");
                }
            }
            netplay::InputFrame expected{};
            if (frame >= delay)
                expected = { Pad(frame - delay, 0), Pad(frame - delay, 1) };
            Check(netplay::EncodeFrame(results[0][frame]) == netplay::EncodeFrame(expected), "pads arrive at N plus D");
        }
    }
    void RoundTrips()
    {
        using namespace netplay;
        Link link;
        link.virtualTime = true;
        auto host = Config(true), join = Config(false);
        host.now = join.now = [&] { return link.time.load(); };
        host.timeoutMs = join.timeoutMs = 100000;
        Session first(host, std::make_unique<Wire>(link, 0));
        Session second(join, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "ready before RTT refresh");
        link.time += 1001;
        for (unsigned wait = 0; wait < 1000 && !second.RoundTripMs(); ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Check(first.RoundTripMs() > 0 && second.RoundTripMs() > 0, "both peers measure the round trip for F3");
    }

    // What reaches the host held `holdMs` (real time): a round trip that grows past the one-second ping.
    class HeldWire : public Wire
    {
    public:
        HeldWire(Link& link, size_t seat, const std::atomic<uint64_t>& holdMs) : Wire(link, seat), m_holdMs(holdMs) {}
        size_t Receive(std::span<uint8_t> bytes) override
        {
            const auto now = std::chrono::steady_clock::now();
            netplay::Datagram packet{};
            for (size_t got; (got = Wire::Receive(packet.bytes)) != NoDatagram;)
            {
                packet.size = uint16_t(got);
                m_held.push_back({ now, packet });
            }
            if (m_held.empty() || now - m_held.front().first < std::chrono::milliseconds(m_holdMs.load()))
                return NoDatagram;
            packet = m_held.front().second;
            m_held.pop_front();
            std::copy(packet.View().begin(), packet.View().end(), bytes.begin());
            return packet.size;
        }

    private:
        const std::atomic<uint64_t>& m_holdMs;
        std::deque<std::pair<std::chrono::steady_clock::time_point, netplay::Datagram>> m_held;
    };

    void SlowRoundTrip()
    {
        using namespace netplay;
        Link link;
        std::atomic<uint64_t> holdMs{ 0 };
        auto host = Config(true), join = Config(false);
        host.timeoutMs = join.timeoutMs = host.lostMs = join.lostMs = 100000;
        Session first(host, std::make_unique<HeldWire>(link, 0, holdMs));
        Session second(join, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "ready before the round trip grows");
        holdMs = 1500;
        const auto start = std::chrono::steady_clock::now();
        while (first.RoundTripMs() < 1500 && std::chrono::steady_clock::now() - start < std::chrono::seconds(8))
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        Check(first.RoundTripMs() >= 1500, "a round trip over a second is measured, not left at its old value");
        first.Stop();
        second.Stop();
    }

    struct Blocks : netplay::BlockSource
    {
        std::vector<netplay::Block> blocks;
        std::vector<std::vector<uint8_t>> bytes;
        bool refuseWrite = false;
        explicit Blocks(size_t count = 3)
        {
            for (size_t i = 0; i < count; ++i)
            {
                blocks.push_back({ uint32_t(0x10000 + i * 0x10000), netplay::Heap::Virtual4K, 0 });
                bytes.emplace_back(4097, uint8_t(i));
            }
            TotalHash();
        }
        std::span<const netplay::Block> ListBlocks() override { return blocks; }
        bool ReadBlock(size_t index, std::vector<uint8_t>& result) override
        {
            result = bytes.at(index);
            return true;
        }
        bool WriteBlock(size_t index, std::span<const uint8_t> value) override
        {
            if (value.size() != bytes.at(index).size())
                return false;
            if (!refuseWrite)
                std::copy(value.begin(), value.end(), bytes[index].begin());
            return true;
        }
        size_t BlockBytes(size_t index) override { return index < bytes.size() ? bytes[index].size() : 0; }
        uint64_t TotalHash() override
        {
            uint64_t total = netplay::HashSeed;
            for (size_t i = 0; i < blocks.size(); ++i)
            {
                blocks[i].hash = netplay::HashBytes(bytes[i], blocks[i].address, {});
                total = netplay::Mix(total, (uint64_t(blocks[i].address) << 32) | uint32_t(blocks[i].heap));
                total = netplay::Mix(total, blocks[i].hash);
            }
            return total;
        }
    };

    void Repair(bool chaos, size_t differences = 1, bool layout = false, bool badTotal = false, unsigned attempts = 1,
        bool expire = false, bool stall = false, bool shortBlock = false)
    {
        using namespace netplay;
        Link link;
        link.chaos = chaos;
        link.stallRepair = stall;
        Blocks hostBlocks(std::max(size_t(80), differences)), guestBlocks = hostBlocks;
        if (differences == 64)
            for (size_t i = 0; i < differences; ++i)
            {
                hostBlocks.bytes[i].resize(65536, uint8_t(i));
                guestBlocks.bytes[i] = hostBlocks.bytes[i];
            }
        guestBlocks.refuseWrite = badTotal;
        // The guest's last changed block is one byte shorter than the host's: the whole repair must be refused.
        if (shortBlock)
            guestBlocks.bytes[differences - 1].pop_back();
        if (layout)
            guestBlocks.blocks.back().heap = Heap::Physical;
        auto host = Config(true), guest = Config(false);
        std::atomic<uint64_t> time{ 2000 };
        host.now = guest.now = [&] { return time.load(); };
        host.timeoutMs = guest.timeoutMs = 100000;
        host.blocks = &hostBlocks;
        guest.blocks = &guestBlocks;
        Session first(host, std::make_unique<Wire>(link, 0));
        Session second(guest, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "repair session ready");
        uint64_t frame = 0;
        for (unsigned attempt = 0; attempt < attempts; ++attempt)
        {
            for (size_t i = 0; i < differences; ++i)
                guestBlocks.bytes[i][0] ^= 0x80;
            const auto guestBefore = guestBlocks.bytes;
            const auto hostHash = hostBlocks.TotalHash(), guestHash = guestBlocks.TotalHash();
            auto advance = [&](Session& session, size_t seat) {
                InputFrame pads;
                for (uint64_t f = frame; f < frame + 30; ++f)
                    Check(session.Exchange(f, Pad(f, seat), pads), "frames advance before repair");
            };
            std::thread a([&] { advance(first, 0); });
            std::thread b([&] { advance(second, 1); });
            a.join();
            b.join();
            frame += 30;
            std::array<bool, 2> repaired{};
            std::thread c([&] { repaired[0] = first.CheckHash(frame, hostHash); });
            std::thread d([&] { repaired[1] = second.CheckHash(frame, guestHash); });
            if (stall)
            {
                bool requested = false;
                for (unsigned wait = 0; wait < 1000; ++wait)
                {
                    {
                        std::lock_guard lock(link.mutex);
                        requested = link.repairRequests > 0 && link.repairChunks > 0;
                    }
                    if (requested && first.Stats().repairing && second.Stats().repairing)
                        break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                Check(requested && first.Stats().repairing && second.Stats().repairing,
                    "both games remain held during repair");
                time += 5001;
            }
            c.join();
            d.join();
            const bool failed =
                layout || differences > 64 || badTotal || (attempt == 2 && !expire) || stall || shortBlock;
            Check(repaired[0] == !failed && repaired[1] == !failed, "both peers agree on repair outcome");
            if (failed)
            {
                for (auto* session : { &first, &second })
                {
                    Check(session->Failure().reason == EndReason::Desync && session->ContinuingSolo(),
                        "failed repair continues solo with desync reason");
                    InputFrame pads;
                    Check(session->Exchange(frame, Pad(frame, 0), pads), "failed repair releases frame barrier");
                }
                Check(!shortBlock || guestBlocks.bytes == guestBefore, "refused repair leaves memory as it was");
                break;
            }
            Check(first.Stats().resyncs == attempt + 1 && second.Stats().resyncs == attempt + 1,
                "successful repairs counted on both peers");
            Check(hostBlocks.bytes == guestBlocks.bytes && first.Stats().backInSync && second.Stats().backInSync,
                "repair copies complete blocks and shows back in sync");
            time += 2000;
            Check(!first.Stats().backInSync && !second.Stats().backInSync, "back in sync expires after two seconds");
            if (expire)
                time += 60000;
            std::thread e([&] { advance(first, 0); });
            std::thread f([&] { advance(second, 1); });
            e.join();
            f.join();
            frame += 30;
            std::thread g(
                [&] { Check(first.CheckHash(frame, hostBlocks.TotalHash()), "host stays in sync after repair"); });
            std::thread h(
                [&] { Check(second.CheckHash(frame, guestBlocks.TotalHash()), "guest stays in sync after repair"); });
            g.join();
            h.join();
            Check(first.Stats().resyncs == attempt + 1 && second.Stats().resyncs == attempt + 1,
                "ordinary checkpoints do not count as repairs");
        }
        if (!layout && differences <= 64 && attempts == 1)
        {
            std::lock_guard lock(link.mutex);
            Check(link.repairRequests > 0 && link.repairChunks > 0, "repair uses requested chunks");
        }
    }

    // A host with the session key that sends a repair stream of its own: each of its BlockData chunks is replaced by
    // the same chunk of `forged` (past its end, dropped). Every malformed stream must end the session as a desync
    // before the joiner writes a byte.
    void ForgedRepair(const char* what, const std::vector<uint8_t>& forged, uint32_t changeTotalAt = UINT32_MAX)
    {
        using namespace netplay;
        Link link;
        // Blocks 0 and 1 differ, so the real stream (4 + 2 * (8 + 4097) bytes, 9 chunks) is at least as long as
        // every forged one; block 2 has a size of its own.
        Blocks hostBlocks(3);
        hostBlocks.bytes[2].resize(100);
        Blocks guestBlocks = hostBlocks;
        guestBlocks.bytes[0][0] ^= 0x80;
        guestBlocks.bytes[1][0] ^= 0x80;
        const auto guestBefore = guestBlocks.bytes;
        auto host = Config(true), guest = Config(false);
        std::atomic<uint64_t> time{ 2000 };
        host.now = guest.now = [&] { return time.load(); };
        host.timeoutMs = guest.timeoutMs = 100000;
        host.blocks = &hostBlocks;
        guest.blocks = &guestBlocks;
        const auto key = SessionKey(PasswordKey(host.password), host.hello.nonce, guest.hello.nonce);
        link.rewriteHost = [&](Datagram& datagram) {
            Packet packet;
            uint64_t dropped = 0;
            if (!DecodePacket(datagram.View(), key, packet, dropped, nullptr, Cipher::FromHost) ||
                packet.type != PacketType::BlockData)
                return true;
            const uint64_t offset = uint64_t(packet.chunk.index) * RepairChunkBytes;
            if (offset >= forged.size())
                return false;
            packet.chunk.total = uint32_t(forged.size()) + (packet.chunk.index == changeTotalAt ? RepairChunkBytes : 0);
            packet.chunk.size = uint16_t(std::min(uint64_t(RepairChunkBytes), forged.size() - offset));
            std::copy_n(forged.begin() + ptrdiff_t(offset), packet.chunk.size, packet.chunk.bytes.begin());
            return EncodePacket(packet, key, datagram, Cipher::FromHost);
        };
        const uint64_t hashes[2] = { hostBlocks.TotalHash(), guestBlocks.TotalHash() };
        Session first(host, std::make_unique<Wire>(link, 0));
        Session second(guest, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "forged repair: ready");
        std::array<bool, 2> repaired{ true, true };
        const auto check = [&](Session& session, size_t seat) {
            InputFrame pads;
            for (uint64_t f = 0; f < 30; ++f)
                Check(session.Exchange(f, Pad(f, seat), pads), "forged repair: frames advance");
            repaired[seat] = session.CheckHash(30, hashes[seat]);
        };
        std::thread a([&] { check(first, 0); });
        std::thread b([&] { check(second, 1); });
        a.join();
        b.join();
        if (repaired[0] || repaired[1] || second.Failure().reason != EndReason::Desync ||
            guestBlocks.bytes != guestBefore)
        {
            fprintf(stderr, "forged repair: %s\n", what);
            Check(false, "a forged repair stream ends in a desync and leaves the joiner's memory as it was");
        }
    }
    // A repair stream as the host builds it: the count, then each block's index, size and bytes.
    std::vector<uint8_t> RepairStreamOf(
        uint32_t count, std::initializer_list<std::pair<uint32_t, uint32_t>> blocks, size_t trailing = 0)
    {
        std::vector<uint8_t> bytes;
        const auto put = [&](uint32_t value) {
            for (int i = 0; i < 4; ++i)
                bytes.push_back(uint8_t(value >> (8 * i)));
        };
        put(count);
        for (const auto& [index, size] : blocks)
        {
            put(index);
            put(size);
            bytes.insert(bytes.end(), size, 0x5A);
        }
        bytes.insert(bytes.end(), trailing, 0);
        return bytes;
    }
    void ForgedRepairs()
    {
        ForgedRepair("more blocks than a repair allows", RepairStreamOf(netplay::MaxRepairBlocks + 1, {}));
        ForgedRepair("an index past the last block", RepairStreamOf(1, { { 3, 100 } }));
        ForgedRepair("the same index twice", RepairStreamOf(2, { { 0, 4097 }, { 0, 4097 } }));
        ForgedRepair("indexes going down", RepairStreamOf(2, { { 1, 4097 }, { 0, 4097 } }));
        ForgedRepair("a block one byte longer", RepairStreamOf(1, { { 0, 4098 } }));
        ForgedRepair("a block one byte shorter", RepairStreamOf(1, { { 0, 4096 } }));
        ForgedRepair("the size of another block", RepairStreamOf(1, { { 0, 100 } }));
        ForgedRepair("an empty block", RepairStreamOf(1, { { 2, 0 } }));
        ForgedRepair("bytes after the last block", RepairStreamOf(1, { { 0, 4097 } }, 1));
        ForgedRepair("a count with no blocks after it", RepairStreamOf(1, {}));
        ForgedRepair("a total that changes mid-stream", RepairStreamOf(1, { { 0, 4097 } }), 1);
    }

    // What no repair can put back ends the session at once: a host-side state (digest) that differs, memory equal or not,
    // and memory that differs again at the checkpoint after a repair. Neither game shows "Back in sync".
    void UnrepairableDesync(bool digest, bool memoryToo)
    {
        using namespace netplay;
        Link link;
        Blocks hostBlocks(80), guestBlocks = hostBlocks;
        auto host = Config(true), guest = Config(false);
        std::atomic<uint64_t> time{ 2000 };
        host.now = guest.now = [&] { return time.load(); };
        host.timeoutMs = guest.timeoutMs = 100000;
        host.blocks = &hostBlocks;
        guest.blocks = &guestBlocks;
        Session first(host, std::make_unique<Wire>(link, 0));
        Session second(guest, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "unrepairable: ready");
        uint64_t frame = 0;
        // checkpoint: true when both sides passed it.
        const auto checkpoint = [&](uint64_t guestDigest) {
            std::array<bool, 2> passed{};
            std::thread a([&] {
                InputFrame pads;
                for (uint64_t f = frame; f < frame + 30; ++f)
                    Check(first.Exchange(f, Pad(f, 0), pads), "unrepairable: frames advance");
                passed[0] = first.CheckHash(frame + 30, hostBlocks.TotalHash(), 5);
            });
            std::thread b([&] {
                InputFrame pads;
                for (uint64_t f = frame; f < frame + 30; ++f)
                    Check(second.Exchange(f, Pad(f, 1), pads), "unrepairable: frames advance");
                passed[1] = second.CheckHash(frame + 30, guestBlocks.TotalHash(), guestDigest);
            });
            a.join();
            b.join();
            frame += 30;
            Check(passed[0] == passed[1], "unrepairable: both sides agree");
            return passed[0];
        };
        if (memoryToo)
            guestBlocks.bytes[3][0] ^= 0x80;
        if (!digest)
        {
            Check(checkpoint(5), "unrepairable: the first difference is repaired");
            Check(first.Stats().resyncs == 1 && hostBlocks.bytes == guestBlocks.bytes, "unrepairable: repaired once");
            guestBlocks.bytes[7][0] ^= 0x80; // the same cause, still at work after the repair
        }
        Check(!checkpoint(digest ? 6 : 5), "unrepairable: the checkpoint fails");
        for (auto* session : { &first, &second })
        {
            const auto failure = session->Failure();
            Check(failure.reason == EndReason::Desync && failure.frame == frame && session->ContinuingSolo(),
                "unrepairable: the session ends with a desync, both play on alone");
            Check(session->Stats().resyncs == (digest ? 0u : 1u) && !session->Stats().repairing,
                "unrepairable: no repair is tried");
        }
    }

    void OnlineMenuAndStats()
    {
        using namespace netplay;
        Link link;
        link.chaos = link.virtualTime = link.corrupt = true;
        auto host = Config(true), join = Config(false);
        host.now = join.now = [&] { return link.time.load(); };
        host.timeoutMs = join.timeoutMs = 100000;
        host.sendPaceUs = join.sendPaceUs = TightLoopPaceUs;
        Session first(host, std::make_unique<Wire>(link, 0));
        Session second(join, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "statistics session ready");
        for (bool open : { true, false })
        {
            first.SetMenuOpen(open);
            for (unsigned i = 0; i < 1000 && second.Stats().peerMenuOpen != open; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Check(second.Stats().peerMenuOpen == open, "peer sees menu opening and closing through loss");
        }
        auto play = [&](Session& session, size_t seat) {
            InputFrame pads;
            // Enough packets to leave the 64-sequence window that loss is counted behind (about one a frame).
            for (uint64_t frame = 0; frame < 900; ++frame)
                Check(session.Exchange(frame, Pad(frame, seat), pads), "lossy statistics exchange");
        };
        std::thread a([&] { play(first, 0); });
        std::thread b([&] { play(second, 1); });
        a.join();
        b.join();
        const auto stats = first.Stats();
        Check(stats.lost > 0 && stats.rejected > 0 && stats.waitedFrames > 0 && stats.waitMs > 0,
            "loss, bad tags and input waits counted independently");
        Check(stats.sentPerSecond > 0 && stats.receivedPerSecond > 0 && stats.sentKB > 0 && stats.receivedKB > 0,
            "packet and byte rates measured");
        Check(stats.pingCount > 0 && stats.minPingMs <= stats.roundTripMs && stats.maxPingMs >= stats.minPingMs,
            "ping history and bounds available");
        link.time += 61000;
        Check(first.Stats().waitedFrames == 0 && first.Stats().waitMs == 0, "input waits expire after sixty seconds");
    }
    // The games give Player 1 to the first pad pressed at the title: the joiner's presses reach both games only from
    // the host's first press on, at the same frame.
    void JoinerWaitsForHost()
    {
        using namespace netplay;
        Link link;
        auto hostConfig = Config(true), joinConfig = Config(false);
        hostConfig.sendPaceUs = joinConfig.sendPaceUs = TightLoopPaceUs;
        Session host(hostConfig, std::make_unique<Wire>(link, 0));
        Session join(joinConfig, std::make_unique<Wire>(link, 1));
        Check(host.WaitReady() && join.WaitReady(), "joiner gate session ready");
        Check(join.Stats().waitingForHost && !host.Stats().waitingForHost, "the joiner waits for the host's press");
        constexpr uint64_t frames = 120, firstPress = 50;
        std::array<std::vector<InputFrame>, 2> seen{ std::vector<InputFrame>(frames), std::vector<InputFrame>(frames) };
        auto play = [&](Session& session, size_t seat) {
            for (uint64_t frame = 0; frame < frames; ++frame)
            {
                auto pad = Pad(frame, seat);
                if (seat == 0 && frame < firstPress)
                    pad.state = {};
                Check(session.Exchange(frame, pad, seen[seat][frame]), "joiner gate exchange");
            }
        };
        std::thread a([&] { play(host, 0); });
        std::thread b([&] { play(join, 1); });
        a.join();
        b.join();
        const uint64_t delay = host.Delay();
        for (uint64_t frame = delay; frame < frames; ++frame)
        {
            Check(EncodeFrame(seen[0][frame]) == EncodeFrame(seen[1][frame]), "both games read the same gated pads");
            Check(seen[0][frame][1].connected, "the waiting joiner's pad stays connected");
            Check((seen[0][frame][1].state.buttons != 0) == (frame >= firstPress + delay),
                "the joiner's presses start with the host's first");
        }
        Check(!join.Stats().waitingForHost, "the joiner no longer waits");
    }
    // A dropped connection pauses both games and resumes on its own; after the wait the player is asked, and a peer
    // that answers but does not advance is waited for. With networkError the guest's own network is down: its sends
    // fail and its transport reports the error, as a Wi-Fi drop does, and the session still waits instead of ending.
    void Reconnection(bool networkError)
    {
        using namespace netplay;
        Link link;
        std::atomic<uint64_t> time{ 0 };
        const auto configure = [&](bool host) {
            auto config = Config(host);
            config.now = [&] { return time.load(); };
            config.delay = 2;
            config.timeoutMs = 60000;
            config.lostMs = 3000;
            config.askBeforeEnding = true;
            return config;
        };
        Session host(configure(true), std::make_unique<Wire>(link, 0));
        Session guest(configure(false), std::make_unique<Wire>(link, 1));
        Check(host.WaitReady() && guest.WaitReady(), "ready before the drop");
        std::atomic<uint64_t> hostFrame{ 0 }, guestFrame{ 0 };
        std::atomic<bool> stop{ false };
        const auto play = [&](Session& session, size_t seat, std::atomic<uint64_t>& frame) {
            InputFrame pads;
            while (!stop && session.Failure().reason == EndReason::None)
            {
                if (!session.Exchange(frame, Pad(frame, seat), pads))
                    break;
                ++frame;
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        };
        std::jthread a([&] { play(host, 0, hostFrame); });
        std::jthread b([&] { play(guest, 1, guestFrame); });
        const auto until = [&](const std::function<bool()>& done) {
            for (unsigned i = 0; i < 20000 && !done(); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return done();
        };
        const auto drop = [&](bool down) {
            std::lock_guard lock(link.mutex);
            link.silent = down;
            if (networkError)
                link.healthy[1] = !down;
        };
        Check(until([&] { return hostFrame > 100 && guestFrame > 100; }), "frames advance before the drop");
        drop(true);
        // Ten seconds without a packet: both hold, report a lost connection, and nothing ends.
        for (unsigned i = 0; i < 100; ++i)
        {
            time.fetch_add(100);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        Check(until([&] { return host.Stats().connectionLost && guest.Stats().connectionLost; }),
            "a silence of lostMs is a lost connection on both sides");
        const uint64_t held = hostFrame;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Check(hostFrame <= held + 3 && host.Failure().reason == EndReason::None && !host.Stats().askContinue,
            "a lost connection holds the game without ending it");
        Check(guest.Failure().reason == EndReason::None, "a network error on the guest does not end its session");
        drop(false);
        Check(until([&] {
            return !host.Stats().connectionLost && !guest.Stats().connectionLost && hostFrame > held + 100;
        }),
            "the connection comes back on its own and frames advance again");
        Check(host.Stats().reconnects == 1 && guest.Stats().reconnects == 1, "each side counts the reconnection");
        // A minute and more: the player is asked; waiting more clears the question, continuing alone ends.
        drop(true);
        for (unsigned i = 0; i < 700; ++i)
        {
            time.fetch_add(100);
            std::this_thread::sleep_for(std::chrono::microseconds(300));
        }
        Check(until([&] { return host.Stats().askContinue; }) && host.Failure().reason == EndReason::None,
            "after timeoutMs the player is asked, the session still open");
        host.KeepWaiting();
        Check(!host.Stats().askContinue && host.Stats().connectionLost, "waiting more clears the question");
        host.ContinueAlone();
        Check(host.Failure().reason == EndReason::Timeout, "continuing alone ends the session for the solo path");
        stop = true;
        guest.Stop();
    }

    // Each side moves its own input delay during play: the frames it skips repeat its last input and the input of a
    // frame that falls on one already sent is dropped, so both games still read the same pads for every frame.
    void AdaptiveDelay()
    {
        using namespace netplay;
        const auto ms = [] {
            return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                    .count());
        };
        for (const bool network : { true, false })
        {
            Link link;
            const auto configure = [&](bool host) {
                auto config = Config(host);
                config.delay = 1;
                config.timeoutMs = 100000;
                config.adaptiveDelay = true;
                return config;
            };
            // 60 ms each way with 20 ms of jitter (reordering): a round trip near 140 ms asks for four frames at 30.
            NetSim sim;
            sim.delayMs = network ? 60 : 0;
            sim.jitterMs = network ? 20 : 0;
            Session host(configure(true), SimulateNetwork(std::make_unique<Wire>(link, 0), sim, ms));
            Session guest(configure(false), SimulateNetwork(std::make_unique<Wire>(link, 1), sim, ms));
            Check(host.WaitReady() && guest.WaitReady(), "ready before the adaptive delay");
            const uint64_t frames = network ? 300 : 600;
            std::vector<std::pair<uint16_t, uint16_t>> seen[2];
            uint32_t highest[2] = {};
            const auto play = [&](Session& session, size_t seat, bool slow) {
                seen[seat].resize(frames);
                InputFrame pads;
                for (uint64_t frame = 0; frame < frames; ++frame)
                {
                    if (network)
                        std::this_thread::sleep_for(std::chrono::milliseconds(8));
                    // Without network delay, the guest is a slow PC between frames 100 and 400.
                    if (slow && frame > 100 && frame < 400)
                        std::this_thread::sleep_for(std::chrono::milliseconds(4));
                    Check(session.Exchange(frame, Pad(frame, seat), pads), "adaptive exchange");
                    seen[seat][frame] = { pads[0].state.buttons, pads[1].state.buttons };
                    highest[seat] = std::max(highest[seat], session.Delay());
                }
            };
            std::jthread a([&] { play(host, 0, false); });
            play(guest, 1, !network);
            a.join();
            Check(seen[0] == seen[1], "both games read the same pads for every frame while the delay moves");
            if (network)
                Check(highest[0] >= 3 && highest[1] >= 3, "the delay rises with the round trip");
            else
                Check(highest[0] <= 3, "a slower PC's waits add one frame at most");
            host.Stop();
            guest.Stop();
        }
    }

    // A 350 ms round trip at 60 FPS needs more than 8 frames of delay: once it has climbed, neither game waits.
    void LongRoundTrip()
    {
        using namespace netplay;
        const auto ms = [] {
            return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                    .count());
        };
        Link link;
        const auto configure = [&](bool host) {
            auto config = Config(host);
            config.hello.fps = 60;
            config.delay = 0;
            config.timeoutMs = 100000;
            config.adaptiveDelay = true;
            return config;
        };
        NetSim sim;
        sim.delayMs = 175;
        Session host(configure(true), SimulateNetwork(std::make_unique<Wire>(link, 0), sim, ms));
        Session guest(configure(false), SimulateNetwork(std::make_unique<Wire>(link, 1), sim, ms));
        Check(host.WaitReady() && guest.WaitReady(), "ready over a long round trip");
        constexpr uint64_t Frames = 600, Settled = 300;
        std::vector<std::pair<uint16_t, uint16_t>> seen[2];
        uint64_t settledWaitMs[2] = {};
        const auto play = [&](Session& session, size_t seat) {
            seen[seat].resize(Frames);
            InputFrame pads;
            for (uint64_t frame = 0; frame < Frames; ++frame)
            {
                std::this_thread::sleep_for(std::chrono::microseconds(16667));
                const uint64_t start = ms();
                Check(session.Exchange(frame, Pad(frame, seat), pads), "long round trip exchange");
                if (frame >= Settled)
                    settledWaitMs[seat] += ms() - start;
                seen[seat][frame] = { pads[0].state.buttons, pads[1].state.buttons };
            }
        };
        std::jthread a([&] { play(host, 0); });
        play(guest, 1);
        a.join();
        Check(seen[0] == seen[1], "both games read the same pads over a long round trip");
        fprintf(stderr, "long round trip: delay %u/%u, waited %llu/%llu ms in the last %llu frames\n", host.Delay(),
            guest.Delay(), static_cast<unsigned long long>(settledWaitMs[0]),
            static_cast<unsigned long long>(settledWaitMs[1]), static_cast<unsigned long long>(Frames - Settled));
        Check(host.Delay() > 8 && guest.Delay() > 8, "the delay climbs past 8 frames");
        // Before the larger limits each game waited about 8 s here; a little jitter of the threads stays far below.
        Check(settledWaitMs[0] < 1000 && settledWaitMs[1] < 1000, "once settled, neither game keeps waiting");
        host.Stop();
        guest.Stop();
    }

    // Two games at 60 FPS over a link: a delay, an uplink of rateKbps behind a router queue, loss bursts. Returns the
    // worst round trip of the last pings, the wait of the last half, and both sides' sends a second.
    struct LinkRun
    {
        uint64_t worstPing = 0, settledWaitMs[2] = {}, frames = 0, delayChanges[2] = {};
        double sentPerSecond[2] = {}, sentKB[2] = {};
        uint32_t delay[2] = {};
    };
    LinkRun PlayOver(const char* spec, uint64_t frames)
    {
        using namespace netplay;
        const auto ms = [] {
            return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                    .count());
        };
        Link link;
        const auto configure = [&](bool host) {
            auto config = Config(host);
            config.hello.fps = 60;
            config.delay = 0;
            config.timeoutMs = 100000;
            config.adaptiveDelay = true;
            config.balanceAdvantage = true;
            return config;
        };
        NetSim sim;
        std::string error;
        Check(ParseNetSim(spec, sim, error), "link spec");
        Session host(configure(true), SimulateNetwork(std::make_unique<Wire>(link, 0), sim, ms));
        sim.seed += 1;
        Session guest(configure(false), SimulateNetwork(std::make_unique<Wire>(link, 1), sim, ms));
        Check(host.WaitReady() && guest.WaitReady(), "ready over the link");
        std::vector<std::pair<uint16_t, uint16_t>> seen[2];
        LinkRun run;
        run.frames = frames;
        std::array<SessionStats, 2> stats{};
        const auto play = [&](Session& session, size_t seat) {
            seen[seat].resize(frames);
            InputFrame pads;
            for (uint64_t frame = 0; frame < frames; ++frame)
            {
                std::this_thread::sleep_for(std::chrono::microseconds(16667));
                const uint64_t start = ms();
                Check(session.Exchange(frame, Pad(frame, seat), pads), "exchange over the link");
                if (frame >= frames / 2)
                    run.settledWaitMs[seat] += ms() - start;
                seen[seat][frame] = { pads[0].state.buttons, pads[1].state.buttons };
            }
            stats[seat] = session.Stats();
        };
        std::jthread a([&] { play(host, 0); });
        play(guest, 1);
        a.join();
        Check(seen[0] == seen[1], "both games read the same pads over the link");
        for (size_t seat = 0; seat < 2; ++seat)
        {
            for (size_t i = 0; i < stats[seat].pingCount; ++i)
                if (i + 5 >= stats[seat].pingCount)
                    run.worstPing = std::max(run.worstPing, uint64_t(stats[seat].pingMs[i]));
            run.sentPerSecond[seat] = stats[seat].sentPerSecond;
            run.sentKB[seat] = stats[seat].sentKB;
            run.delayChanges[seat] = stats[seat].delayChanges;
        }
        run.delay[0] = host.Delay();
        run.delay[1] = guest.Delay();
        fprintf(stderr,
            "link %s: worst late ping %llu ms, delay %u/%u, waited %llu/%llu ms in the last %llu frames, sent "
            "%.0f/%.0f "
            "packets and %.1f/%.1f KB a second\n",
            spec, static_cast<unsigned long long>(run.worstPing), run.delay[0], run.delay[1],
            static_cast<unsigned long long>(run.settledWaitMs[0]),
            static_cast<unsigned long long>(run.settledWaitMs[1]), static_cast<unsigned long long>(frames - frames / 2),
            run.sentPerSecond[0], run.sentPerSecond[1], run.sentKB[0], run.sentKB[1]);
        host.Stop();
        guest.Stop();
        return run;
    }

    // A home uplink of 1 Mbit/s behind a router that queues 600 ms. A packet every 2 ms loop with the last 32 frames
    // (about 4 Mbit/s) filled that queue: 600 ms round trips and the delay at its ceiling. Now the session sends about
    // one packet a frame with only what is not acknowledged.
    void SlowUplink()
    {
        const auto run = PlayOver("delay=20,rate=1000,queue=600", 360);
        Check(run.worstPing < 150, "a slow uplink keeps its own round trip: no queue builds up");
        Check(run.delay[0] <= 4 && run.delay[1] <= 4, "the input delay stays the network's");
        Check(run.settledWaitMs[0] < 1000 && run.settledWaitMs[1] < 1000, "neither game keeps waiting");
        for (size_t seat = 0; seat < 2; ++seat)
            Check(run.sentPerSecond[seat] < 200 && run.sentKB[seat] < 40, "about a packet a frame, a few KB a second");
    }

    // Wi-Fi's bursts: every 2 s, 400 ms where 90 % of the packets are lost. Every packet carries all the frames not
    // acknowledged, and they go three times as often while no acknowledgement comes: the few that cross bring them.
    void LossSpikes()
    {
        const auto run = PlayOver("delay=30,jitter=5,burst=2000:400:90", 600);
        // The last 300 frames are 5 s, two or three bursts: about 170 ms held in each (300 before the faster resends).
        Check(run.settledWaitMs[0] < 750 && run.settledWaitMs[1] < 750, "a burst holds the games for part of it only");
        Check(run.delay[0] <= 6 && run.delay[1] <= 6, "bursts do not leave the delay high");
    }

    // A round trip that asks for three frames at 60 and a 150 ms stall every 3 s: once a drop to three has brought the
    // waits back, the delay stays at four instead of going up and down at each stall (nine changes before).
    void JitterKeepsDelay()
    {
        const auto run = PlayOver("delay=25,jitter=3,burst=3000:150:100", 1500);
        fprintf(stderr, "jitter: %llu/%llu delay changes\n", static_cast<unsigned long long>(run.delayChanges[0]),
            static_cast<unsigned long long>(run.delayChanges[1]));
        Check(run.delay[0] <= 5 && run.delay[1] <= 5, "the stalls add one frame, not more");
        Check(run.delayChanges[0] <= 5 && run.delayChanges[1] <= 5, "the delay does not keep going up and down");
    }

    // The side that runs ahead slows a little every 30 frames; the pads both games read stay the same.
    void BalancedAdvantage()
    {
        using namespace netplay;
        Link link;
        const auto configure = [&](bool host) {
            auto config = Config(host);
            config.delay = 4;
            config.timeoutMs = 100000;
            config.balanceAdvantage = true;
            return config;
        };
        Session host(configure(true), std::make_unique<Wire>(link, 0));
        Session guest(configure(false), std::make_unique<Wire>(link, 1));
        Check(host.WaitReady() && guest.WaitReady(), "ready before the balance");
        constexpr uint64_t Frames = 240;
        std::vector<std::pair<uint16_t, uint16_t>> seen[2];
        const auto play = [&](Session& session, size_t seat, int frameMs) {
            seen[seat].resize(Frames);
            InputFrame pads;
            for (uint64_t frame = 0; frame < Frames; ++frame)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(frameMs));
                Check(session.Exchange(frame, Pad(frame, seat), pads), "balanced exchange");
                seen[seat][frame] = { pads[0].state.buttons, pads[1].state.buttons };
            }
        };
        // The host's frames are quicker: it keeps running into the delay's edge, ahead, until the balance slows it.
        std::jthread a([&] { play(host, 0, 2); });
        play(guest, 1, 9);
        a.join();
        Check(seen[0] == seen[1], "both games read the same pads while one slows");
        Check(host.Stats().balanceSlows > guest.Stats().balanceSlows, "the side ahead is the one that slows");
        host.Stop();
        guest.Stop();
    }

    // A peer that answers but does not advance (a long load on a slower PC) is not a lost connection and ends nothing.
    void SlowPeer()
    {
        using namespace netplay;
        Link link;
        std::atomic<uint64_t> time{ 0 };
        const auto configure = [&](bool host) {
            auto config = Config(host);
            config.now = [&] { return time.load(); };
            config.delay = 2;
            config.timeoutMs = 5000;
            config.askBeforeEnding = true;
            return config;
        };
        Session host(configure(true), std::make_unique<Wire>(link, 0));
        Session guest(configure(false), std::make_unique<Wire>(link, 1));
        Check(host.WaitReady() && guest.WaitReady(), "ready before the slow peer");
        std::jthread clock([&](const std::stop_token& stop) {
            while (!stop.stop_requested())
            {
                time.fetch_add(50);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        InputFrame pads;
        // The guest never sends frame 2 and on: the host waits through many timeouts, with pings answered meanwhile.
        std::jthread waiting([&] {
            for (uint64_t frame = 0; frame < 10 && host.Failure().reason == EndReason::None; ++frame)
                host.Exchange(frame, Pad(frame, 0), pads);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        const auto stats = host.Stats();
        Check(host.Failure().reason == EndReason::None && stats.waiting && !stats.connectionLost,
            "a peer that answers but does not advance is waited for, not lost");
        host.ContinueAlone();
        Check(host.Failure().reason == EndReason::Timeout, "the waiting player may continue alone");
        clock.request_stop();
        guest.Stop();
    }

    // A game held below its frame rate names the PC that holds it: the side that barely waits is the slow one, the side
    // that waits most of the time on a clean link sees the other one; a load, the network or a near pace names nobody.
    void PaceVerdict()
    {
        using namespace netplay;
        using Frames = std::array<uint64_t, 3>;
        Check(JudgePace(Frames{ 6, 6, 6 }, 30, 30, true) == SlowPc::ThisPc, "a slow game that barely waits is this PC");
        Check(JudgePace(Frames{ 6, 6, 6 }, 2700, 30, true) == SlowPc::OtherPc,
            "a slow game that waits on a clean link is the other PC");
        Check(JudgePace(Frames{ 6, 6, 6 }, 2700, 30, false) == SlowPc::None, "waits on a poor link name nobody");
        Check(JudgePace(Frames{ 6, 6, 6 }, 1200, 30, true) == SlowPc::None, "a middling wait names nobody");
        Check(JudgePace(Frames{ 0, 6, 6 }, 30, 30, true) == SlowPc::None, "a second without a frame is a load");
        Check(JudgePace(Frames{ 24, 24, 24 }, 0, 30, true) == SlowPc::None, "80 % of the frame rate is not slow");
        Check(JudgePace(Frames{ 23, 24, 24 }, 0, 30, true) == SlowPc::ThisPc, "under 80 % is slow");
        Check(JudgePace(Frames{ 40, 40, 40 }, 0, 60, true) == SlowPc::ThisPc, "the session's own frame rate counts");

        SteadyPace named;
        Check(!named.Next(SlowPc::ThisPc, SlowPc::OtherPc) && !named.Next(SlowPc::ThisPc, SlowPc::OtherPc) &&
                  named.Next(SlowPc::ThisPc, SlowPc::OtherPc) && named.shown == SlowPc::ThisPc,
            "a PC is named after three checks in a row on which both sides agree");
        Check(!named.Next(SlowPc::None, SlowPc::OtherPc) && named.shown == SlowPc::ThisPc,
            "one check of nobody keeps the name");
        SteadyPace other;
        for (int i = 0; i < 3; ++i)
            other.Next(SlowPc::OtherPc, SlowPc::ThisPc);
        Check(other.shown == SlowPc::OtherPc, "the side that waits names the other once it agrees");
        SteadyPace both, waiting, edge;
        bool changed = false;
        for (int i = 0; i < 10; ++i)
        {
            changed = both.Next(SlowPc::ThisPc, SlowPc::ThisPc) || changed;
            changed = waiting.Next(i % 2 ? SlowPc::OtherPc : SlowPc::None, SlowPc::None) || changed;
            changed = waiting.Next(SlowPc::None, i % 2 ? SlowPc::OtherPc : SlowPc::None) || changed;
            // A real session's checks: 21 % of waits, nobody; 19 %, this PC; and so on.
            changed = edge.Next(i % 2 ? SlowPc::ThisPc : SlowPc::None, SlowPc::OtherPc) || changed;
        }
        Check(!changed, "two slow PCs, a side that only waits, or a pace on the edge name nobody");
        // The faster PC of a real session waited 31 to 51 % of the time: nobody, or the other PC, from one second to
        // the next. The slow side's own check still names it, on both sides, once and for good.
        SteadyPace slowSide, fastSide, slowAlone, fastAlone;
        unsigned slowChanges = 0, fastChanges = 0;
        for (int i = 0; i < 20; ++i)
        {
            const SlowPc flapping = i % 2 ? SlowPc::OtherPc : SlowPc::None;
            slowChanges += slowSide.Next(SlowPc::ThisPc, flapping);
            fastChanges += fastSide.Next(flapping, SlowPc::ThisPc);
            slowAlone.Next(SlowPc::ThisPc, SlowPc::None);
            fastAlone.Next(SlowPc::None, SlowPc::ThisPc);
        }
        Check(
            slowSide.shown == SlowPc::ThisPc && slowChanges == 1, "a flapping faster side does not hide the slow one");
        Check(fastSide.shown == SlowPc::OtherPc && fastChanges == 1, "the faster side names the slow one, steadily");
        Check(slowAlone.shown == SlowPc::ThisPc && fastAlone.shown == SlowPc::OtherPc,
            "a faster side that waits a third of the time still names the slow one");

        Link link;
        // Five virtual milliseconds a real one: a round trip of a few real milliseconds stays under the slow link's mark.
        std::atomic<uint64_t> time{ 10000 };
        std::atomic<bool> loading{ false };
        const auto configure = [&](bool host) {
            auto config = Config(host);
            config.now = [&] { return time.load(); };
            config.timeoutMs = 100000;
            if (host)
                config.loading = [&] { return loading.load(); };
            return config;
        };
        Session host(configure(true), std::make_unique<Wire>(link, 0));
        Session guest(configure(false), std::make_unique<Wire>(link, 1));
        Check(host.WaitReady() && guest.WaitReady(), "ready before the pace");
        std::jthread clock([&](const std::stop_token& stop) {
            while (!stop.stop_requested())
            {
                time.fetch_add(5);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        std::atomic<bool> slow{ true }, slowGuest{ false }, stop{ false };
        const auto play = [&](Session& session, size_t seat) {
            InputFrame pads;
            // The host's frames take 200 virtual ms (5 FPS of 30); the guest's take none and wait for the host's.
            for (uint64_t frame = 0; !stop && session.Exchange(frame, Pad(frame, seat), pads); ++frame)
                if (seat == 0 ? slow.load() : slowGuest.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(40));
        };
        std::jthread a([&] { play(host, 0); });
        std::jthread b([&] { play(guest, 1); });
        const auto until = [&](SlowPc hostSees, SlowPc guestSees) {
            for (unsigned i = 0; i < 5000; ++i)
            {
                if (host.Stats().slowPc == hostSees && guest.Stats().slowPc == guestSees)
                    return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return false;
        };
        // About 25 virtual seconds without a PC named on either side.
        const auto nobody = [&] {
            for (unsigned i = 0; i < 5000; ++i)
            {
                if (host.Stats().slowPc != SlowPc::None || guest.Stats().slowPc != SlowPc::None)
                    return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return true;
        };
        Check(until(SlowPc::ThisPc, SlowPc::OtherPc), "the slow side names itself, the other side names it");
        slow = false;
        Check(until(SlowPc::None, SlowPc::None), "back to full speed, nobody is named");
        slow = slowGuest = true;
        Check(nobody(), "two equally slow PCs name nobody");
        slowGuest = false;
        loading = true;
        Check(nobody(), "a slow load names nobody");
        stop = true;
        host.Stop();
        guest.Stop();
    }

    void RemoteDeparture()
    {
        using namespace netplay;
        for (bool hosting : { true, false })
            for (auto reason : { EndReason::Quit, EndReason::Transport })
            {
                Link link;
                Session survivor(Config(hosting), std::make_unique<Wire>(link, 0));
                Session leaver(Config(!hosting), std::make_unique<Wire>(link, 1));
                Check(survivor.WaitReady() && leaver.WaitReady(), "ready before remote departure");
                if (reason == EndReason::Quit)
                    leaver.Stop();
                else
                    link.healthy[0] = false;
                for (unsigned wait = 0; wait < 1000 && survivor.Failure().reason == EndReason::None; ++wait)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                Check(!survivor.WaitReady() && survivor.Failure().reason == reason, "network session ended");
                for (uint64_t frame = 0; frame < 90; ++frame)
                {
                    InputFrame pads;
                    FrameEvents events;
                    events.players[0].count = 1;
                    Check(survivor.Exchange(frame, Pad(frame, 0), pads, &events), "survivor keeps advancing frames");
                    const auto seat = hosting ? 0u : 1u;
                    Check(pads[seat].connected && pads[seat].state.buttons == Pad(frame, 0).state.buttons &&
                              !pads[1 - seat].connected && EncodeFrame({ pads[1 - seat] }) == EncodeFrame({}),
                        "survivor retains seat; departed pad neutral and disconnected");
                    Check(
                        events.players[0].count == 0 && events.players[1].count == 0, "pending peer events discarded");
                }
            }
    }

    void Bursts()
    {
        using namespace netplay;
        Link link;
        link.chaos = true;
        auto host = Config(true), join = Config(false);
        host.delay = 8;
        host.timeoutMs = join.timeoutMs = 10000;
        host.sendPaceUs = join.sendPaceUs = TightLoopPaceUs;
        std::array<std::array<bool, 4>, 2> known{};
        const auto prepare = [&](size_t receiver, const PortalEvent& event) {
            if (!event.figure)
                return true;
            const size_t id = size_t(event.figure - 1);
            Check(
                id < 4 && event.hasDump == !known[receiver][id], "first reference carries the stand-in dump only once");
            known[receiver][id] = true;
            return true;
        };
        host.prepareEvent = [&](bool, const PortalEvent& event) { return prepare(0, event); };
        join.prepareEvent = [&](bool, const PortalEvent& event) { return prepare(1, event); };
        auto first = std::make_unique<Session>(host, std::make_unique<Wire>(link, 0));
        auto second = std::make_unique<Session>(join, std::make_unique<Wire>(link, 1));
        const auto play = [&](Session& session, size_t player) {
            Check(session.WaitReady(), "burst session ready");
            std::array<PortalEvent, MaxFrameEvents + 1> pending{};
            pending.back().last = true;
            Check(!session.QueueEvents(pending), "oversized pending batch refused");
            for (uint64_t frame = 0; frame < 88; ++frame)
            {
                for (size_t index = 0; index < MaxFrameEvents; ++index)
                {
                    auto& event = pending[index];
                    event.slot = uint8_t(player);
                    event.figure = index % 2 ? 0 : 1 + frame % 4;
                    event.hasDump = frame < 4 && index == 0;
                    event.dump.fill(uint8_t(frame % 4));
                    event.last = index % 4 == 3;
                }
                if (frame < 80)
                    Check(session.QueueEvents(std::span(pending).first(MaxFrameEvents)),
                        "queue compound replacements and removals");
                InputFrame pads;
                FrameEvents events;
                Check(session.Exchange(frame, Pad(frame, player), pads, &events),
                    "exchange event burst across ring wrap");
                for (size_t owner = 0; owner < 2; ++owner)
                {
                    const auto& received = events.players[owner];
                    Check(received.count == (frame < 8 ? 0 : MaxFrameEvents), "complete burst waits for its frame");
                    for (size_t index = 0; index < received.count; ++index)
                    {
                        const auto& event = received.events[index];
                        Check(event.sequence == (frame - 8) * MaxFrameEvents + index + 1 && event.slot == owner &&
                                  event.frame == frame && event.last == (index % 4 == 3) &&
                                  event.figure == (index % 2 ? 0 : 1 + (frame - 8) % 4),
                            "burst order, transaction boundary, removals and references preserved");
                    }
                }
            }
        };
        std::thread a([&] { play(*first, 0); });
        std::thread b([&] { play(*second, 1); });
        a.join();
        b.join();
    }

    void Refusals()
    {
        using namespace netplay;
        const auto refuse = [](const auto& change, EndReason reason) {
            Link link;
            auto config = Config(false);
            change(config.hello);
            Session first(Config(true), std::make_unique<Wire>(link, 0));
            Session second(config, std::make_unique<Wire>(link, 1));
            Check(!first.WaitReady() && !second.WaitReady(), "both peers refuse a mismatch");
            Check(first.Failure().reason == reason && second.Failure().reason == reason, "same refusal reason");
        };
        refuse([](Hello& h) { ++h.protocol; }, EndReason::Protocol);
        refuse([](Hello& h) { h.game[0] ^= 1; }, EndReason::Game);
        refuse([](Hello& h) { h.image[0] = 'c'; }, EndReason::Image);
        refuse([](Hello& h) { h.runtime[0] ^= 1; }, EndReason::Runtime);
        refuse([](Hello& h) { h.platform[0] ^= 1; }, EndReason::Platform);
        refuse([](Hello& h) { h.fps = 60; }, EndReason::Fps);
        {
            // Another password: the host answers each hello it cannot authenticate, the joiner says so long before
            // its timeout, and the host's room stays open for the right player.
            Link link;
            auto config = Config(false);
            config.password = "another";
            config.timeoutMs = 60000;
            auto hostConfig = Config(true);
            hostConfig.timeoutMs = 60000;
            Session host(hostConfig, std::make_unique<Wire>(link, 0));
            Session joiner(config, std::make_unique<Wire>(link, 1));
            const auto start = std::chrono::steady_clock::now();
            Check(!joiner.WaitReady() && joiner.Failure().reason == EndReason::Password, "a wrong password is told");
            Check(std::chrono::steady_clock::now() - start < std::chrono::seconds(5), "without waiting the timeout");
            Check(host.Failure().reason == EndReason::None && host.Stats().rejected > 0, "the host keeps waiting");
        }
    }
    void TimeoutAndQuit()
    {
        using namespace netplay;
        {
            Link link;
            auto config = Config(true);
            std::atomic<uint64_t> time{ 0 };
            config.now = [&] { return time.load(); };
            config.timeoutMs = 15000;
            Session first(config, std::make_unique<Wire>(link, 0));
            Session second(Config(false), std::make_unique<Wire>(link, 1));
            Check(first.WaitReady() && second.WaitReady(), "ready before silence");
            {
                std::lock_guard lock(link.mutex);
                link.silent = true;
                link.queues = {};
            }
            std::jthread advance([&](const std::stop_token& stop) {
                while (!stop.stop_requested())
                {
                    time.fetch_add(1000);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            });
            InputFrame pads;
            uint64_t frame = 0;
            while (first.Failure().reason == EndReason::None && frame < 1000)
                Check(first.Exchange(frame++, Pad(0, 0), pads), "timeout keeps exchanging neutral remote input");
            Check(first.Exchange(frame, Pad(123, 0), pads) && pads[0].state.buttons == Pad(123, 0).state.buttons &&
                      !pads[1].connected && pads[1].state.buttons == 0,
                "timeout retains local pad and disconnects peer");
            Check(first.Failure().reason == EndReason::Timeout, "silent established peer ends after virtual timeout");
        }
        {
            Link link;
            link.queues[0].push_back({});
            netplay::Datagram malformed{};
            malformed.size = 3;
            link.queues[0].push_back(malformed);
            std::atomic<bool> ended{ false };
            Session* observer = nullptr;
            auto config = Config(false);
            config.ended = [&](const SessionFailure& failure) {
                Check(observer && failure.reason == EndReason::Quit && observer->Failure().reason == EndReason::Quit,
                    "end notification runs outside the session lock");
                ended = true;
            };
            Session first(Config(true), std::make_unique<Wire>(link, 0));
            Session second(config, std::make_unique<Wire>(link, 1));
            observer = &second;
            Check(first.WaitReady() && second.WaitReady(), "ready before quit");
            Check(first.Dropped() == 2, "zero-length and malformed transport datagrams counted");
            first.Stop();
            Check(!second.WaitReady() && second.Failure().reason == EndReason::Quit, "quit reaches the peer");
            Check(!first.Failure().fromPeer && second.Failure().fromPeer && second.Failure().established,
                "the log can say which player left");
            for (unsigned i = 0; i < 1000 && !ended; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Check(ended, "end notification reaches the host without another frame");
        }
    }
    // A repair at the late check: both games hold 8 frames after the checkpoint, and the guest must keep acknowledging
    // the commit until the host is past that frame, though the host's inputs already reach beyond it.
    void LateRepair(bool chaos)
    {
        using namespace netplay;
        Link link;
        link.chaos = chaos;
        Blocks hostBlocks(80), guestBlocks = hostBlocks;
        auto host = Config(true), guest = Config(false);
        std::atomic<uint64_t> time{ 2000 };
        host.now = guest.now = [&] { return time.load(); };
        host.timeoutMs = guest.timeoutMs = 100000;
        host.blocks = &hostBlocks;
        guest.blocks = &guestBlocks;
        Session first(host, std::make_unique<Wire>(link, 0));
        Session second(guest, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "late repair: ready");
        const auto advance = [&](Session& session, size_t seat, uint64_t from, uint64_t to) {
            InputFrame pads;
            for (uint64_t f = from; f < to; ++f)
                Check(session.Exchange(f, Pad(f, seat), pads), "late repair: frames advance");
        };
        const auto both = [&](auto&& step) {
            std::thread a([&] { step(first, 0); });
            std::thread b([&] { step(second, 1); });
            a.join();
            b.join();
        };
        both([&](Session& session, size_t seat) { advance(session, seat, 0, 30); });
        guestBlocks.bytes[3][0] ^= 0x80;
        const uint64_t hashes[2] = { hostBlocks.TotalHash(), guestBlocks.TotalHash() };
        std::array<bool, 2> repaired{}, checked{};
        both([&](Session& session, size_t seat) {
            Check(session.PostHash(30, hashes[seat]), "late repair: posted");
            advance(session, seat, 30, 38);
            bool done = false;
            checked[seat] = session.CheckPostedHash(30, done);
            repaired[seat] = done;
        });
        Check(checked[0] && checked[1] && repaired[0] && repaired[1], "late repair: both repaired at the late check");
        Check(hostBlocks.bytes == guestBlocks.bytes, "late repair: the guest's block put back");
        both([&](Session& session, size_t seat) {
            advance(session, seat, 38, 60);
            Check(session.CheckHash(60, seat == 0 ? hostBlocks.TotalHash() : guestBlocks.TotalHash()),
                "late repair: in sync after it");
        });
        Check(first.Failure().reason == EndReason::None && second.Failure().reason == EndReason::None,
            "late repair: the session goes on");
    }
    // A checkpoint posted at its frame and compared 8 frames later: both games play those frames without waiting for
    // the other's hash, an equal one counts as a good check, an unequal one ends the session there (no block source).
    void LateCheck(bool differ)
    {
        Link link;
        link.chaos = true;
        netplay::Session first(Config(true), std::make_unique<Wire>(link, 0));
        netplay::Session second(Config(false), std::make_unique<Wire>(link, 1));
        std::array<uint64_t, 2> stopped{};
        const auto play = [&](netplay::Session& session, size_t seat) {
            Check(session.WaitReady(), "late check: ready");
            uint64_t posted = 0;
            for (uint64_t frame = 0; frame < 150; ++frame)
            {
                netplay::InputFrame pads{};
                Check(session.Exchange(frame, Pad(frame, seat), pads), "late check: exchange");
                const uint64_t next = frame + 1;
                if (next % 30 == 0)
                {
                    Check(session.PostHash(next, differ && seat == 1 && next == 60 ? 7 : next), "hash posted");
                    posted = next;
                }
                else if (next % 30 == 8 && posted)
                {
                    bool repaired = true;
                    if (!session.CheckPostedHash(std::exchange(posted, 0), repaired))
                    {
                        stopped[seat] = next;
                        Check(session.Failure().reason == netplay::EndReason::Desync && session.Failure().frame == 60,
                            "a late difference ends at its checkpoint's frame");
                        return;
                    }
                    Check(!repaired, "an equal hash needs no repair");
                }
            }
        };
        std::thread a([&] { play(first, 0); });
        std::thread b([&] { play(second, 1); });
        a.join();
        b.join();
        if (differ)
            Check(stopped[0] == 68 && stopped[1] == 68, "both stop at the late check of frame 60");
        else
            Check(first.Stats().goodChecks == 4 && second.Stats().goodChecks == 4, "every late check is good");
    }
    // A peer that knows the room's password passes every tag: only the session's own checks keep its events and
    // frames from breaking the game.
    void ForgedPackets()
    {
        using namespace netplay;
        const auto password = PasswordKey("room");
        const auto hostHello = Config(true).hello;
        const auto key = SessionKey(password, hostHello.nonce, Config(false).hello.nonce);
        using Sender = std::function<void(Packet)>;
        const auto refused = [&](const char* what, const std::function<void(const Sender&, Session&)>& attack) {
            Link link;
            auto config = Config(false);
            config.prepareEvent = [](bool, const PortalEvent& event) { return event.figure != 666; };
            Session guest(config, std::make_unique<Wire>(link, 1));
            uint64_t sequence = 0;
            const Sender send = [&](Packet packet) {
                packet.sequence = ++sequence;
                const bool hello = packet.type == PacketType::Hello;
                Datagram bytes;
                Check(EncodePacket(packet, hello ? HelloKey(password, packet.hello) : key, bytes,
                          hello ? Cipher::None : Cipher::FromHost),
                    "a forged packet encodes");
                std::lock_guard lock(link.mutex);
                link.queues[1].push_back(bytes);
            };
            Packet hello;
            hello.hello = hostHello;
            send(hello);
            Packet ready;
            ready.type = PacketType::Ready;
            ready.value = 4;
            send(ready);
            Check(guest.WaitReady(), "the forged host's session is ready");
            attack(send, guest);
            for (unsigned wait = 0; wait < 1000 && guest.Failure().reason == EndReason::None; ++wait)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Check(guest.Failure().reason == EndReason::Invalid, what);
        };
        const auto event = [](uint64_t sequence, uint64_t frame, uint8_t slot = 0, bool last = true) {
            Packet packet;
            packet.type = PacketType::Event;
            packet.event.sequence = sequence;
            packet.event.frame = frame;
            packet.event.slot = slot;
            packet.event.figure = 1;
            packet.event.last = last;
            return packet;
        };
        // Frames from 4 (the delay) on, each with the sequence of the last event due at it.
        const auto frames = [](std::initializer_list<uint64_t> events) {
            Packet packet;
            packet.type = PacketType::Frames;
            for (const auto end : events)
            {
                packet.pads[packet.count] = { uint64_t(4 + packet.count), {}, end };
                ++packet.count;
            }
            return packet;
        };
        const auto playTo = [](Session& guest, uint64_t last) {
            InputFrame pads;
            for (uint64_t frame = 0; frame < last; ++frame)
                Check(guest.Exchange(frame, Pad(frame, 1), pads), "frames before the forged one play");
            Check(!guest.Exchange(last, Pad(last, 1), pads), "the forged frame stops the session");
        };
        refused("an event in the other player's seat", [&](const Sender& send, Session&) { send(event(1, 0, 1)); });
        refused("an event past the frame window", [&](const Sender& send, Session&) { send(event(1, 32)); });
        refused("an event the game refuses", [&](const Sender& send, Session&) {
            auto packet = event(1, 0);
            packet.event.figure = 666;
            send(packet);
        });
        refused("more events ahead than the history holds", [&](const Sender& send, Session&) {
            for (uint64_t sequence = 1; sequence <= 513; ++sequence)
                send(event(sequence, 0));
        });
        refused("more events on a frame than a batch holds", [&](const Sender& send, Session& guest) {
            for (uint64_t sequence = 1; sequence <= MaxFrameEvents + 1; ++sequence)
                send(event(sequence, 4, 0, sequence == MaxFrameEvents + 1));
            send(frames({ MaxFrameEvents + 1 }));
            playTo(guest, 4);
        });
        refused("a frame whose events go backwards", [&](const Sender& send, Session& guest) {
            send(event(1, 4));
            send(frames({ 1, 0 }));
            playTo(guest, 5);
        });
        refused("an event on another frame than its frame's", [&](const Sender& send, Session& guest) {
            send(event(1, 5));
            send(frames({ 1 }));
            playTo(guest, 4);
        });
        refused("a frame's last event without its end mark", [&](const Sender& send, Session& guest) {
            send(event(1, 4, 0, false));
            send(frames({ 1 }));
            playTo(guest, 4);
        });
    }
    // The host follows a guest whose address changed, but a replayed or forged datagram from elsewhere must not move
    // the host's traffic there.
    void PeerMoves()
    {
        using namespace netplay;
        std::string error;
        auto listener = OpenUdp("", 0, true, error);
        if (!listener)
        {
            fprintf(stderr, "SKIP peer moves: %s\n", error.c_str());
            return;
        }
        auto first = OpenUdp("127.0.0.1", listener->Port(), false, error);
        auto second = OpenUdp("127.0.0.1", listener->Port(), false, error);
        Check(first && second, "two sender sockets");
        const auto password = PasswordKey("room");
        const auto guestHello = Config(false).hello;
        const auto key = SessionKey(password, Config(true).hello.nonce, guestHello.nonce);
        Session host(Config(true), std::move(listener));
        uint64_t sequence = 0;
        const auto seal = [&](PacketType type) {
            Packet packet;
            packet.type = type;
            packet.sequence = ++sequence;
            packet.hello = guestHello;
            const bool hello = type == PacketType::Hello;
            Datagram bytes;
            Check(EncodePacket(packet, hello ? HelloKey(password, guestHello) : key, bytes,
                      hello ? Cipher::None : Cipher::FromGuest),
                "a guest packet encodes");
            return bytes;
        };
        // Until it is ready the host pings its peer every loop: the socket that hears it is the peer.
        const auto heard = [&](Transport& socket, bool pong = false) {
            size_t count = 0;
            Datagram bytes;
            for (size_t size; (size = socket.Receive(bytes.bytes)) != Transport::NoDatagram;)
            {
                Packet packet;
                uint64_t dropped = 0;
                bytes.size = uint16_t(std::min(size, bytes.bytes.size()));
                count += !pong || (DecodePacket(bytes.View(), key, packet, dropped, nullptr, Cipher::FromHost) &&
                                      packet.type == PacketType::Pong);
            }
            return count;
        };
        const auto until = [](const std::function<bool()>& done) {
            for (unsigned wait = 0; wait < 1000; ++wait)
            {
                if (done())
                    return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return false;
        };
        const auto quiet = [&](Transport& socket) {
            heard(socket);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            return heard(socket) == 0;
        };
        first->Send(seal(PacketType::Hello).View());
        const auto ping = seal(PacketType::Ping);
        first->Send(ping.View());
        Check(until([&] { return heard(*first, true) > 0; }), "the first address is the peer");
        const uint64_t dropped = host.Dropped();
        second->Send(ping.View());
        auto forged = seal(PacketType::Ping);
        forged.bytes[forged.size - 1] ^= 1;
        second->Send(forged.View());
        Check(until([&] { return host.Dropped() >= dropped + 2; }), "the replay and the forgery are dropped");
        Check(quiet(*second) && heard(*first) > 0, "a replay or a forgery from another address leaves the peer");
        second->Send(seal(PacketType::Ping).View());
        Check(until([&] { return heard(*second) > 0; }), "a new authenticated packet moves the peer");
        Check(quiet(*first), "the old address hears nothing more");
    }
    // The host's failed repair named a checkpoint the guest has already passed: that checkpoint never comes again, so
    // the guest ends at once as a desync, with the host's hashes.
    void PastCheckpointDesync()
    {
        using namespace netplay;
        Link link;
        const auto host = Config(true), guest = Config(false);
        Session first(host, std::make_unique<Wire>(link, 0));
        Session second(guest, std::make_unique<Wire>(link, 1));
        Check(first.WaitReady() && second.WaitReady(), "past checkpoint: ready");
        const auto play = [&](Session& session, size_t seat) {
            InputFrame pads;
            for (uint64_t frame = 0; frame < 60; ++frame)
            {
                Check(session.Exchange(frame, Pad(frame, seat), pads), "past checkpoint: exchange");
                if ((frame + 1) % 30 == 0)
                    Check(session.CheckHash(frame + 1, frame + 1), "past checkpoint: in sync");
            }
        };
        std::thread a([&] { play(first, 0); });
        std::thread b([&] { play(second, 1); });
        a.join();
        b.join();
        Packet end;
        end.type = PacketType::End;
        end.sequence = uint64_t(1) << 20;
        end.reason = EndReason::Desync;
        end.hashFrame = 30;
        end.hash = 0x1111;
        end.value = 0x2222;
        Datagram bytes;
        Check(EncodePacket(end, SessionKey(PasswordKey(host.password), host.hello.nonce, guest.hello.nonce), bytes,
                  Cipher::FromHost),
            "past checkpoint: end encoded");
        {
            std::lock_guard lock(link.mutex);
            link.queues[1].push_back(bytes);
        }
        for (unsigned wait = 0; wait < 2000 && second.Failure().reason == EndReason::None; ++wait)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const auto failure = second.Failure();
        Check(failure.reason == EndReason::Desync && failure.frame == 30 && failure.localHash == 0x2222 &&
                  failure.remoteHash == 0x1111,
            "a desync at a checkpoint already passed ends the guest at once");
    }
    // Repair data goes only to a repair under way, and a burst of requests gets at most four windows a loop: a peer
    // asking again and again cannot make this game send its blocks without end.
    void RepairAnswers()
    {
        using namespace netplay;
        const auto run = [](bool finish) {
            Link link;
            Blocks hostBlocks(80), guestBlocks = hostBlocks;
            for (size_t i = 0; i < 64; ++i)
            {
                hostBlocks.bytes[i].resize(65536, uint8_t(i));
                guestBlocks.bytes[i] = hostBlocks.bytes[i];
                guestBlocks.bytes[i][0] ^= 0x80;
            }
            auto host = Config(true), guest = Config(false);
            std::atomic<uint64_t> time{ 2000 };
            host.now = guest.now = [&] { return time.load(); };
            host.timeoutMs = guest.timeoutMs = 100000;
            host.blocks = &hostBlocks;
            guest.blocks = &guestBlocks;
            Session first(host, std::make_unique<Wire>(link, 0));
            Session second(guest, std::make_unique<Wire>(link, 1));
            Check(first.WaitReady() && second.WaitReady(), "repair answers: ready");
            const uint64_t hashes[2] = { hostBlocks.TotalHash(), guestBlocks.TotalHash() };
            std::array<bool, 2> repaired{};
            const auto check = [&](Session& session, size_t seat) {
                InputFrame pads;
                for (uint64_t f = 0; f < 30; ++f)
                    Check(session.Exchange(f, Pad(f, seat), pads), "repair answers: frames advance");
                repaired[seat] = session.CheckHash(30, hashes[seat]);
            };
            std::thread a([&] { check(first, 0); });
            std::thread b([&] { check(second, 1); });
            if (!finish)
            {
                // The host has the list and has started sending data: from now on only the requests below reach it.
                for (bool started = false; !started; std::this_thread::sleep_for(std::chrono::milliseconds(1)))
                {
                    std::lock_guard lock(link.mutex);
                    started = link.muted[1] = link.dataChunks > 0;
                }
            }
            else
            {
                a.join();
                b.join();
                Check(repaired[0] && repaired[1], "repair answers: repaired");
                std::lock_guard lock(link.mutex);
                link.muted[1] = true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            uint64_t before = 0;
            {
                std::lock_guard lock(link.mutex);
                Check(link.dataChunks > 0, "repair answers: data sent");
                before = link.dataChunks;
                const auto key = SessionKey(PasswordKey(host.password), host.hello.nonce, guest.hello.nonce);
                for (uint32_t i = 0; i < 64; ++i)
                {
                    Packet request;
                    request.type = PacketType::BlockRequest;
                    request.sequence = (uint64_t(1) << 20) + i;
                    request.hashFrame = 30;
                    request.stream = RepairStream::Data;
                    request.chunk.index = i * 64;
                    request.value = UINT64_MAX;
                    Datagram bytes;
                    Check(EncodePacket(request, key, bytes, Cipher::FromGuest), "repair answers: request encoded");
                    link.queues[0].push_back(bytes);
                }
            }
            // Read within 2 s (a sanitizer build is several times slower), then 100 ms for the answers.
            for (int waited = 0; waited < 2000; waited += 10)
            {
                if (std::lock_guard lock(link.mutex); link.queues[0].empty())
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            uint64_t sent = 0;
            {
                std::lock_guard lock(link.mutex);
                Check(link.queues[0].empty(), "repair answers: requests read");
                sent = link.dataChunks - before;
            }
            if (finish)
                Check(sent == 0, "no repair data once the repair is over");
            else
            {
                Check(sent > 0 && sent <= 256, "a burst of requests gets at most four windows of chunks");
                time += 5001; // the stalled repair ends both games
                a.join();
                b.join();
            }
        };
        run(true);
        run(false);
    }
}

// A player leaves while the network is down: every end the session sends right away is lost. Until it closes it
// answers the other game with the end, so that one ends as a quit once the network is back, not as a lost
// connection.
void LeaveDuringDrop()
{
    using namespace netplay;
    Link link;
    const auto configure = [&](bool host) {
        auto config = Config(host);
        config.delay = 2;
        config.timeoutMs = 60000;
        config.askBeforeEnding = true;
        return config;
    };
    Session host(configure(true), std::make_unique<Wire>(link, 0));
    Session guest(configure(false), std::make_unique<Wire>(link, 1));
    Check(host.WaitReady() && guest.WaitReady(), "ready before leaving");
    std::atomic<bool> stop{ false };
    std::jthread play([&] {
        InputFrame pads;
        for (uint64_t frame = 0; !stop && guest.Exchange(frame, ::Pad(frame, 1), pads); ++frame)
            std::this_thread::sleep_for(std::chrono::microseconds(200));
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    {
        std::lock_guard lock(link.mutex);
        link.silent = true;
    }
    host.Stop();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Check(guest.Failure().reason == EndReason::None, "the ends sent during the drop are lost");
    {
        std::lock_guard lock(link.mutex);
        link.silent = false;
    }
    for (unsigned i = 0; i < 2000 && guest.Failure().reason == EndReason::None; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Check(guest.Failure().reason == EndReason::Quit, "once the network is back the other game ends as a quit");
    stop = true;
    guest.Stop();
}

int main()
{
#ifdef _WIN32
    // As PlatformInit does: the session's 2 ms loop and the test's sleeps run at the game's pace. A process without a
    // visible window otherwise loses the 1 ms timer on Windows 11, and the timed tests see 15.6 ms ticks.
    timeBeginPeriod(1);
#ifndef PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
#define PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION 0x4
#endif
    PROCESS_POWER_THROTTLING_STATE throttling{};
    throttling.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    throttling.ControlMask =
        PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
    throttling.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttling, sizeof(throttling));
#endif
    using namespace netplay;
    PaceVerdict();
    LateCheck(false);
    LateCheck(true);
    LateRepair(false);
    LateRepair(true);
    Repair(false);
    Repair(true);
    Repair(true, 64);
    Repair(false, 1, true);
    Repair(false, 65);
    Repair(false, 1, false, true);
    Repair(false, 1, false, false, 3);
    Repair(false, 1, false, false, 3, true);
    Repair(false, 64, false, false, 1, false, true);
    Repair(false, 2, false, false, 1, false, false, true);
    UnrepairableDesync(true, false);
    UnrepairableDesync(true, true);
    UnrepairableDesync(false, true);
    ForgedRepairs();
    std::string endpointHost;
    uint16_t port = 0;
    for (const auto text : { "127.0.0.1:47640", "[::1]:47640", "localhost:47640" })
        Check(ParseEndpoint(text, endpointHost, port) && port == 47640, "IPv4, bracketed IPv6 and DNS endpoints");
    for (const auto text : { "", ":123", "::1:123", "[::1]", "host:0", "host:65536", "host:+2", "host:12x" })
        Check(!ParseEndpoint(text, endpointHost, port), "invalid endpoint refused");
    OnlineMenuAndStats();
    JoinerWaitsForHost();
    Reconnection(false);
    Reconnection(true);
    LeaveDuringDrop();
    AdaptiveDelay();
    LongRoundTrip();
    SlowRoundTrip();
    SlowUplink();
    LossSpikes();
    JitterKeepsDelay();
    BalancedAdvantage();
    SlowPeer();
    RemoteDeparture();
    RoundTrips();
    Bursts();
    Refusals();
    TimeoutAndQuit();
    for (bool chaos : { false, true })
        for (bool desync : { false, true })
        {
            Link link;
            link.chaos = chaos;
            Run(std::make_unique<Wire>(link, 0), std::make_unique<Wire>(link, 1), desync);
        }
    for (uint32_t delay = 1; delay <= MaxInputDelay; ++delay)
    {
        Link link;
        link.chaos = true;
        Run(std::make_unique<Wire>(link, 0), std::make_unique<Wire>(link, 1), false, delay);
    }
    {
        Link link;
        auto config = Config(true);
        std::atomic<uint64_t> time{ 0 };
        config.now = [&] { return time.load(); };
        Session session(config, std::make_unique<Wire>(link, 0));
        time = 16000;
        Check(!session.WaitReady() && session.Failure().reason == EndReason::Timeout, "silent peer timeout");
    }
    for (bool desync : { false, true })
    {
        std::string error;
        auto host = OpenUdp("", 0, true, error);
        if (!host)
        {
            fprintf(stderr, "SKIP real UDP: %s\n", error.c_str());
            break;
        }
        auto join = OpenUdp("127.0.0.1", host->Port(), false, error);
        Check(bool(join), "join UDP socket");
        Run(std::move(host), std::move(join), desync);
    }
    {
        // The launcher's punched path: a host knocks at the joiner's address until the joiner's first packet, and a
        // joiner binds the port its launcher used.
        std::string error;
        auto receiver = OpenUdp("", 0, true, error);
        if (receiver)
        {
            UdpOptions knocking;
            knocking.knockHost = "127.0.0.1";
            knocking.knockPort = receiver->Port();
            auto host = OpenUdp("", 0, true, error, knocking);
            Check(bool(host), "a host with a knock target opens");
            host->Knock();
            std::array<uint8_t, 64> bytes{};
            size_t got = Transport::NoDatagram;
            for (unsigned i = 0; i < 200 && got == Transport::NoDatagram; ++i)
            {
                got = receiver->Receive(bytes);
                if (got == Transport::NoDatagram)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Check(got == 1, "the host's knock reaches the joiner's address");
            uint16_t free = 0;
            {
                auto probe = OpenUdp("", 0, true, error);
                Check(bool(probe), "a port to reuse");
                free = probe->Port();
            }
            UdpOptions local;
            local.localPort = free;
            auto join = OpenUdp("127.0.0.1", host->Port(), false, error, local);
            Check(join && join->Port() == free, "a joiner binds the port its launcher punched through");
            // The host's address changes (a router that restarted): the joiner reads it and, once the session
            // accepts it, sends there.
            UdpOptions toJoiner;
            toJoiner.knockHost = "127.0.0.1";
            toJoiner.knockPort = free;
            auto moved = OpenUdp("", 0, true, error, toJoiner);
            Check(join && moved, "the host's new socket opens");
            moved->Knock();
            got = Transport::NoDatagram;
            for (unsigned i = 0; i < 200 && got == Transport::NoDatagram; ++i)
            {
                got = join->Receive(bytes);
                if (got == Transport::NoDatagram)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Check(got == 1 && join->AcceptPeer(), "the joiner reads the host from its new address");
            Check(join->Send(std::array<uint8_t, 3>{ 1, 2, 3 }), "the joiner sends to the host's new address");
            got = Transport::NoDatagram;
            for (unsigned i = 0; i < 200 && got == Transport::NoDatagram; ++i)
            {
                got = moved->Receive(bytes);
                if (got == Transport::NoDatagram)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Check(got == 3, "the host's new address hears the joiner");
        }
        else
            fprintf(stderr, "SKIP real UDP knock: %s\n", error.c_str());
    }
    ForgedPackets();
    PeerMoves();
    PastCheckpointDesync();
    RepairAnswers();
    std::puts("session: 600 frames, loss, duplicates, reordering, desync and timeout passed");
}
