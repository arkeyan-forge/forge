// The small system services: the console's settings (cfg), its power (ptm), the network answered "not connected"
// (ac). The others the program opens are stubs (services.cpp).
#include "host.h"
#include "ipc.h"
#include "services.h"
#include <cstring>

namespace ctr
{
    namespace
    {
        class Settings : public StubService
        {
        public:
            Settings(const std::string& name, const Host& host) : StubService(name), m_host(host) {}

            void Request(Kernel&, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0001: // GetConfigInfoBlk2(size, block, -, buffer)
                case 0x0401: // GetConfigInfoBlk8 (cfg:s, cfg:i)
                {
                    const uint32_t size = ipc.Word(1), block = ipc.Word(2), address = ipc.Word(4);
                    Block(block, ipc.Base() + address, size);
                    ipc.Reply(Success, {}, { ipc.Word(3), address });
                    break;
                }
                case 0x0002: // SecureInfoGetRegion -> Europe
                    ipc.Reply(Success, { 2 });
                    break;
                case 0x0003: // GenHashConsoleUnique(salt) -> a hash of the console's
                    ipc.Reply(Success, { 0x13572468, 0x0000ACE1 });
                    break;
                case 0x0004: // GetRegionCanadaUSA
                case 0x0005: // GetSystemModel -> an original 3DS
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x0006: // GetModelNintendo2DS -> not a 2DS
                    ipc.Reply(Success, { 1 });
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            const Host& m_host;

            void Block(uint32_t block, uint8_t* out, uint32_t size)
            {
                memset(out, 0, size);
                switch (block)
                {
                case 0x000A0002: // the language
                    out[0] = uint8_t(m_host.language);
                    break;
                case 0x000B0000: // the country: the United Kingdom, then its region
                    if (size >= 4)
                    {
                        out[2] = 1;
                        out[3] = 110;
                    }
                    break;
                case 0x000A0000: // the user's name, UTF-16
                {
                    const char* name = "Player";
                    for (uint32_t i = 0; name[i] && i * 2 + 1 < size; i++)
                        out[i * 2] = uint8_t(name[i]);
                    break;
                }
                case 0x00070001: // the sound output: stereo
                    out[0] = 1;
                    break;
                case 0x000D0000: // the EULA version agreed to
                    if (size >= 4)
                        out[0] = out[1] = 0x7F;
                    break;
                case 0x00050005: // the stereo camera's settings: the usual eight floats
                {
                    const float values[8] = { 62.0f, 289.0f, 76.80000305f, 46.08000183f, 10.0f, 5.0f, 55.58000183f,
                        21.56999969f };
                    memcpy(out, values, std::min<uint32_t>(size, sizeof(values)));
                    break;
                }
                default:
                    if (m_logged.insert(block).second)
                        Kernel::Log("%s: setting block %08X read as zeros", m_name.c_str(), block);
                }
            }
        };

        class Power : public StubService
        {
        public:
            explicit Power(const std::string& name) : StubService(name) {}

            void Request(Kernel&, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0005: // GetAdapterState -> plugged in
                case 0x0006: // GetShellState -> open
                    ipc.Reply(Success, { 1 });
                    break;
                case 0x0007: // GetBatteryLevel -> full
                    ipc.Reply(Success, { 5 });
                    break;
                case 0x0008: // GetBatteryChargeState
                case 0x0009: // GetPedometerState
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x000C: // GetTotalStepCount
                    ipc.Reply(Success, { 0 });
                    break;
                default: Unknown(ipc);
                }
            }
        };
    }

    std::shared_ptr<Service> MakeSystem(Kernel&, Host& host, const std::string& name)
    {
        if (name == "cfg:u" || name == "cfg:s" || name == "cfg:i")
            return std::make_shared<Settings>(name, host);
        if (name == "ptm:u" || name == "ptm:sysm")
            return std::make_shared<Power>(name);
        return nullptr;
    }
}
