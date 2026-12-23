// Checks the client of RecompLauncher's channel (host/recomp_achievements.h) against a small launcher of this test: a
// named pipe on Windows, a socket path elsewhere, and 127.0.0.1 with its key on both (Android's). No game data.
// usage: ArkeyanRecompAchievementsTest
#include "host/collection/collection.h"
#include "host/collection/json.h"
#include "host/complete_save.h"
#include "host/recomp_achievements.h"
#include "host/toybox_socket.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace
{
    int g_checks = 0, g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    using collection::Json;
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;

    void SetSession(const std::string& value)
    {
#if defined(_WIN32)
        _putenv_s("RL_SESSION", value.c_str());
#else
        setenv("RL_SESSION", value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    template <typename Condition>
    bool Within(std::chrono::milliseconds time, Condition condition)
    {
        for (const auto end = Clock::now() + time; Clock::now() < end; std::this_thread::sleep_for(5ms))
            if (condition())
                return true;
        return condition();
    }

    // The launcher's side, one connection at a time.
    class Launcher
    {
    public:
        explicit Launcher(bool tcp) : m_tcp(tcp)
        {
            if (tcp)
            {
                toyboxsocket::Startup();
                m_listener = toyboxsocket::Listen(m_port);
                return;
            }
            const std::string unique = std::to_string(Clock::now().time_since_epoch().count());
#if defined(_WIN32)
            m_path = "\\\\.\\pipe\\ArkeyanRecompAchievementsTest-" + unique;
            m_pipe = CreateNamedPipeA(
                m_path.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
#else
            m_path = (std::filesystem::temp_directory_path() / ("ara-" + unique)).string();
            sockaddr_un address{};
            address.sun_family = AF_UNIX;
            snprintf(address.sun_path, sizeof(address.sun_path), "%s", m_path.c_str());
            m_listener = socket(AF_UNIX, SOCK_STREAM, 0);
            CHECK(bind(int(m_listener), reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
            CHECK(listen(int(m_listener), 1) == 0);
#endif
        }
        ~Launcher()
        {
            Drop();
#if defined(_WIN32)
            if (m_pipe != INVALID_HANDLE_VALUE)
                CloseHandle(m_pipe);
#else
            if (!m_tcp)
                unlink(m_path.c_str());
#endif
            toyboxsocket::Close(m_listener);
        }
        Launcher(const Launcher&) = delete;
        Launcher& operator=(const Launcher&) = delete;

        std::string Session() const { return m_tcp ? "tcp:" + std::to_string(m_port) + ":the-key" : m_path; }

        // The game's next connection, with its key read; false after `time`.
        bool Accept(std::chrono::milliseconds time)
        {
            m_text.clear();
#if defined(_WIN32)
            if (!m_tcp)
                return m_connected = Within(time, [&] {
                    DWORD waiting = 0;
                    return PeekNamedPipe(m_pipe, nullptr, 0, nullptr, &waiting, nullptr) != 0;
                });
#endif
            if (toyboxsocket::Wait(&m_listener, 1, int(time.count())) == 0)
                return false;
#if defined(_WIN32)
            m_socket = toyboxsocket::Accept(m_listener);
#else
            m_socket = m_tcp ? toyboxsocket::Accept(m_listener) : accept(int(m_listener), nullptr, nullptr);
#endif
            m_connected = m_socket != toyboxsocket::Invalid;
            return m_connected && (!m_tcp || NextLine() == "the-key");
        }

        void Say(const std::string& line)
        {
#if defined(_WIN32)
            if (!m_tcp)
            {
                DWORD written = 0;
                WriteFile(m_pipe, line.data(), DWORD(line.size()), &written, nullptr);
                return;
            }
#endif
            toyboxsocket::Send(m_socket, line);
        }

        // The next line, without its end; empty when none comes in 3 seconds.
        std::string NextLine(std::chrono::milliseconds time = 3000ms)
        {
            Within(time, [&] {
                Receive();
                return m_text.find('\n') != std::string::npos;
            });
            const size_t end = m_text.find('\n');
            if (end == std::string::npos)
                return {};
            std::string line = m_text.substr(0, end);
            m_text.erase(0, end + 1);
            return line;
        }

        Json Next()
        {
            Json message;
            std::string error;
            CHECK(Json::Parse(NextLine(), message, error));
            return message;
        }

        void Drop()
        {
            if (!m_connected)
                return;
            m_connected = false;
#if defined(_WIN32)
            if (!m_tcp)
            {
                DisconnectNamedPipe(m_pipe);
                // Listening again: a client can open the instance from here on, without a wait on it.
                DWORD mode = PIPE_NOWAIT;
                SetNamedPipeHandleState(m_pipe, &mode, nullptr, nullptr);
                ConnectNamedPipe(m_pipe, nullptr);
                mode = PIPE_WAIT;
                SetNamedPipeHandleState(m_pipe, &mode, nullptr, nullptr);
                return;
            }
#endif
            toyboxsocket::Close(m_socket);
            m_socket = toyboxsocket::Invalid;
        }

    private:
        void Receive()
        {
            char data[4096];
#if defined(_WIN32)
            if (!m_tcp)
            {
                DWORD waiting = 0, got = 0;
                if (PeekNamedPipe(m_pipe, nullptr, 0, nullptr, &waiting, nullptr) != 0 && waiting != 0 &&
                    ReadFile(m_pipe, data, sizeof(data), &got, nullptr) != 0)
                    m_text.append(data, got);
                return;
            }
#endif
            if (toyboxsocket::Wait(&m_socket, 1, 0) != 0)
                if (const long got = toyboxsocket::Receive(m_socket, data, sizeof(data)); got > 0)
                    m_text.append(data, size_t(got));
        }

        bool m_tcp;
        bool m_connected = false;
        int m_port = 0;
        std::string m_path, m_text;
        toyboxsocket::Handle m_listener = toyboxsocket::Invalid, m_socket = toyboxsocket::Invalid;
#if defined(_WIN32)
        HANDLE m_pipe = INVALID_HANDLE_VALUE;
#endif
    };

    const std::vector<recompachievements::Achievement> g_list = { { 2, "Hello \"you\"", "Line one\nline two", 5 },
        { 7, "Succès", "", 10 }, { 9, "Third", "", 20 }, { 11, "Fourth", "", 25 } };

    void CheckGreeting(Launcher& launcher)
    {
        const Json hello = launcher.Next();
        CHECK(hello["t"].AsString() == "hello" && hello["console"].AsString() == "x360" && hello.Has("sdk") &&
              hello.Has("memory") && !hello["memory"].AsBool(true));
        const Json native = launcher.Next();
        CHECK(native["t"].AsString() == "native_list" && native["achievements"].Items().size() == g_list.size());
        if (native["achievements"].Items().size() != g_list.size())
            return;
        const Json& first = native["achievements"].Items()[0];
        CHECK(first["id"].AsInt() == 2 && first["title"].AsString() == g_list[0].title &&
              first["description"].AsString() == g_list[0].description && first["gamerscore"].AsInt() == 5);
        CHECK(native["achievements"].Items()[1]["title"].AsString() == g_list[1].title);
    }

    bool IsUnlock(const Json& message, int64_t id, bool earlier)
    {
        return message["t"].AsString() == "native" && message["id"].AsInt() == id &&
               message["earlier"].AsBool() == earlier;
    }

    void Session(bool tcp)
    {
        recompachievements::g_casual = nullptr;
        Launcher launcher(tcp);
        SetSession(launcher.Session());
        recompachievements::Start(g_list, { 2 });
        CHECK(launcher.Accept(3000ms));
        CheckGreeting(launcher);
        CHECK(IsUnlock(launcher.Next(), 2, true));

        // The launcher shows the toast once it said so.
        CHECK(!recompachievements::LauncherShowsToast());
        launcher.Say("{\"t\":\"list\",\"achievements\":[]}\n{\"t\":\"qui");
        launcher.Say("et\"}\n");
        CHECK(Within(2000ms, [] { return recompachievements::LauncherShowsToast(); }));

        // In order; one unlocked before or written twice by the title is not sent again.
        recompachievements::SaveLoaded(1234);
        recompachievements::Unlocked(2);
        recompachievements::Unlocked(7);
        recompachievements::Unlocked(7);
        const Json loaded = launcher.Next();
        CHECK(loaded["t"].AsString() == "save_loaded" && loaded["frame"].AsInt() == 1234);
        CHECK(IsUnlock(launcher.Next(), 7, false));
        CHECK(launcher.NextLine(300ms).empty());

        // The launcher goes: our own toast is back, and what happens meanwhile waits for the next connection, `casual`
        // between the unlock before the cheat and the one after it.
        launcher.Drop();
        CHECK(Within(2000ms, [] { return !recompachievements::LauncherShowsToast(); }));
        recompachievements::Unlocked(9);
        recompachievements::Casual("cheats");
        completesave::Completed();
        recompachievements::Unlocked(11);
        CHECK(launcher.Accept(5000ms));
        CheckGreeting(launcher);
        CHECK(IsUnlock(launcher.Next(), 9, false));
        const Json casual = launcher.Next();
        CHECK(casual["t"].AsString() == "casual" && casual["reason"].AsString() == "cheats");
        CHECK(IsUnlock(launcher.Next(), 11, false));

        // The end sends what waits; said once, `casual` is not repeated.
        recompachievements::SaveLoaded(5);
        recompachievements::Finish();
        CHECK(launcher.Next()["t"].AsString() == "save_loaded");
        CHECK(launcher.NextLine(200ms).empty());
    }

    // A cheat on from the start, before the connection: said with no unlock to carry it.
    void CasualFromTheStart()
    {
        recompachievements::g_casual = nullptr;
        recompachievements::Casual("cheats");
        Launcher launcher(true);
        SetSession(launcher.Session());
        recompachievements::Start(g_list, {});
        CHECK(launcher.Accept(3000ms));
        CheckGreeting(launcher);
        CHECK(launcher.Next()["t"].AsString() == "casual");
        recompachievements::Finish();
    }

    // A figure edited by any program that shares the collection (the launcher's Toy Box window writes the file itself):
    // its progress makes the session Casual, not its name or its hat, nor what was edited before the start.
    void FigureEdited()
    {
        const std::filesystem::path folder = collection::Folder();
        std::filesystem::create_directories(folder);
        const std::string path = collection::Create(16);
        collection::Figure figure;
        CHECK(collection::Read(path, figure));
        figure.stats.gold = 100;
        CHECK(collection::WriteStats(path, figure.stats));

        recompachievements::g_casual = nullptr;
        Launcher launcher(true);
        SetSession(launcher.Session());
        recompachievements::Start(g_list, {});
        CHECK(launcher.Accept(3000ms));
        CheckGreeting(launcher);
        CHECK(collection::Read(path, figure));
        figure.stats.giantsHat = 5;
        CHECK(collection::WriteStats(path, figure.stats) && collection::SetNickname(path, "Ace"));
        FigureData played = figures::CreateFigure(16);
        CHECK(collection::Read(path, figure));
        figure.stats.gold = 300;
        figures::WriteStats(played, figure.stats);
        CHECK(collection::WriteRealCopy(path, played)); // the game's own write
        CHECK(launcher.NextLine(500ms).empty());

        figure.stats.gold = 65000;
        CHECK(collection::WriteStats(path, figure.stats));
        recompachievements::Unlocked(7);
        const Json casual = launcher.Next();
        CHECK(casual["t"].AsString() == "casual" && casual["reason"].AsString() == "figure_edit");
        CHECK(IsUnlock(launcher.Next(), 7, false));
        recompachievements::Finish();
        std::filesystem::remove_all(folder);
    }

    // No session, or a name that is not a channel's: no connection, and the game never waits.
    void NoSession()
    {
        Launcher launcher(true);
        SetSession("");
        recompachievements::Start(g_list, { 2 });
        recompachievements::Unlocked(7);
        recompachievements::SaveLoaded(1);
        CHECK(!launcher.Accept(300ms) && !recompachievements::LauncherShowsToast());
        const auto begin = Clock::now();
        recompachievements::Finish();
        CHECK(Clock::now() - begin < 500ms);

        const std::filesystem::path file = std::filesystem::temp_directory_path() / "arkeyan-recomp-achievements-test";
        for (const std::string& session : { std::string("tcp:1:key"), std::string("tcp:x:key"), std::string("tcp:"),
                 file.string(), std::string(500, 'x') })
        {
            SetSession(session);
            recompachievements::Start(g_list, { 2 });
            const auto start = Clock::now();
            recompachievements::Unlocked(7);
            CHECK(Clock::now() - start < 500ms);
            recompachievements::Finish();
            CHECK(Clock::now() - start < 2500ms);
        }
        CHECK(!std::filesystem::exists(file));
    }
}

int main()
{
    const std::string collection =
        (std::filesystem::temp_directory_path() /
            ("arkeyan-recomp-collection-" + std::to_string(Clock::now().time_since_epoch().count())))
            .string();
#if defined(_WIN32)
    _putenv_s("ARKEYAN_COLLECTION", collection.c_str());
#else
    setenv("ARKEYAN_COLLECTION", collection.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    NoSession();
    Session(false);
    Session(true);
    CasualFromTheStart();
    FigureEdited();
    printf("%d checks, %d failures\n", g_checks, g_failures);
    puts(g_failures ? "FAIL: RecompLauncher's channel" : "PASS: RecompLauncher's channel");
    return g_failures ? 1 : 0;
}
