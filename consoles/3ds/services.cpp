#include "services.h"
#include "host.h"
#include "ipc.h"

namespace ctr
{
    void StubService::Request(Kernel&, Ipc& ipc) { Unknown(ipc); }

    void StubService::Unknown(Ipc& ipc)
    {
        if (m_logged.insert(ipc.Header()).second)
            Kernel::Log("%s: command %08X answered with zeros (%08X %08X %08X)", m_name.c_str(), ipc.Header(),
                ipc.Word(1), ipc.Word(2), ipc.Word(3));
        ipc.Reply(Success, { 0, 0, 0, 0, 0, 0 });
    }

    namespace
    {
        // srv:, the service manager: sessions to the other services by name.
        class ServiceManager : public StubService
        {
        public:
            explicit ServiceManager(Services& services) : StubService("srv:"), m_services(services) {}

            void Request(Kernel& kernel, Ipc& ipc) override
            {
                switch (ipc.Command())
                {
                case 0x0001: // RegisterClient
                    ipc.Reply(Success);
                    break;
                case 0x0002: // EnableNotification -> semaphore
                {
                    auto semaphore = std::make_shared<Semaphore>();
                    semaphore->max = 64;
                    ipc.Reply(Success, {}, { Ipc::CopyHandles(1), kernel.Add(semaphore) });
                    break;
                }
                case 0x0005: // GetServiceHandle(name, 8 bytes; length; flags) -> session
                {
                    char name[9] = {};
                    for (uint32_t i = 0; i < 8; i++)
                        name[i] = char(ipc.Word(1 + i / 4) >> (i % 4 * 8));
                    name[std::min<uint32_t>(ipc.Word(3), 8)] = 0;
                    auto service = m_services.Get(name);
                    if (service == nullptr)
                    {
                        Kernel::Log("srv: GetServiceHandle(\"%s\"): no such service", name);
                        ipc.Reply(0xD8E06406);
                        break;
                    }
                    auto session = std::make_shared<Session>();
                    session->service = std::move(service);
                    Kernel::Log("srv: GetServiceHandle(\"%s\")", name);
                    ipc.Reply(Success, {}, { Ipc::MoveHandles(1), kernel.Add(session) });
                    break;
                }
                case 0x0009: // Subscribe
                case 0x000A: // Unsubscribe
                case 0x000C: // PublishToSubscriber
                    ipc.Reply(Success);
                    break;
                case 0x000B: // ReceiveNotification -> notification
                    ipc.Reply(Success, { 0 });
                    break;
                default: Unknown(ipc);
                }
            }

        private:
            Services& m_services;
        };
    }

    std::shared_ptr<Service> MakeApt(Kernel& kernel, Host& host, const std::string& name);
    std::shared_ptr<Service> MakeDsp(Kernel& kernel, Host& host, const std::string& name);
    std::shared_ptr<Service> MakeFs(Kernel& kernel, Host& host, const std::string& name);
    std::shared_ptr<Service> MakeGsp(Kernel& kernel, Host& host, const std::string& name);
    std::shared_ptr<Service> MakeHid(Kernel& kernel, Host& host, const std::string& name);
    std::shared_ptr<Service> MakeIr(Kernel& kernel, Host& host, const std::string& name);
    std::shared_ptr<Service> MakeSystem(Kernel& kernel, Host& host, const std::string& name);
    std::shared_ptr<Service> MakeY2r(Kernel& kernel, Host& host, const std::string& name);

    Services::Services(Kernel& kernel, Host& host) : m_kernel(kernel), m_host(host) {}

    std::shared_ptr<Service> Services::Get(const std::string& name)
    {
        std::lock_guard lock(m_lock);
        if (auto it = m_made.find(name); it != m_made.end())
            return it->second;
        std::shared_ptr<Service> service;
        if (name == "srv:")
            service = std::make_shared<ServiceManager>(*this);
        for (auto make : { MakeApt, MakeDsp, MakeFs, MakeGsp, MakeHid, MakeIr, MakeSystem, MakeY2r })
            if (service == nullptr)
                service = make(m_kernel, m_host, name);
        if (service == nullptr)
            service = std::make_shared<StubService>(name);
        m_made[name] = service;
        return service;
    }
}
