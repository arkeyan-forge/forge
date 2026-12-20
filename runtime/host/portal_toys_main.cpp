// --portal-toys's loop (docs/runtime/host/portal_toys.md): no guest code, so it also builds alone as arkeyan-portal.
#include "host/portal.h"
#include "host/portal_async.h"
#include "host/portal_backend.h"
#include "host/portal_toys.h"
#include "host/toybox_link.h"
#include "env.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

std::string PortalJsonString(const std::string& text)
{
    std::string json = "\"";
    for (unsigned char c : text)
    {
        if (c == '"' || c == '\\')
            json += { '\\', char(c) };
        else if (c < 0x20)
        {
            char escaped[8];
            snprintf(escaped, sizeof(escaped), "\\u%04X", c);
            json += escaped;
        }
        else
            json += char(c);
    }
    return json + "\"";
}

namespace
{
    std::string Hex(const FigureData& data) { return toyboxlink::ToHex(data.data(), data.size()); }

    bool FromHex(const std::string& hex, FigureData& data)
    {
        return toyboxlink::FromHex(hex, data.data(), data.size());
    }

    // The real portal for --portal-toys: one plugged in now (HID first, then USB), else the first transport there is,
    // waiting for one. ARKEYAN_PORTAL=fake-real: the tests' portal.
    std::unique_ptr<PortalBackend> OpenRealPortal()
    {
        if (const char* mode = arkeyanenv::Get("ARKEYAN_PORTAL"); mode != nullptr && std::string(mode) == "fake-real")
        {
            const char* dumps = arkeyanenv::Get("ARKEYAN_PORTAL_FAKE_REAL");
            return CreateFakeRealPortal(dumps != nullptr ? dumps : "");
        }
        std::unique_ptr<PortalBackend> hid = CreateHidPortal();
        if (hid != nullptr && hid->IsConnected())
            return hid;
        std::unique_ptr<PortalBackend> usb = CreateUsbPortal();
        if (usb != nullptr && usb->IsConnected())
            return usb;
        return hid != nullptr ? std::move(hid) : std::move(usb);
    }
}

int PortalToysMain()
{
    std::unique_ptr<PortalBackend> device = OpenRealPortal();
    if (device == nullptr)
    {
        printf("{\"error\":\"no portal transport\"}\n");
        fflush(stdout);
        return 1;
    }
    const std::string name = device->Name();
    const bool connected = device->IsOpen();
    AsyncPortal portal(std::move(device), connected);
    PortalToys toys(portal);
    printf("{\"portal\":%s}\n", PortalJsonString(name).c_str());
    fflush(stdout);

    // The launcher's commands, one per line; its end (or the launcher's) ends the session and frees the portal.
    std::mutex mutex;
    std::deque<std::string> lines;
    std::atomic<bool> ended{ false };
    std::thread([&mutex, &lines, &ended] {
        char buffer[4096];
        while (fgets(buffer, sizeof(buffer), stdin) != nullptr)
        {
            std::string line = buffer;
            while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
                line.pop_back();
            std::lock_guard lock(mutex);
            lines.push_back(std::move(line));
        }
        ended = true;
    }).detach();

    // Deactivated before the device is let go: the console powered its portal off, a computer keeps USB powered.
    auto finish = [&toys, &portal] {
        toys.Stop();
        portal.Drain(std::chrono::milliseconds(250));
        return 0;
    };
    bool wasConnected = !connected, statusSeen = false;
    for (;;)
    {
        std::deque<std::string> commands;
        {
            std::lock_guard lock(mutex);
            commands.swap(lines);
        }
        for (const std::string& line : commands)
        {
            int slot = -1;
            char hex[2 * sizeof(FigureData) + 1] = {};
            FigureData image{};
            if (line == "quit")
                return finish();
            if (sscanf(line.c_str(), "write %d %2048s", &slot, hex) == 2 && FromHex(hex, image))
            {
                if (!toys.Write(slot, image))
                    printf("{\"wrote\":%d,\"ok\":false}\n", slot);
            }
            else
                printf("{\"error\":%s}\n", PortalJsonString("unknown command: " + line.substr(0, 32)).c_str());
        }
        if (ended && commands.empty())
        {
            std::lock_guard lock(mutex);
            if (lines.empty())
                return finish();
        }
        toys.Pump(PortalToys::Clock::now());
        if (const bool now = portal.IsConnected(); now != wasConnected)
        {
            printf("{\"connected\":%s}\n", now ? "true" : "false");
            wasConnected = now;
        }
        if (toys.StatusSeen() != statusSeen)
        {
            statusSeen = toys.StatusSeen();
            printf("{\"status\":%s}\n", statusSeen ? "true" : "false");
        }
        for (const PortalToys::Event& event : toys.Take())
        {
            using Kind = PortalToys::Event::Kind;
            if (event.kind == Kind::Placed)
                printf("{\"placed\":%d,\"data\":\"%s\"}\n", event.slot, Hex(event.data).c_str());
            else if (event.kind == Kind::Lifted)
                printf("{\"lifted\":%d}\n", event.slot);
            else if (event.kind == Kind::Unreadable)
                printf("{\"unreadable\":%d}\n", event.slot);
            else
                printf("{\"wrote\":%d,\"ok\":%s,\"data\":\"%s\"}\n", event.slot, event.ok ? "true" : "false",
                    Hex(event.data).c_str());
        }
        fflush(stdout);
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
}
