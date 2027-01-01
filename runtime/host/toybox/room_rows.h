#pragma once

// The F3 > Online page's rows and when each one shows. No window: ArkeyanRoomLinkTest.
#include "host/room_link.h"

namespace roomrows
{
    enum class Row
    {
        Host,
        Join,
        Friend,
        Ready,
        Start,
        Figures,
        Code,
        ShowCode,
        NewCode,
        Connection,
        Router,
        Cross,
        Leave,
        Count
    };

    inline bool Shown(Row row, const roomlink::Room& room)
    {
        using State = roomlink::Room::State;
        const bool closed = room.state == State::Closed, open = room.state == State::Open;
        switch (row)
        {
        case Row::Host:
        case Row::Join:
        case Row::Router:
        case Row::Cross: return closed;
        case Row::Friend: return !closed;
        case Row::Figures: return open;
        case Row::Ready:
        case Row::Connection: return open && room.friendHere;
        case Row::Start: return open && room.host && room.friendHere;
        case Row::Code: return open && room.host;
        case Row::ShowCode: return open && room.host && !room.code.empty();
        case Row::NewCode: return open && room.host && !room.friendHere; // it opens the room again
        case Row::Leave: return open || room.state == State::Connecting;
        case Row::Count: break;
        }
        return false;
    }

    // The code to read out, in groups a line can be cut between; a room takes it typed with or without its dashes.
    inline std::string Spaced(std::string code)
    {
        for (char& c : code)
            if (c == '-')
                c = ' ';
        return code;
    }

    // The clipboard's text when it can be a room code (letters, digits, dashes and spaces, 20 at least), trimmed.
    inline std::string CodeIn(std::string_view text)
    {
        constexpr std::string_view Blank = " \t\r\n";
        const size_t first = text.find_first_not_of(Blank);
        if (first == std::string_view::npos)
            return {};
        text = text.substr(first, text.find_last_not_of(Blank) - first + 1);
        constexpr std::string_view Letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789- ";
        return text.size() < 20 || text.find_first_not_of(Letters) != std::string_view::npos ? std::string()
                                                                                             : std::string(text);
    }
}
