// gsp::Gpu, the GPU service: its shared memory (interrupt queues, framebuffer swaps, the command queue), the GPU's
// engines run on the program's commands, the vertical blanks.
#include "host.h"
#include "ipc.h"
#include "services.h"
#include <condition_variable>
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
                    ipc.Reply(Success);
                    break;
                }
                case 0x0005: // SetBufferSwap(screen, active, framebuffer 0, framebuffer 1, stride, format, ...)
                    Swap(ipc.Word(1),
                        Screen{ ipc.Word(2) == 0 ? ipc.Word(3) : ipc.Word(4), ipc.Word(6) & 7, ipc.Word(5) });
                    ipc.Reply(Success);
                    break;
                case 0x000C: // TriggerCmdReqQueue: the GPU runs beside the program, which waits for its interrupts
                {
                    std::lock_guard lock(m_lock);
                    m_pending = true;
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
            bool m_pending = false, m_working = false;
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
                        Swap(which, Screen{ words[0] == 0 ? words[1] : words[2], words[4] & 7, words[3] });
                    }
            }

            void VBlank()
            {
                {
                    std::lock_guard lock(m_lock);
                    if (m_memory->address == 0 || m_threads.empty())
                        return;
                    TakeFramebuffers();
                }
                Post(Pdc0);
                Post(Pdc1);
            }

            void Work()
            {
                for (;;)
                {
                    {
                        std::unique_lock lock(m_lock);
                        m_work.wait(lock, [&] { return m_pending; });
                        m_pending = false;
                    }
                    RunCommands();
                }
            }

            void RunCommands()
            {
                for (uint32_t thread = 0;; thread++)
                {
                    {
                        std::lock_guard lock(m_lock);
                        if (thread >= m_threads.size() || m_memory->address == 0)
                            return;
                    }
                    auto* header = reinterpret_cast<uint32_t*>(At(0x800 + thread * 0x200));
                    for (;;)
                    {
                        uint32_t seen = __atomic_load_n(header, __ATOMIC_ACQUIRE);
                        const uint32_t index = seen & 0xFF, count = seen >> 8 & 0xFF;
                        if (count == 0)
                            break;
                        uint32_t command[8];
                        memcpy(command, At(0x800 + thread * 0x200 + 0x20 + index * 0x20), sizeof(command));
                        Run(command);
                        uint32_t next;
                        do
                            next = (seen & ~0xFFFFu) | ((seen & 0xFF) + 1) % CommandEntries |
                                   (((seen >> 8 & 0xFF) - 1) & 0xFF) << 8;
                        while (!__atomic_compare_exchange_n(
                            header, &seen, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
                    }
                }
            }

            void Run(const uint32_t* command)
            {
                GpuEngines* gpu = m_host.gpu;
                switch (command[0] & 0xFF)
                {
                case 0x00: // RequestDma(source, destination, size)
                    memmove(m_kernel.Base() + command[2], m_kernel.Base() + command[1], command[3]);
                    Post(Dma);
                    break;
                case 0x01: // ProcessCommandList(address, size, flags)
                    if (gpu)
                        gpu->RunCommandList(PhysicalOf(command[1]), command[2]);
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
