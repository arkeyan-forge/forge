// dsp::DSP, the sound processor's service: the firmware the program loads, its pipes, its interrupts. The firmware
// is not run: the host answers as it would, an audio frame every 160 samples. The mixing is not done yet (silence).
#include "host.h"
#include "ipc.h"
#include "services.h"
#include <chrono>
#include <deque>
#include <thread>

namespace ctr
{
    namespace
    {
        constexpr uint32_t AudioPipe = 2;
        // Where the firmware keeps the structures it shares with the program, in DSP words: the frame counter, the
        // sources' configurations, statuses and buffers, the mixer, the output, the compressor, the debug words.
        constexpr uint16_t Structures[] = { 0xBFFF, 0x9E92, 0x8680, 0xA792, 0x9430, 0x8400, 0x8540, 0x9492, 0x8710,
            0x8410, 0xA912, 0xAA12, 0xAAD2, 0xAC52, 0xAC5C };
        constexpr std::chrono::nanoseconds Frame(160'000'000'000 / 32728498); // 160 samples at 32,728.498 Hz

        class Dsp : public StubService
        {
        public:
            explicit Dsp(Kernel& kernel) : StubService("dsp::DSP"), m_kernel(kernel) {}

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                std::lock_guard lock(m_lock);
                switch (ipc.Command())
                {
                case 0x0001: // RecvData(register) -> value: the firmware ready
                case 0x0002: // RecvDataIsReady(register) -> ready
                    ipc.Reply(Success, { 1 });
                    break;
                case 0x0007: // SetSemaphore(value)
                case 0x0013: // FlushDataCache(address, size, process)
                case 0x0014: // InvalidateDataCache(address, size, process)
                case 0x0017: // SetSemaphoreMask(mask)
                case 0x0012: // UnloadComponent
                case 0x0021: // ForceHeadphoneOut(force)
                    ipc.Reply(Success);
                    break;
                case 0x000C: // ConvertProcessAddressFromDspDram(DSP word address) -> address
                    ipc.Reply(Success, { Address(ipc.Word(1)) });
                    break;
                case 0x000D: // WriteProcessPipe(channel, size, buffer)
                    Write(ipc.Word(1), ipc.Word(2) >= 4 ? arm::Load<uint32_t>(ipc.Base(), ipc.Word(4)) : 0);
                    ipc.Reply(Success);
                    break;
                case 0x0010: // ReadPipeIfPossible(channel, peer, size) -> size read; static buffer 0
                {
                    std::deque<uint8_t>& pipe = m_pipes[ipc.Word(1) & 7];
                    const uint32_t size = std::min<uint32_t>(ipc.Word(3) & 0xFFFF, uint32_t(pipe.size()));
                    const uint32_t to = ipc.ReceiveBuffer(0);
                    for (uint32_t i = 0; i < size; i++, pipe.pop_front())
                        arm::Store<uint8_t>(ipc.Base(), to + i, pipe.front());
                    ipc.Reply(Success, { size }, { Ipc::StaticBuffer(size, 0), to });
                    break;
                }
                case 0x0011: // LoadComponent(size, program mask, data mask, buffer) -> loaded; buffer
                    ipc.Reply(Success, { 1 }, { ipc.Word(4), ipc.Word(5) });
                    break;
                case 0x0015: // RegisterInterruptEvents(interrupt, channel, -, event)
                {
                    const uint32_t key = ipc.Word(1) << 8 | ipc.Word(2);
                    if (ipc.Word(4) == 0)
                        m_interrupts.erase(key);
                    else
                        m_interrupts[key] = kernel.Get<Event>(ipc.Word(4));
                    ipc.Reply(Success);
                    break;
                }
                case 0x0016: // GetSemaphoreEventHandle -> event
                    if (m_semaphore == nullptr)
                        m_semaphore = kernel.NewEvent(ResetType::OneShot);
                    ipc.Reply(Success, {}, { Ipc::CopyHandles(1), kernel.Add(m_semaphore) });
                    break;
                case 0x001F: // GetHeadphoneStatus -> inserted
                    ipc.Reply(Success, { 0 });
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            Kernel& m_kernel;
            std::mutex m_lock;
            std::deque<uint8_t> m_pipes[8];
            std::map<uint32_t, std::shared_ptr<Event>> m_interrupts; // interrupt << 8 | channel -> event
            std::shared_ptr<Event> m_semaphore;
            bool m_running = false;
            uint16_t m_frame = 0;

            static uint32_t Address(uint32_t word) { return DspBase + 0x40000 + (word << 1); }

            // The program's state commands on the audio pipe: 0 starts the firmware, which answers with where its
            // structures are and from then on interrupts at each frame; 1 stops it, 2 and 3 wake and sleep it.
            void Write(uint32_t channel, uint32_t state)
            {
                if (channel != AudioPipe)
                    return;
                if (state == 0 || state == 2)
                {
                    if (state == 0)
                    {
                        std::deque<uint8_t>& pipe = m_pipes[AudioPipe];
                        auto put = [&](uint16_t word) {
                            pipe.push_back(uint8_t(word));
                            pipe.push_back(uint8_t(word >> 8));
                        };
                        put(uint16_t(std::size(Structures)));
                        for (const uint16_t address : Structures)
                            put(address);
                    }
                    Interrupt();
                    if (!m_running)
                    {
                        m_running = true;
                        std::thread([this] { Frames(); }).detach();
                    }
                }
                else
                    m_running = false;
            }

            void Interrupt()
            {
                if (auto it = m_interrupts.find(2 << 8 | AudioPipe); it != m_interrupts.end() && it->second)
                    m_kernel.Signal(*it->second);
            }

            void Frames()
            {
                auto next = std::chrono::steady_clock::now();
                for (;;)
                {
                    next += Frame;
                    std::this_thread::sleep_until(next);
                    std::shared_ptr<Event> event;
                    {
                        std::lock_guard lock(m_lock); // not held while signalling: a request holds the kernel's
                        if (!m_running)
                            return;
                        if (auto it = m_interrupts.find(2 << 8 | AudioPipe); it != m_interrupts.end())
                            event = it->second;
                    }
                    // The firmware works in the two copies of its structures in turn, and counts its frames in the
                    // first word of the copy it is done with: the program reads the newer one.
                    m_frame++;
                    arm::Store<uint16_t>(m_kernel.Base(), Address(Structures[0] + (m_frame & 1) * 0x10000), m_frame);
                    if (event)
                        m_kernel.Signal(*event);
                }
            }
        };
    }

    std::shared_ptr<Service> MakeDsp(Kernel& kernel, Host&, const std::string& name)
    {
        return name == "dsp::DSP" ? std::make_shared<Dsp>(kernel) : nullptr;
    }
}
