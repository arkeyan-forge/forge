// The client of RecompLauncher's channel (recomp_achievements.h): one JSON object per line, over a named pipe on
// Windows, a socket path elsewhere, or 127.0.0.1 on Android (tcp:<port>:<key>). One worker owns the connection; the
// game's threads only add lines to its queue.
#include "host/recomp_achievements.h"

#include "host/collection/collection.h"
#include "host/collection/json.h"
#include "host/env.h"
#include "host/toybox_socket.h"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string_view>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace recompachievements
{
    namespace
    {
        using collection::Json;
        using namespace std::chrono_literals;

        constexpr auto RetryDelay = 2s;
        constexpr auto ReadDelay = 100ms; // a pipe says nothing when it can be read: it is looked at
        constexpr auto FinishDelay = 1s;
        constexpr size_t MaxLine = size_t(4) << 20;

        struct State
        {
            std::mutex mutex;
            std::condition_variable wake; // the worker: a line to send, or the end
            std::condition_variable ended;
            std::deque<std::string> lines; // not sent yet, oldest first
            std::vector<uint32_t> known; // the unlocks already queued: a title writes the same one again and again
            std::string greeting; // hello and native_list, first on every connection
            bool running = false;
            bool stopping = false;
            bool casualQueued = false;
            int64_t lastEdit = 0; // collection::LastProgressEdit at the start
            bool quiet = false; // said on the connection in use
        };
        // Never destroyed: the worker may still wait on it when the process ends.
        State& Shared()
        {
            static State* state = new State;
            return *state;
        }

        Json Message(const char* type)
        {
            Json message = Json::Object();
            message.Set("t", type);
            return message;
        }

        // Dump's lines joined: a text's own line breaks are escaped, so every one here is its layout's.
        std::string Line(const Json& message)
        {
            const std::string text = message.Dump();
            std::string line;
            for (size_t i = 0; i < text.size(); i++)
            {
                if (text[i] != '\n')
                    line += text[i];
                else
                    while (i + 1 < text.size() && text[i + 1] == ' ')
                        i++;
            }
            return line + '\n';
        }

        std::string NativeLine(uint32_t id, bool earlier)
        {
            Json message = Message("native");
            message.Set("id", int64_t(id));
            if (earlier)
                message.Set("earlier", true);
            return Line(message);
        }

        // Before every new line and every send, so that `casual` keeps its place among the unlocks.
        void QueueCasual(State& state)
        {
            if (state.casualQueued)
                return;
            // Any program's edit: the launcher's Toy Box window writes the figure's file itself.
            if (g_casual == nullptr && collection::LastProgressEdit() != state.lastEdit)
                Casual("figure_edit");
            const char* reason = g_casual.load();
            if (reason == nullptr)
                return;
            state.casualQueued = true;
            Json message = Message("casual");
            message.Set("reason", reason);
            state.lines.push_back(Line(message));
        }

        class Channel
        {
        public:
            Channel() = default;
            ~Channel() { Close(); }
            Channel(const Channel&) = delete;
            Channel& operator=(const Channel&) = delete;

            bool IsOpen() const
            {
#if defined(_WIN32)
                if (m_pipe != INVALID_HANDLE_VALUE)
                    return true;
#endif
                return m_socket != toyboxsocket::Invalid;
            }

            bool Open(const std::string& session)
            {
                if (session.starts_with("tcp:"))
                {
                    const size_t colon = session.find(':', 4);
                    int port = 0;
                    if (colon == std::string::npos ||
                        std::from_chars(session.data() + 4, session.data() + colon, port).ptr !=
                            session.data() + colon ||
                        !toyboxsocket::Startup())
                        return false;
                    m_socket = toyboxsocket::Connect(port, 1000);
                    return IsOpen() && Send(session.substr(colon + 1) + '\n');
                }
#if defined(_WIN32)
                if (!session.starts_with("\\\\.\\pipe\\")) // any other name would open a file
                    return false;
                m_pipe = CreateFileA(session.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                    SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
#else
                sockaddr_un address{};
                address.sun_family = AF_UNIX;
                if (session.size() >= sizeof(address.sun_path))
                    return false;
                memcpy(address.sun_path, session.c_str(), session.size() + 1);
                const int raw = socket(AF_UNIX, SOCK_STREAM, 0);
                if (raw < 0)
                    return false;
                m_socket = raw;
                fcntl(raw, F_SETFD, FD_CLOEXEC);
                const timeval timeout{ 1, 0 };
                setsockopt(raw, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
#if defined(SO_NOSIGPIPE)
                const int noSignal = 1;
                setsockopt(raw, SOL_SOCKET, SO_NOSIGPIPE, &noSignal, sizeof(noSignal));
#endif
                if (connect(raw, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
                    Close();
#endif
                return IsOpen();
            }

            bool Send(std::string_view text)
            {
#if defined(_WIN32)
                if (m_pipe != INVALID_HANDLE_VALUE)
                {
                    DWORD written = 0;
                    return WriteFile(m_pipe, text.data(), DWORD(text.size()), &written, nullptr) != 0 &&
                           written == text.size();
                }
#endif
                return toyboxsocket::Send(m_socket, text);
            }

            // Adds what has come to `text`, without waiting. False once the launcher closed the connection.
            bool Read(std::string& text)
            {
                char data[4096];
#if defined(_WIN32)
                if (m_pipe != INVALID_HANDLE_VALUE)
                {
                    DWORD waiting = 0, got = 0;
                    while (PeekNamedPipe(m_pipe, nullptr, 0, nullptr, &waiting, nullptr) != 0)
                    {
                        if (waiting == 0)
                            return true;
                        if (ReadFile(m_pipe, data, std::min<DWORD>(waiting, sizeof(data)), &got, nullptr) == 0)
                            return false;
                        text.append(data, got);
                    }
                    return false;
                }
#endif
                while (toyboxsocket::Wait(&m_socket, 1, 0) != 0)
                {
                    const long got = toyboxsocket::Receive(m_socket, data, sizeof(data));
                    if (got <= 0)
                        return false;
                    text.append(data, size_t(got));
                }
                return true;
            }

            void Close()
            {
#if defined(_WIN32)
                if (m_pipe != INVALID_HANDLE_VALUE)
                    CloseHandle(m_pipe);
                m_pipe = INVALID_HANDLE_VALUE;
#endif
                toyboxsocket::Close(m_socket);
                m_socket = toyboxsocket::Invalid;
            }

        private:
#if defined(_WIN32)
            HANDLE m_pipe = INVALID_HANDLE_VALUE;
#endif
            toyboxsocket::Handle m_socket = toyboxsocket::Invalid;
        };

        // Takes the whole lines out of `text`; true when one of them is `quiet`, the only message that concerns us (the
        // others are for lists of memory rules).
        bool TakeQuiet(std::string& text)
        {
            bool quiet = false;
            for (size_t end = text.find('\n'); end != std::string::npos; end = text.find('\n'))
            {
                Json message;
                std::string error;
                quiet =
                    (Json::Parse(text.substr(0, end), message, error) && message["t"].AsString() == "quiet") || quiet;
                text.erase(0, end + 1);
            }
            return quiet;
        }

        void Run(const std::string& session)
        {
            State& state = Shared();
            Channel channel;
            std::string received;
            const char* logged = nullptr; // so that the log says each change once
            std::unique_lock lock(state.mutex);
            while (true)
            {
                const bool last = state.stopping;
                QueueCasual(state);
                if (last && state.lines.empty())
                    break;
                lock.unlock();
                bool lost = false;
                if (channel.IsOpen() && (!channel.Read(received) || received.size() > MaxLine))
                {
                    channel.Close();
                    lost = !last; // tried again after RetryDelay
                }
                if (!channel.IsOpen() && !lost)
                {
                    received.clear();
                    const bool open = channel.Open(session) && channel.Send(state.greeting);
                    if (!open)
                        channel.Close();
                    const char* status = open ? "connected" : "no answer, trying again every 2 seconds";
                    if (status != logged)
                        fprintf(stderr, "[achievement] RecompLauncher: %s\n", status);
                    logged = status;
                }
                const bool quiet = TakeQuiet(received);
                lock.lock();
                state.quiet = channel.IsOpen() && (state.quiet || quiet);
                while (channel.IsOpen() && !state.lines.empty())
                {
                    const std::string line = state.lines.front();
                    lock.unlock();
                    const bool sent = channel.Send(line);
                    lock.lock();
                    if (sent)
                        state.lines.pop_front();
                    else
                        channel.Close(); // the line goes again, whole, on the next connection
                }
                if (last)
                    break;
                const bool open = channel.IsOpen();
                state.wake.wait_for(lock, open ? std::chrono::milliseconds(ReadDelay) : RetryDelay,
                    [&] { return state.stopping || (open && !state.lines.empty()); });
            }
            state.quiet = false;
            state.running = false;
            state.ended.notify_all();
        }

        void Queue(State& state, std::string line)
        {
            QueueCasual(state);
            state.lines.push_back(std::move(line));
            state.wake.notify_one();
        }
    }

    void Start(const std::vector<Achievement>& list, const std::vector<uint32_t>& earlier)
    {
        const char* session = arkeyanenv::Get("RL_SESSION");
        if (session == nullptr || *session == 0)
            return;
        State& state = Shared();
        std::lock_guard lock(state.mutex);
        if (state.running)
            return;
        Json hello = Message("hello");
        hello.Set("sdk", 1);
        hello.Set("console", "x360");
        hello.Set("memory", false);
        Json achievements = Json::Array();
        for (const Achievement& achievement : list)
        {
            Json item = Json::Object();
            item.Set("id", int64_t(achievement.id));
            item.Set("title", achievement.title);
            item.Set("description", achievement.description);
            item.Set("gamerscore", int64_t(achievement.gamerscore));
            achievements.Push(std::move(item));
        }
        Json native = Message("native_list");
        native.Set("achievements", std::move(achievements));
        state.greeting = Line(hello) + Line(native);
        state.known = earlier;
        state.lines.clear();
        for (const uint32_t id : earlier)
            state.lines.push_back(NativeLine(id, true));
        state.stopping = state.casualQueued = state.quiet = false;
        state.lastEdit = collection::LastProgressEdit();
        state.running = true;
        std::thread(Run, std::string(session)).detach();
    }

    void Unlocked(uint32_t id)
    {
        State& state = Shared();
        std::lock_guard lock(state.mutex);
        if (!state.running || std::find(state.known.begin(), state.known.end(), id) != state.known.end())
            return;
        state.known.push_back(id);
        Queue(state, NativeLine(id, false));
    }

    void SaveLoaded(uint64_t frame)
    {
        State& state = Shared();
        std::lock_guard lock(state.mutex);
        if (!state.running)
            return;
        Json message = Message("save_loaded");
        message.Set("frame", int64_t(frame));
        Queue(state, Line(message));
    }

    bool LauncherShowsToast()
    {
        State& state = Shared();
        std::lock_guard lock(state.mutex);
        return state.quiet;
    }

    void Finish()
    {
        State& state = Shared();
        std::unique_lock lock(state.mutex);
        state.stopping = true;
        state.wake.notify_one();
        state.ended.wait_for(lock, FinishDelay, [&] { return !state.running; });
    }
}
