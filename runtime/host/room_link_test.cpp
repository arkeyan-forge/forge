// The online room's link (host/room_link.h) and the game's end of it (host/room_client.h) against a small launcher on the
// loopback, and when the rows of the F3 > Online page show (host/toybox/room_rows.h).
#include "host/room_client.h"
#include "host/toybox/room_rows.h"
#include "host/toybox_socket.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <thread>

namespace
{
    using roomlink::Room;
    using State = Room::State;
    int g_failures = 0;

    void Check(bool condition, const char* what)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL: %s\n", what);
            g_failures++;
        }
    }

    bool WaitFor(const std::function<bool()>& done)
    {
        for (int i = 0; i < 300; i++)
        {
            if (done())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return done();
    }

    Room Sample()
    {
        Room room;
        room.state = State::Open;
        room.host = room.friendHere = room.friendReady = room.cross = true;
        room.router = false;
        room.code = "ABCD-EFGH";
        room.friendName = "Sam";
        room.friendFigures = "Spyro, Eruptor";
        room.connection = "Perfect, 24 ms";
        room.note = "Two lines\nand a\ttab";
        return room;
    }

    void Messages()
    {
        Room room = Sample(), read;
        toyboxlink::Message message;
        std::string line = toyboxlink::Format(roomlink::RoomMessage(room));
        Check(!line.empty() && line.back() == '\n', "a note with a tab and a line break is still sent");
        line.pop_back();
        Check(toyboxlink::Parse(line, message) && roomlink::ParseRoom(message, read), "a room line is read back");
        room.note = "Two lines and a tab";
        Check(read == room, "the same room comes out");

        toyboxlink::Message bad = roomlink::RoomMessage(room);
        bad.fields[0] = "9";
        Check(!roomlink::ParseRoom(bad, read) && read == room, "an unknown state is refused, the room unchanged");
        bad = roomlink::RoomMessage(room);
        bad.fields[1] = "11x0101";
        Check(!roomlink::ParseRoom(bad, read), "flags are 0 or 1");
        bad.fields.resize(3);
        Check(!roomlink::ParseRoom(bad, read), "a short line is refused");

        int port = 0;
        std::string token;
        Check(
            roomlink::ParseAddress(roomlink::FormatAddress(4242, "abc"), port, token) && port == 4242 && token == "abc",
            "the address is read back");
        Check(!roomlink::ParseAddress("0 abc", port, token) && !roomlink::ParseAddress("70000 abc", port, token) &&
                  !roomlink::ParseAddress("12x abc", port, token) && !roomlink::ParseAddress("4242 ", port, token) &&
                  !roomlink::ParseAddress("", port, token),
            "a wrong address is refused");
    }

    void Rows()
    {
        using roomrows::Row;
        using roomrows::Shown;
        for (int state = 0; state < int(State::Count); state++)
            for (const bool host : { false, true })
                for (const bool here : { false, true })
                {
                    Room room;
                    room.state = State(state);
                    room.host = host;
                    room.friendHere = here;
                    int rows = 0;
                    for (int row = 0; row < int(Row::Count); row++)
                        rows += Shown(Row(row), room) ? 1 : 0;
                    Check(rows > 0, "every state has a row to focus");
                }
        Room room;
        Check(Shown(Row::Host, room) && Shown(Row::Join, room) && !Shown(Row::Leave, room), "closed: open or join");
        room.state = State::Open;
        room.host = true;
        Check(Shown(Row::Code, room) && !Shown(Row::ShowCode, room) && Shown(Row::NewCode, room) &&
                  !Shown(Row::Ready, room) && !Shown(Row::Start, room) && !Shown(Row::Host, room),
            "alone in the room: no ready, no start");
        room.code = "ABCD";
        room.friendHere = true;
        Check(Shown(Row::ShowCode, room) && Shown(Row::Ready, room) && Shown(Row::Start, room) &&
                  !Shown(Row::NewCode, room),
            "the friend is in: ready and start, no new code");
        room.host = false;
        Check(!Shown(Row::Start, room) && !Shown(Row::Code, room) && Shown(Row::Ready, room), "a guest does not start");

        Check(roomrows::Spaced("ABCD-2345") == "ABCD 2345", "a code to read out can be cut between its groups");
        const std::string code = "ABCD-EFGH-2345-6789-ABCD";
        Check(roomrows::CodeIn("  " + code + "\n") == code, "a code from the clipboard, trimmed");
        Check(roomrows::CodeIn("hello").empty() && roomrows::CodeIn("").empty() &&
                  roomrows::CodeIn("https://example.org/a/long/address").empty(),
            "another text of the clipboard is not a code");
    }

    void Client()
    {
        Check(toyboxsocket::Startup(), "sockets");
        int port = 0;
        const toyboxsocket::Handle listener = toyboxsocket::Listen(port);
        const std::string address = roomlink::FormatAddress(port, "secret");
#if defined(_WIN32)
        _putenv_s(roomlink::Variable, address.c_str());
#else
        setenv(roomlink::Variable, address.c_str(), 1);
#endif
        roomclient::Start("ssa");
        Check(toyboxsocket::Wait(&listener, 1, 3000) != 0, "the game connects");
        const toyboxsocket::Handle game = toyboxsocket::Accept(listener);
        toyboxlink::LineBuffer buffer;
        auto next = [&](toyboxlink::Message& message) {
            return WaitFor([&] {
                std::string line;
                if (buffer.Next(line))
                    return toyboxlink::Parse(line, message);
                char data[512];
                if (toyboxsocket::Wait(&game, 1, 0) != 0)
                    if (const long got = toyboxsocket::Receive(game, data, sizeof(data)); got > 0)
                        buffer.Append(data, size_t(got));
                return false;
            });
        };
        toyboxlink::Message message;
        Check(next(message) && message.verb == "hello" &&
                  message.fields == std::vector<std::string>{ std::to_string(roomlink::Version), "secret", "ssa" },
            "it says hello with the token and its id");
        Check(!roomclient::Available(), "no page before the launcher's first room");

        const Room room = [] {
            Room r = Sample();
            r.note.clear();
            return r;
        }();
        toyboxsocket::Send(game, toyboxlink::Format(roomlink::RoomMessage(room)) +
                                     toyboxlink::Format({ "toast", { "Sam is ready" } }) +
                                     toyboxlink::Format({ "open", {} }));
        Room read;
        Check(WaitFor([&] { return roomclient::TakeRoom(read); }) && read == room, "the room arrives");
        Check(roomclient::Available() && !roomclient::TakeRoom(read), "the same room is given once");
        std::string toast;
        Check(WaitFor([&] { return roomclient::TakeToast(toast); }) && toast == "Sam is ready", "so does a notice");
        Check(!roomclient::TakeToast(toast), "once");
        Check(
            WaitFor([] { return roomclient::TakeOpen(); }) && !roomclient::TakeOpen(), "and the page asked for, once");

        roomclient::Send({ "join", { "ABCD-EFGH" } });
        Check(next(message) && message.verb == "join" && message.fields == std::vector<std::string>{ "ABCD-EFGH" },
            "the player's action arrives");
        toyboxsocket::Close(game);
        Check(WaitFor([] { return !roomclient::Available(); }), "a launcher that left takes the page with it");
        toyboxsocket::Close(listener);
        roomclient::Stop();
    }
}

int main()
{
    Messages();
    Rows();
    Client();
    if (g_failures == 0)
        printf("PASS: room link\n");
    return g_failures != 0;
}
