#pragma once

// The services the 3DS host answers (docs/runtime/3ds/services.md): one object per name, shared by every session to it.
#include "kernel.h"
#include <set>
#include <string>

namespace ctr
{
    class Host; // what the services share with the window: the screens, the inputs, the game file

    // A service the host knows of but does not answer yet: every command succeeds with zeros, logged once.
    class StubService : public Service
    {
    public:
        explicit StubService(std::string name) : m_name(std::move(name)) {}
        const char* Name() const override { return m_name.c_str(); }
        void Request(Kernel& kernel, Ipc& ipc) override;

    protected:
        std::string m_name;
        std::set<uint32_t> m_logged;
        // Logs a command this service does not know, the first time, and answers it as a stub does.
        void Unknown(Ipc& ipc);
    };

    // The services by name, made once each; srv: hands out sessions to them.
    class Services
    {
    public:
        explicit Services(Kernel& kernel, Host& host);
        std::shared_ptr<Service> Get(const std::string& name);

    private:
        Kernel& m_kernel;
        Host& m_host;
        std::map<std::string, std::shared_ptr<Service>> m_made;
        std::mutex m_lock;
    };
}
