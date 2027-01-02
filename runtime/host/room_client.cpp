#include "host/room_client.h"
#include "host/env.h"
#include "host/toybox_socket.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

namespace roomclient
{
    namespace
    {
        constexpr size_t MaxToasts = 8; // kept while the game cannot show them
        std::atomic<bool> g_started{ false }, g_stop{ false }, g_available{ false };
        std::mutex g_mutex; // everything below
        roomlink::Room g_room;
        bool g_changed = false, g_open = false;
        std::deque<std::string> g_toasts;
        std::string g_outgoing;
        std::thread g_worker;

        void Take(const toyboxlink::Message& message)
        {
            std::lock_guard lock(g_mutex);
            if (roomlink::ParseRoom(message, g_room))
            {
                g_changed = true;
                g_available = true;
            }
            else if (message.verb == "toast" && !message.fields.empty())
            {
                if (g_toasts.size() == MaxToasts)
                    g_toasts.pop_front();
                g_toasts.push_back(message.fields[0]);
            }
            else if (message.verb == "open")
                g_open = true;
        }

        void Work(int port, std::string token, std::string game)
        {
            const toyboxsocket::Handle launcher =
                toyboxsocket::Startup() ? toyboxsocket::Connect(port, 3000) : toyboxsocket::Invalid;
            if (launcher == toyboxsocket::Invalid)
            {
                fprintf(stderr, "[room-link] no launcher answers\n");
                return;
            }
            const char* ended = "the game closes";
            toyboxlink::LineBuffer buffer;
            char data[4096];
            if (!toyboxsocket::Send(launcher,
                    toyboxlink::Format({ "hello", { std::to_string(roomlink::Version), std::move(token), game } })))
                ended = "the launcher stopped reading";
            else
                while (!g_stop)
                {
                    if (toyboxsocket::Wait(&launcher, 1, 25) != 0)
                    {
                        const long got = toyboxsocket::Receive(launcher, data, sizeof(data));
                        if (got <= 0)
                        {
                            ended = "the launcher closed it";
                            break;
                        }
                        buffer.Append(data, size_t(got));
                        std::string line;
                        toyboxlink::Message message;
                        while (buffer.Next(line))
                            if (toyboxlink::Parse(line, message))
                                Take(message);
                        if (buffer.Overflow())
                        {
                            ended = "a line too long";
                            break;
                        }
                    }
                    std::string out;
                    {
                        std::lock_guard lock(g_mutex);
                        out.swap(g_outgoing);
                    }
                    if (!out.empty() && !toyboxsocket::Send(launcher, out))
                    {
                        ended = "the launcher stopped reading";
                        break;
                    }
                }
            g_available = false;
            toyboxsocket::Close(launcher);
            fprintf(stderr, "[room-link] ended: %s\n", ended);
        }
    }

    void Start(const std::string& game)
    {
        const char* address = arkeyanenv::Get(roomlink::Variable);
        int port = 0;
        std::string token;
        if (address == nullptr || !roomlink::ParseAddress(address, port, token) || g_started.exchange(true))
            return;
        g_worker = std::thread(Work, port, std::move(token), game);
        atexit(Stop);
    }

    void Stop()
    {
        if (!g_started || g_stop.exchange(true))
            return;
        if (g_worker.joinable())
            g_worker.join();
    }

    bool Available() { return g_available.load(std::memory_order_relaxed); }

    bool TakeRoom(roomlink::Room& room)
    {
        std::lock_guard lock(g_mutex);
        if (!std::exchange(g_changed, false))
            return false;
        room = g_room;
        return true;
    }

    bool TakeToast(std::string& text)
    {
        std::lock_guard lock(g_mutex);
        if (g_toasts.empty())
            return false;
        text = std::move(g_toasts.front());
        g_toasts.pop_front();
        return true;
    }

    bool TakeOpen()
    {
        std::lock_guard lock(g_mutex);
        return std::exchange(g_open, false);
    }

    void Send(const toyboxlink::Message& message)
    {
        if (!Available())
            return;
        std::lock_guard lock(g_mutex);
        g_outgoing += toyboxlink::Format(message);
    }
}
