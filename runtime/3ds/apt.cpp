// APT:U, the applet manager: the program's start (its lock, its events, the wake-up it waits for), with no other
// applet: no HOME menu, no sleep, no software keyboard.
#include "host.h"
#include "ipc.h"
#include "services.h"

namespace ctr
{
    namespace
    {
        constexpr uint32_t NoParameter = 0xC8A0CFEF;
        constexpr uint32_t Application = 0x300, HomeMenu = 0x101;

        class AppletManager : public StubService
        {
        public:
            explicit AppletManager(const std::string& name) : StubService(name) {}

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0001: // GetLockHandle(flags) -> attributes, power button state, lock
                    if (m_lock == 0)
                        m_lock = kernel.Add(std::make_shared<Mutex>());
                    ipc.Reply(Success, { 0, 0 }, { Ipc::CopyHandles(1), m_lock });
                    break;
                case 0x0002: // Initialize(applet id, attributes) -> notification event, parameter event
                    m_notification = kernel.NewEvent(ResetType::OneShot);
                    m_parameter = kernel.NewEvent(ResetType::OneShot);
                    ipc.Reply(
                        Success, {}, { Ipc::CopyHandles(2), kernel.Add(m_notification), kernel.Add(m_parameter) });
                    break;
                case 0x0003: // Enable(attributes): the applet manager wakes the program up
                    m_wakeUp = true;
                    if (m_parameter)
                        kernel.Signal(*m_parameter);
                    ipc.Reply(Success);
                    break;
                case 0x0005: // GetAppletManInfo(position) -> position, requested, HOME menu, current
                    ipc.Reply(Success, { ipc.Word(1), Application, HomeMenu, Application });
                    break;
                case 0x0009: // IsRegistered(applet id)
                    ipc.Reply(Success, { ipc.Word(1) == Application || ipc.Word(1) == HomeMenu ? 1u : 0u });
                    break;
                case 0x000B: // InquireNotification -> none
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x000D: // ReceiveParameter(applet id, size) -> sender, command, size, handle, buffer
                case 0x000E: // GlanceParameter: the same, kept
                {
                    if (!m_wakeUp)
                    {
                        ipc.Reply(NoParameter, { 0, 0, 0 }, { 0, 0, Ipc::StaticBuffer(0, 0), 0 });
                        break;
                    }
                    if (ipc.Command() == 0x000D)
                        m_wakeUp = false;
                    // From the HOME menu: wake up (1), the program's start.
                    ipc.Reply(Success, { HomeMenu, 1, 0 }, { Ipc::CopyHandles(1), 0, Ipc::StaticBuffer(0, 0), 0 });
                    break;
                }
                case 0x000F: // CancelParameter -> whether one was there
                    ipc.Reply(Success, { m_wakeUp ? 1u : 0u });
                    m_wakeUp = false;
                    break;
                case 0x000C: // SendParameter
                case 0x003E: // ReplySleepQuery
                case 0x003F: // ReplySleepNotificationComplete
                case 0x0040: // PrepareToCloseApplication
                case 0x0043: // NotifyToWait
                case 0x004F: // SetAppCpuTimeLimit
                case 0x0055: // SetScreenCapPostPermission
                    ipc.Reply(Success);
                    break;
                case 0x004B: // AppletUtility(utility, input size, output size, ...) -> result
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x0050: // GetAppCpuTimeLimit -> percent
                    ipc.Reply(Success, { 30 });
                    break;
                case 0x0056: // GetScreenCapPostPermission
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x0101: // GetTargetPlatform -> an original 3DS
                case 0x0102: // CheckNew3DS
                case 0x0103: // GetApplicationRunningMode
                    ipc.Reply(Success, { 0 });
                    break;
                case 0x0104: // IsStandardMemoryLayout
                    ipc.Reply(Success, { 1 });
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            uint32_t m_lock = 0;
            std::shared_ptr<Event> m_notification, m_parameter;
            bool m_wakeUp = false;
        };
    }

    std::shared_ptr<Service> MakeApt(Kernel&, Host&, const std::string& name)
    {
        return name == "APT:U" || name == "APT:A" || name == "APT:S" ? std::make_shared<AppletManager>(name) : nullptr;
    }
}
