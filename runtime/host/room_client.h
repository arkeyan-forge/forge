#pragma once

// The game's end of the online room's link (host/room_link.h): a thread that talks to the launcher behind the game, and
// what the F3 > Online page reads and asks.
#include "host/room_link.h"
#include <string>

namespace roomclient
{
    // Connects to the launcher named by ARKEYAN_ROOM_LINK; nothing without it (a game started by hand, Android).
    void Start(const std::string& game);
    void Stop();
    // The launcher answered and is still there: the page can be offered.
    bool Available();
    // The room as the launcher last said it; false when it has not changed since the last call.
    bool TakeRoom(roomlink::Room& room);
    // A notice of the launcher ("Sam joined the room"); false when there is none.
    bool TakeToast(std::string& text);
    bool TakeOpen(); // the launcher asks for the page
    void Send(const toyboxlink::Message& message);
}
