// dsp::DSP, the sound processor's service: the firmware the program loads, its pipes, its interrupts. The firmware
// is not run: the host answers as it would, mixing an audio frame of 160 samples (dsp_mixer.h) and playing it.
#include "dsp_mixer.h"
#include "host.h"
#include "host/audio.h"
#include "host/pause.h"
#include "ipc.h"
#include "platform/platform.h"
#include "services.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <thread>

namespace ctr
{
    namespace
    {
        std::atomic<uint32_t> g_underruns{ 0 }, g_playing{ 0 }; // for the debug screen

        constexpr uint32_t AudioPipe = 2;
        // Where the firmware keeps the structures it shares with the program, in DSP words: the frame counter, the
        // sources' configurations, statuses and buffers, the mixer, the output, the compressor, the debug words.
        constexpr uint16_t Structures[] = { 0xBFFF, 0x9E92, 0x8680, 0xA792, 0x9430, 0x8400, 0x8540, 0x9492, 0x8710,
            0x8410, 0xA912, 0xAA12, 0xAAD2, 0xAC52, 0xAC5C };
        constexpr std::chrono::nanoseconds Frame(160'000'000'000'000 / 32728498); // 160 samples at 32,728.498 Hz
        static_assert(Frame > std::chrono::microseconds(4800) && Frame < std::chrono::microseconds(4950));

        class Dsp : public StubService
        {
        public:
            explicit Dsp(Kernel& kernel)
                : StubService("dsp::DSP"),
                  m_kernel(kernel),
                  m_mixer(
                      kernel.Base() + DspBase + 0x40000, [&kernel](uint32_t physical, size_t size) -> const uint8_t* {
                          const uint32_t address = VirtualOf(physical);
                          if (address == 0 || size == 0 ||
                              VirtualOf(uint32_t(physical + size - 1)) != address + size - 1)
                              return nullptr;
                          return kernel.Base() + address;
                      })
            {}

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
                    // The state is a halfword: some programs write it from a 4-byte buffer whose top half is stale.
                    Write(ipc.Word(1), ipc.Word(2) >= 2 ? arm::Load<uint16_t>(ipc.Base(), ipc.Word(4)) : 0);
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
            bool m_running = false, m_started = false;
            dsp::Mixer m_mixer;
            SDL_AudioStream* m_resampler = nullptr; // from the DSP's rate to the host's
            std::jthread m_frames; // last: stopped and joined before the rest goes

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
                    m_running = true;
                    if (!m_started) // one thread for good: a sleep then a wake must not start a second
                    {
                        m_started = true;
                        m_frames = std::jthread([this](const std::stop_token& stop) { Frames(stop); });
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

            void Play(const int16_t* samples, int size)
            {
                constexpr uint32_t Reserve = 6, MostQueued = 24; // 32 ms; past 128 ms a frame is dropped
                float stereo[AudioFrameSamples * 2];
                if (m_resampler == nullptr || !SDL_PutAudioStreamData(m_resampler, samples, size))
                    return;
                while (SDL_GetAudioStreamAvailable(m_resampler) >= int(sizeof(stereo)) &&
                       SDL_GetAudioStreamData(m_resampler, stereo, sizeof(stereo)) == int(sizeof(stereo)))
                {
                    float planar[AudioFrameSamples * AudioFrameChannels] = {};
                    for (uint32_t i = 0; i < AudioFrameSamples; i++)
                    {
                        planar[i] = stereo[i * 2];
                        planar[AudioFrameSamples + i] = stereo[i * 2 + 1];
                    }
                    const uint32_t queued = HostAudioQueuedFrames();
                    if (queued == 0) // run dry: a reserve of silence first, or each late frame would be heard
                    {
                        g_underruns++;
                        static constexpr float Silence[AudioFrameSamples * AudioFrameChannels] = {};
                        for (uint32_t i = 0; i < Reserve; i++)
                            HostAudioSubmit(Silence);
                    }
                    if (queued < MostQueued)
                        HostAudioSubmit(planar);
                }
            }

            void Frames(const std::stop_token& stop)
            {
                const SDL_AudioSpec from{ SDL_AUDIO_S16, 2, 32728 }, to{ SDL_AUDIO_F32, 2, 48000 };
                m_resampler = SDL_CreateAudioStream(&from, &to);
                PlatformSetThreadName("3DS sound");
                PlatformSetThreadTimingCritical(uint32_t(Frame.count() / 1000));
                constexpr int MostLate = 5; // frames, less than Play's reserve
                int16_t samples[320];
                auto next = std::chrono::steady_clock::now();
                while (!stop.stop_requested())
                {
                    // A little late (the host busy), it catches up, or the reserve would shrink at each time until the
                    // sound breaks. Later than that the frames missed are gone: a longer burst of interrupts would
                    // keep the program's sound thread on the core.
                    next = std::max(next + Frame, std::chrono::steady_clock::now() - MostLate * Frame);
                    std::this_thread::sleep_until(next);
                    if (hostpause::Paused())
                        continue;
                    std::shared_ptr<Event> event;
                    {
                        std::lock_guard lock(m_lock); // not held while signalling: a request holds the kernel's
                        if (!m_running)
                            continue;
                        if (auto it = m_interrupts.find(2 << 8 | AudioPipe); it != m_interrupts.end())
                            event = it->second;
                    }
                    m_mixer.Frame(samples);
                    g_playing = m_mixer.Playing();
                    Play(samples, sizeof(samples));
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

uint32_t AudioUnderruns() { return ctr::g_underruns; }
uint32_t AudioVoicesActive() { return ctr::g_playing; }
