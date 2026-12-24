// hid:USER, the inputs: the pad, the circle pad and the touch screen written to shared memory at each vertical
// blank, as the input module's ring of eight entries, and its events signaled.
#include "host.h"
#include "ipc.h"
#include "services.h"
#include <cstring>

namespace ctr
{
    namespace
    {
        constexpr uint32_t CircleRight = 1u << 28, CircleLeft = 1u << 29, CircleUp = 1u << 30, CircleDown = 1u << 31;

        class Input : public StubService
        {
        public:
            Input(Kernel& kernel, Host& host, const std::string& name)
                : StubService(name), m_kernel(kernel), m_host(host)
            {
                m_memory = kernel.NewSharedMemory(0x1000);
                for (auto& event : m_events)
                    event = kernel.NewEvent(ResetType::OneShot);
                host.OnVBlank([this] { Update(); });
            }

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x000A: // GetIPCHandles -> shared memory; pad 0, pad 1, accelerometer, gyroscope, debug pad
                    ipc.Reply(Success, {},
                        { Ipc::CopyHandles(6), kernel.Add(m_memory), kernel.Add(m_events[0]), kernel.Add(m_events[1]),
                            kernel.Add(m_events[2]), kernel.Add(m_events[3]), kernel.Add(m_events[4]) });
                    break;
                case 0x0011: // EnableAccelerometer
                case 0x0012: // DisableAccelerometer
                case 0x0013: // EnableGyroscopeLow
                case 0x0014: // DisableGyroscopeLow
                    ipc.Reply(Success);
                    break;
                case 0x0015: // GetGyroscopeLowRawToDpsCoefficient -> a float
                {
                    const float coefficient = 14.375f;
                    uint32_t bits;
                    memcpy(&bits, &coefficient, 4);
                    ipc.Reply(Success, { bits });
                    break;
                }
                case 0x0017: // GetSoundVolume -> the volume slider
                    ipc.Reply(Success, { 0x3F });
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            Kernel& m_kernel;
            Host& m_host;
            std::shared_ptr<SharedMemory> m_memory;
            std::shared_ptr<Event> m_events[5];
            uint32_t m_index = 0, m_previous = 0;
            uint64_t m_ticks = 0;

            void Update()
            {
                if (m_memory->address == 0)
                    return;
                uint8_t* at = m_kernel.Base() + m_memory->address;
                const int32_t x = m_host.circleX, y = m_host.circleY;
                uint32_t buttons = m_host.buttons;
                buttons |= (x > 41 ? CircleRight : 0) | (x < -41 ? CircleLeft : 0) | (y > 41 ? CircleUp : 0) |
                           (y < -41 ? CircleDown : 0);
                m_index = (m_index + 1) % 8;
                const uint64_t previous = m_ticks;
                m_ticks += 268111856 / 60;

                // The pad: ticks, the ticks before, the latest entry; then the entries.
                memcpy(at + 0x00, &m_ticks, 8);
                memcpy(at + 0x08, &previous, 8);
                const uint32_t entry[4] = { buttons, buttons & ~m_previous, m_previous & ~buttons,
                    uint32_t(uint16_t(int16_t(x))) | uint32_t(uint16_t(int16_t(y))) << 16 };
                memcpy(at + 0x28 + m_index * 0x10, entry, sizeof(entry));
                memcpy(at + 0x1C, &entry[3], 4); // the raw circle pad
                __atomic_store_n(reinterpret_cast<uint32_t*>(at + 0x10), m_index, __ATOMIC_RELEASE);
                m_previous = buttons;

                // The touch screen.
                const bool touching = m_host.touching;
                const uint32_t touch[2] = { touching ? (m_host.touchX & 0xFFFF) | (m_host.touchY & 0xFFFF) << 16 : 0,
                    touching ? 1u : 0u };
                memcpy(at + 0xA8, &m_ticks, 8);
                memcpy(at + 0xB0, &previous, 8);
                memcpy(at + 0xC0, touch, 8);
                memcpy(at + 0xC8 + m_index * 8, touch, 8);
                __atomic_store_n(reinterpret_cast<uint32_t*>(at + 0xB8), m_index, __ATOMIC_RELEASE);

                m_kernel.Signal(*m_events[0]);
                m_kernel.Signal(*m_events[1]);
            }
        };
    }

    std::shared_ptr<Service> MakeHid(Kernel& kernel, Host& host, const std::string& name)
    {
        return name == "hid:USER" || name == "hid:SPVR" ? std::make_shared<Input>(kernel, host, name) : nullptr;
    }
}
