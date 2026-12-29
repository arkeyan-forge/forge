// ir:USER, the infrared link: the wireless portal's, through its IR dongle. The link is up as soon as the program asks
// for it. Each frame the program sends is the portal's light colour (3 bytes) then a report of the portal protocol, or
// the dongle's own version query; the host's portal answers the reports, read back at each vertical blank as received
// packets (docs/runtime/3ds/portal.md).
#include "host.h"
#include "host/env.h"
#include "host/portal_backend.h"
#include "ipc.h"
#include "services.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <deque>
#include <vector>

namespace ctr
{
    namespace
    {
        constexpr uint8_t Connected = 2, Stopped = 0;
        constexpr size_t MostQueued = 32; // reports the program has not read yet: past that the oldest go
        constexpr size_t ColourSize = 3;
        constexpr uint8_t DongleVersion = 0xFA;
        constexpr size_t BlockSize = 16;
        constexpr uint32_t Silent = 60; // vertical blanks without a word: the program is done with the portal
        // The dongle's answer: the query byte, 4 bytes the program does not read, then its firmware version, 1.27, the
        // oldest the games take without a warning.
        constexpr uint8_t DongleAnswer[] = { DongleVersion, 0, 0, 0, 0, 0x01, 0x1B };

        class Infrared : public StubService
        {
        public:
            Infrared(Kernel& kernel, Host& host) : StubService("ir:USER"), m_kernel(kernel), m_host(host)
            {
                m_trace = arkeyanenv::Get("ARKEYAN_3DS_TRACE") != nullptr;
                for (auto& event : m_events)
                    event = kernel.NewEvent(ResetType::OneShot);
                host.OnVBlank([this] {
                    Poll();
                    std::lock_guard lock(m_lock);
                    m_silence++;
                    m_host.portalAsked = m_status == Connected && m_empty && m_silence < Silent;
                });
            }

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0001: // InitializeIrNop(sizes, packets, -, shared memory)
                case 0x0003: // ClearReceiveBuffer
                case 0x0004: // ClearSendBuffer
                {
                    std::lock_guard lock(m_lock);
                    m_received.clear();
                    ipc.Reply(Success);
                    break;
                }
                case 0x0018: // InitializeIrNopShared(total size, receive size, receive packets, send size, send packets,
                    // rate, -, shared memory)
                    {
                        std::lock_guard lock(m_lock);
                        m_received.clear();
                        m_shared = kernel.Get<SharedMemory>(ipc.Word(8));
                        m_receiveSize = ipc.Word(2);
                        m_receivePackets = ipc.Word(3);
                        m_used = m_write = 0;
                        if (m_shared == nullptr || m_receivePackets == 0 || m_receivePackets >= m_receiveSize / 8 ||
                            uint64_t(0x20) + m_receiveSize > m_shared->size)
                            m_shared = nullptr;
                        if (uint8_t* shared = Shared())
                        {
                            memset(shared, 0, 0x20);
                            shared[0x08] = m_status;
                            shared[0x0E] = 1; // initialized: the program reads nothing before
                        }
                        ipc.Reply(Success);
                        break;
                    }
                case 0x0019: // ReleaseReceivedData(count)
                {
                    std::lock_guard lock(m_lock);
                    if (uint8_t* shared = Shared())
                    {
                        uint32_t first = Load(shared + 0x10), count = Load(shared + 0x18);
                        for (uint32_t i = 0; i < ipc.Word(1) && count > 0; i++, count--)
                        {
                            m_used -= std::min(m_used, Load(shared + 0x24 + first % m_receivePackets * 8));
                            first = (first + 1) % m_receivePackets;
                        }
                        Store(shared + 0x10, first);
                        Store(shared + 0x18, count);
                        Flush();
                    }
                    ipc.Reply(Success);
                    break;
                }
                case 0x0002: // FinalizeIrNop
                case 0x0009: // Disconnect
                    SetStatus(Stopped);
                    ipc.Reply(Success);
                    break;
                case 0x0005: // WaitConnection
                case 0x0006: // RequireConnection
                case 0x0007: // AutoConnection
                    SetStatus(m_host.portal != nullptr ? Connected : Stopped);
                    ipc.Reply(Success);
                    break;
                case 0x000A: // GetReceiveEvent
                case 0x000B: // GetSendEvent
                case 0x000C: // GetConnectionStatusEvent
                    ipc.Reply(Success, {}, { Ipc::CopyHandles(1), kernel.Add(m_events[ipc.Command() - 0x000A]) });
                    break;
                case 0x000D: // SendIrNop(size, static buffer)
                case 0x000E: // SendIrNopLarge(size, mapped buffer)
                {
                    const uint32_t size = std::min(ipc.Word(1), ipc.BufferSize(2));
                    Send(kernel.Base() + ipc.BufferAddress(2), size);
                    kernel.Signal(*m_events[1]);
                    ipc.Reply(Success);
                    break;
                }
                case 0x000F: // ReceiveIrnop(size) -> size, packets left; static buffer 0
                case 0x0010: // ReceiveIrnopLarge(size, mapped buffer) -> size, packets left
                {
                    const bool large = ipc.Command() == 0x0010;
                    const uint32_t address = large ? ipc.BufferAddress(2) : ipc.ReceiveBuffer(0);
                    std::vector<uint8_t> packet;
                    uint32_t left = 0;
                    {
                        std::lock_guard lock(m_lock);
                        if (!m_received.empty())
                        {
                            packet = std::move(m_received.front());
                            m_received.pop_front();
                        }
                        left = uint32_t(m_received.size());
                    }
                    const uint32_t size = std::min<uint32_t>(uint32_t(packet.size()), ipc.Word(1));
                    memcpy(kernel.Base() + address, packet.data(), size);
                    if (large)
                        ipc.Reply(Success, { size, left });
                    else
                        ipc.Reply(Success, { size, left }, { Ipc::StaticBuffer(size, 0), address });
                    break;
                }
                case 0x0011: // GetLatestReceiveErrorResult(clear) -> result
                case 0x0012: // GetLatestSendErrorResult(clear) -> result
                    ipc.Reply(Success, { Success });
                    break;
                case 0x0013: // GetConnectionStatus -> status
                {
                    std::lock_guard lock(m_lock);
                    ipc.Reply(Success, { m_status });
                    break;
                }
                default: Unknown(ipc);
                }
            }

        private:
            Kernel& m_kernel;
            Host& m_host;
            std::shared_ptr<Event> m_events[3]; // received, sent, connection status
            std::mutex m_lock;
            std::deque<std::vector<uint8_t>> m_received;
            uint8_t m_status = Stopped;
            bool m_empty = false; // the portal's last status: no figure on it
            uint32_t m_silence = Silent; // vertical blanks since the program last wrote
            // InitializeIrNopShared: the received packets go to the program's shared memory, framed as the dongle
            // frames them, rather than wait for ReceiveIrNop.
            std::shared_ptr<SharedMemory> m_shared;
            uint32_t m_receiveSize = 0, m_receivePackets = 0;
            uint32_t m_used = 0, m_write = 0; // bytes of the ring the program holds; where the next packet goes
            bool m_trace = false; // ARKEYAN_3DS_TRACE: every report both ways
            struct
            {
                uint8_t request = 0, block = 0, got = 0; // request: 0 when no read is being joined
                std::vector<uint8_t> data;
            } m_gather;

            void Trace(const char* way, const uint8_t* data, size_t size)
            {
                if (!m_trace)
                    return;
                char text[3 * 64 + 1] = {};
                for (size_t i = 0; i < size && i < 64; i++)
                    snprintf(text + 3 * i, 4, "%02X ", data[i]);
                Kernel::Log("ir: %s %s", way, text);
            }

            void SetStatus(uint8_t status)
            {
                {
                    std::lock_guard lock(m_lock);
                    if (m_status == status)
                        return;
                    m_status = status;
                    if (uint8_t* shared = Shared())
                        shared[0x08] = status;
                }
                m_kernel.Signal(*m_events[2]);
            }

            void Send(const uint8_t* data, uint32_t size)
            {
                PortalBackend* portal = m_host.portal;
                Trace("out", data, size);
                if (portal == nullptr || size <= ColourSize)
                    return;
                {
                    std::lock_guard lock(m_lock);
                    m_silence = 0;
                }
                data += ColourSize;
                size -= uint32_t(ColourSize);
                if (data[0] == DongleVersion)
                {
                    {
                        std::lock_guard lock(m_lock);
                        Queue(DongleAnswer, sizeof(DongleAnswer));
                    }
                    m_kernel.Signal(*m_events[0]);
                    return;
                }
                if (size >= 3 && data[0] == 'Q' && (data[1] >> 4) > 1)
                {
                    // A read of several blocks at once, which only the wireless portal knows: one block at a time
                    // to the host's portal, the answer joined in Poll.
                    {
                        std::lock_guard lock(m_lock);
                        m_gather = { data[1], data[2], 0, {} };
                        m_gather.data.reserve(size_t(data[1] >> 4) * BlockSize);
                    }
                    const uint8_t first[] = { 'Q', uint8_t(0x10 | (data[1] & 15)), data[2] };
                    portal->Write(first, sizeof(first));
                }
                else
                    portal->Write(data, size);
                Poll();
            }

            // Under m_lock: whether the report belongs to the read being joined, and so is not queued as it is.
            bool Gather(PortalBackend& portal, const uint8_t* report, size_t size)
            {
                if (m_gather.request == 0 || size < 3 || report[0] != 'Q')
                    return false;
                const uint8_t block = uint8_t(m_gather.block + m_gather.got);
                if ((report[1] & 15) != (m_gather.request & 15) || report[2] != block)
                    return false;
                if ((report[1] >> 4) == 0 || size < 3 + BlockSize)
                {
                    m_gather.request = 0; // refused: the program sees the portal's own answer and asks again
                    return false;
                }
                m_gather.data.insert(m_gather.data.end(), report + 3, report + 3 + BlockSize);
                if (++m_gather.got < (m_gather.request >> 4))
                {
                    const uint8_t next[] = { 'Q', uint8_t(0x10 | (m_gather.request & 15)), uint8_t(block + 1) };
                    portal.Write(next, sizeof(next));
                    return true;
                }
                std::vector<uint8_t> answer = { 'Q', m_gather.request, m_gather.block };
                answer.insert(answer.end(), m_gather.data.begin(), m_gather.data.end());
                m_gather.request = 0;
                Queue(answer.data(), answer.size());
                return true;
            }

            // Under m_lock.
            void Queue(const uint8_t* report, size_t size)
            {
                // The host's portal sends its status at every poll, the program reads one packet a frame: an older
                // status would only delay the answers behind it.
                if (size >= 5 && report[0] == 'S')
                {
                    m_empty = (report[1] | report[2] | report[3] | report[4]) == 0;
                    std::erase_if(m_received, [](const std::vector<uint8_t>& queued) { return queued[0] == 'S'; });
                }
                if (m_received.size() == MostQueued)
                    m_received.pop_front();
                m_received.emplace_back(report, report + size);
                Trace("in ", report, size);
                Flush();
            }

            uint8_t* Shared() const
            {
                return m_shared != nullptr && m_shared->address != 0 ? m_kernel.Base() + m_shared->address : nullptr;
            }
            static uint32_t Load(const uint8_t* at)
            {
                return __atomic_load_n(reinterpret_cast<const uint32_t*>(at), __ATOMIC_ACQUIRE);
            }
            static void Store(uint8_t* at, uint32_t value)
            {
                __atomic_store_n(reinterpret_cast<uint32_t*>(at), value, __ATOMIC_RELEASE);
            }

            // Under m_lock: the waiting reports into the shared memory's ring, as far as it has room. The memory holds
            // a header at 0x10 (first packet, next packet, count), a table at 0x20 (offset in the ring, size), then the
            // ring; a packet is 0xA5, the network id, the size (1 byte, or 2 with 0x40 set), the report, a check byte.
            void Flush()
            {
                uint8_t* shared = Shared();
                if (shared == nullptr)
                    return;
                uint8_t* ring = shared + 0x20 + m_receivePackets * 8;
                const uint32_t ringSize = m_receiveSize - m_receivePackets * 8;
                for (auto waiting = m_received.begin(); waiting != m_received.end();)
                {
                    const std::vector<uint8_t>& report = *waiting;
                    const uint32_t count = Load(shared + 0x18), next = Load(shared + 0x14);
                    // A status comes at each vertical blank and the program takes a packet every few: one goes in only
                    // when it has read them all, or the answers would wait behind.
                    if (report[0] == 'S' && count != 0)
                    {
                        ++waiting;
                        continue;
                    }
                    std::vector<uint8_t> packet = { 0xA5, 0 };
                    if (report.size() < 0x40)
                        packet.push_back(uint8_t(report.size()));
                    else
                        packet.insert(packet.end(), { uint8_t(0x40 | report.size() >> 8), uint8_t(report.size()) });
                    packet.insert(packet.end(), report.begin(), report.end());
                    uint8_t check = 0;
                    for (const uint8_t byte : packet)
                        for (int bit = 0, value = check ^= byte; bit < 8; bit++)
                            check = value = uint8_t(value & 0x80 ? value << 1 ^ 0x07 : value << 1);
                    packet.push_back(check);
                    if (count >= m_receivePackets || m_used + packet.size() > ringSize)
                        return;
                    for (size_t i = 0; i < packet.size(); i++)
                        ring[(m_write + i) % ringSize] = packet[i];
                    Store(shared + 0x20 + next % m_receivePackets * 8, m_write);
                    Store(shared + 0x24 + next % m_receivePackets * 8, uint32_t(packet.size()));
                    m_write = uint32_t((m_write + packet.size()) % ringSize);
                    m_used += uint32_t(packet.size());
                    Store(shared + 0x14, (next + 1) % m_receivePackets);
                    Store(shared + 0x18, count + 1);
                    waiting = m_received.erase(waiting);
                }
            }

            void Poll()
            {
                PortalBackend* portal = m_host.portal;
                if (portal == nullptr)
                    return;
                bool any = false;
                uint8_t report[64];
                {
                    std::lock_guard lock(m_lock);
                    if (m_status != Connected)
                        return;
                    while (const size_t size = portal->Read(report, sizeof(report)))
                    {
                        if (!Gather(*portal, report, size))
                            Queue(report, size);
                        any = true;
                    }
                }
                if (any)
                    m_kernel.Signal(*m_events[0]);
            }
        };
    }

    std::shared_ptr<Service> MakeIr(Kernel& kernel, Host& host, const std::string& name)
    {
        return name == "ir:USER" ? std::make_shared<Infrared>(kernel, host) : nullptr;
    }
}
