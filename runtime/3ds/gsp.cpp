// gsp::Gpu, the GPU service: its shared memory (interrupt queues, framebuffer swaps, the command queue), the GPU's
// engines run on the program's commands, the vertical blanks.
#include "host.h"
#include "ipc.h"
#include "services.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <cstring>
#include <thread>

namespace ctr
{
    namespace
    {
        constexpr uint32_t FirstInitialization = 0x2A07;
        constexpr uint32_t QueueEntries = 0x34, CommandEntries = 15;

        enum Interrupt : uint8_t
        {
            Psc0,
            Psc1,
            Pdc0,
            Pdc1,
            Ppf,
            P3d,
            Dma,
        };

        class Gpu : public StubService
        {
        public:
            Gpu(Kernel& kernel, Host& host) : StubService("gsp::Gpu"), m_kernel(kernel), m_host(host)
            {
                m_memory = kernel.NewSharedMemory(0x1000);
                host.OnVBlank([this] { VBlank(); });
            }

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0013: // RegisterInterruptRelayQueue(flags, -, event) -> thread index; shared memory
                {
                    std::lock_guard lock(m_lock);
                    auto event = kernel.Get<Event>(ipc.Word(3));
                    const uint32_t index = uint32_t(m_threads.size());
                    m_threads.push_back(event);
                    ipc.Reply(index == 0 ? FirstInitialization : Success, { index },
                        { Ipc::CopyHandles(1), kernel.Add(m_memory) });
                    break;
                }
                case 0x0014: // UnregisterInterruptRelayQueue
                {
                    std::lock_guard lock(m_lock);
                    m_threads.clear();
                    m_copied.clear();
                    ipc.Reply(Success);
                    break;
                }
                case 0x0005: // SetBufferSwap(screen, active, left eye, right eye, stride, format, ...)
                    Swap(ipc.Word(1), Screen{ ipc.Word(3), ipc.Word(6) & 7, ipc.Word(5) });
                    ipc.Reply(Success);
                    break;
                case 0x000C: // TriggerCmdReqQueue: the GPU runs beside the program, which waits for its interrupts
                {
                    std::lock_guard lock(m_lock);
                    Copy();
                    if (!m_working)
                    {
                        m_working = true;
                        std::thread([this] { Work(); }).detach();
                    }
                    m_work.notify_one();
                    ipc.Reply(Success);
                    break;
                }
                case 0x0004: // ReadHWRegs(register, size) -> the registers, read as zeros, in static buffer 0
                {
                    const uint32_t size = std::min<uint32_t>(ipc.Word(2), 0x80);
                    memset(ipc.Base() + ipc.ReceiveBuffer(0), 0, size);
                    ipc.Reply(Success, {}, { Ipc::StaticBuffer(size, 0), ipc.ReceiveBuffer(0) });
                    break;
                }
                case 0x0001: // WriteHWRegs(register, size, -, data)
                case 0x0002: // WriteHWRegsWithMask
                case 0x0008: // FlushDataCache: one memory on the host
                case 0x0009: // InvalidateDataCache
                case 0x000B: // SetLcdForceBlack
                case 0x0010: // SetAxiConfigQoSMode
                case 0x0011: // SetPerfLogMode
                case 0x0015: // TryAcquireRight
                case 0x0016: // AcquireRight
                case 0x0017: // ReleaseRight
                case 0x0019: // SaveVramSysArea
                case 0x001A: // RestoreVramSysArea
                case 0x001B: // ResetGpuCore
                case 0x001C: // SetLedForceOff
                case 0x001E: // SetInternalPriorities
                case 0x001F: // StoreDataCache
                    ipc.Reply(Success);
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            Kernel& m_kernel;
            Host& m_host;
            std::shared_ptr<SharedMemory> m_memory;
            std::mutex m_lock;
            std::condition_variable m_work;
            bool m_working = false;
            // The commands taken from the shared queues when the program asked for them, with the command lists and
            // the memory to copy as they were then: the program writes its next ones there while the GPU draws.
            struct Queued
            {
                uint32_t thread;
                uint32_t command[8];
                std::vector<uint8_t> data;
            };
            std::deque<Queued> m_queue;
            std::vector<uint32_t> m_copied; // per thread, the commands in m_queue its shared queue still counts
            std::vector<std::shared_ptr<Event>> m_threads;

            uint8_t* At(uint32_t offset) const { return m_kernel.Base() + m_memory->address + offset; }

            void Swap(uint32_t which, const Screen& screen)
            {
                std::lock_guard lock(m_host.screensLock);
                (which == 0 ? m_host.top : m_host.bottom) = screen;
            }

            // Queues id on every registered thread's interrupt list and signals its event.
            void Post(uint8_t id)
            {
                std::lock_guard lock(m_lock);
                if (m_memory->address == 0)
                    return;
                for (uint32_t i = 0; i < m_threads.size(); i++)
                {
                    auto* header = reinterpret_cast<uint32_t*>(At(i * 0x40));
                    uint32_t seen = __atomic_load_n(header, __ATOMIC_ACQUIRE), next;
                    do
                    {
                        const uint32_t start = seen & 0xFF, count = seen >> 8 & 0xFF;
                        if (count >= QueueEntries)
                        {
                            next = seen | 0x10000; // missed
                            break;
                        }
                        At(i * 0x40 + 0xC)[(start + count) % QueueEntries] = id;
                        next = (seen & ~0xFF00u) | (count + 1) << 8;
                    } while (
                        !__atomic_compare_exchange_n(header, &seen, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
                    if (m_threads[i])
                        m_kernel.Signal(*m_threads[i]);
                }
            }

            // The program's framebuffer choice in shared memory, taken at the vertical blank.
            void TakeFramebuffers()
            {
                for (uint32_t thread = 0; thread < m_threads.size(); thread++)
                    for (uint32_t which = 0; which < 2; which++)
                    {
                        uint8_t* info = At(0x200 + thread * 0x80 + which * 0x40);
                        if (__atomic_exchange_n(info + 1, uint8_t(0), __ATOMIC_ACQ_REL) == 0)
                            continue;
                        const uint8_t* entry = info + 4 + (info[0] & 1) * 0x1C;
                        uint32_t words[7];
                        memcpy(words, entry, sizeof(words));
                        // Which of the LCD's two register sets, the left eye's picture, the right one's, stride, format.
                        Swap(which, Screen{ words[1], words[4] & 7, words[3] });
                    }
            }

            void VBlank()
            {
                {
                    std::lock_guard lock(m_lock);
                    if (m_memory->address == 0 || m_threads.empty())
                        return;
                    TakeFramebuffers();
                    if (m_working)
                    {
                        Copy(); // the commands added while the GPU draws, taken soon
                        m_work.notify_one();
                    }
                }
                Post(Pdc0);
                Post(Pdc1);
            }

            // Under m_lock.
            void Copy()
            {
                if (m_memory->address == 0)
                    return;
                m_copied.resize(m_threads.size());
                for (uint32_t thread = 0; thread < m_threads.size(); thread++)
                {
                    const uint32_t seen = __atomic_load_n(
                                       reinterpret_cast<uint32_t*>(At(0x800 + thread * 0x200)), __ATOMIC_ACQUIRE),
                                   index = seen & 0xFF, count = seen >> 8 & 0xFF;
                    for (uint32_t k = m_copied[thread]; k < count; k++)
                    {
                        Queued queued{ thread, {}, {} };
                        memcpy(queued.command, At(0x800 + thread * 0x200 + 0x20 + (index + k) % CommandEntries * 0x20),
                            sizeof(queued.command));
                        const uint32_t kind = queued.command[0] & 0xFF, address = queued.command[1];
                        const uint32_t size = kind == 0x01 ? queued.command[2] : kind == 0x00 ? queued.command[3] : 0;
                        // Not a copy out of VRAM: an earlier command may still be drawing what it reads.
                        const bool vram = address >= VramBase && address < VramBase + VramSize;
                        if (size != 0 && size <= 0x4000000 && uint64_t(address) + size <= 0x100000000ull && !vram)
                            queued.data.assign(m_kernel.Base() + address, m_kernel.Base() + address + size);
                        m_queue.push_back(std::move(queued));
                    }
                    m_copied[thread] = std::max(m_copied[thread], count);
                }
            }

            void Work()
            {
                for (;;)
                {
                    Queued queued;
                    {
                        std::unique_lock lock(m_lock);
                        m_work.wait(lock, [&] { return !m_queue.empty(); });
                        queued = std::move(m_queue.front());
                        m_queue.pop_front();
                    }
                    Run(queued.command, queued.data);
                    std::lock_guard lock(m_lock);
                    if (queued.thread >= m_copied.size() || m_memory->address == 0)
                        continue;
                    m_copied[queued.thread]--;
                    auto* header = reinterpret_cast<uint32_t*>(At(0x800 + queued.thread * 0x200));
                    uint32_t seen = __atomic_load_n(header, __ATOMIC_ACQUIRE), next;
                    do
                        next = (seen & ~0xFFFFu) | ((seen & 0xFF) + 1) % CommandEntries |
                               (((seen >> 8 & 0xFF) - 1) & 0xFF) << 8;
                    while (
                        !__atomic_compare_exchange_n(header, &seen, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
                    // The program asks again only for a queue it finds empty: what it added since waits here.
                    Copy();
                }
            }

            void Run(const uint32_t* command, const std::vector<uint8_t>& data)
            {
                GpuEngines* gpu = m_host.gpu;
                switch (command[0] & 0xFF)
                {
                case 0x00: // RequestDma(source, destination, size)
                    if (data.empty())
                        memmove(m_kernel.Base() + command[2], m_kernel.Base() + command[1], command[3]);
                    else
                        memcpy(m_kernel.Base() + command[2], data.data(), data.size());
                    if (const uint32_t to = PhysicalOf(command[2]); gpu && to != 0)
                        gpu->MemoryWritten(to, to + command[3]);
                    Post(Dma);
                    break;
                case 0x01: // ProcessCommandList(address, size, flags)
                    if (gpu)
                        gpu->RunCommandList(PhysicalOf(command[1]), command[2], data.empty() ? nullptr : data.data());
                    Post(P3d);
                    break;
                case 0x02: // MemoryFill(start, value, end) twice, then both controls
                    for (uint32_t i = 0; i < 2; i++)
                        if (command[1 + i * 3] != 0 && gpu)
                            gpu->MemoryFill(PhysicalOf(command[1 + i * 3]), PhysicalOf(command[3 + i * 3]),
                                command[2 + i * 3], command[7] >> (16 * i) & 0xFFFF);
                    if (command[1] != 0)
                        Post(Psc0);
                    if (command[4] != 0)
                        Post(Psc1);
                    break;
                case 0x03: // DisplayTransfer(input, output, input size, output size, flags)
                    if (gpu)
                        gpu->DisplayTransfer(
                            PhysicalOf(command[1]), PhysicalOf(command[2]), command[3], command[4], command[5]);
                    Post(Ppf);
                    break;
                case 0x04: // TextureCopy(input, output, size, input line, output line, flags)
                    if (gpu)
                        gpu->TextureCopy(PhysicalOf(command[1]), PhysicalOf(command[2]), command[3], command[4],
                            command[5], command[6]);
                    Post(Ppf);
                    break;
                case 0x05: // FlushCacheRegions: one memory on the host
                    break;
                default: Kernel::Log("gsp::Gpu: command %02X is not known", command[0] & 0xFF);
                }
            }
        };
    }

    std::shared_ptr<Service> MakeGsp(Kernel& kernel, Host& host, const std::string& name)
    {
        return name == "gsp::Gpu" ? std::make_shared<Gpu>(kernel, host) : nullptr;
    }
}
