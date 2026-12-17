#include "host/player_devices.h"

namespace playerdevices
{
    bool Separated(std::string_view device, std::string_view keyboardPlayer, bool online)
    {
        return !online && (device == "separated" ||
                              (device == "auto" && (keyboardPlayer == "player1" || keyboardPlayer == "player2")));
    }

    Seats Automatic()
    {
        Seats seats;
        for (int user = 0; user < MaxUsers; user++)
            seats.user[user] = { user == 0, user, user == 0 };
        return seats;
    }

    int Joiner::Press(uint32_t device)
    {
        if (const int seat = SeatOf(device); seat >= 0)
            return seat;
        const int seat = SeatOf(None);
        if (seat >= 0)
            m_seat[seat] = device;
        return seat;
    }

    void Joiner::Remove(uint32_t device)
    {
        if (const int seat = SeatOf(device); seat >= 0)
            m_seat[seat] = None;
    }

    int Joiner::SeatOf(uint32_t device) const
    {
        for (int seat = 0; seat < MaxUsers; seat++)
            if (m_seat[seat] == device)
                return seat;
        return -1;
    }

    int Joiner::SeatOrNext(uint32_t device) const
    {
        const int seat = SeatOf(device);
        return seat >= 0 ? seat : SeatOf(None) >= 0 ? SeatOf(None) : 0;
    }

    Seats Joiner::Assigned(const uint32_t (&pads)[MaxUsers]) const
    {
        playerdevices::Seats seats;
        for (int user = 0; user < MaxUsers; user++)
        {
            Seat& seat = seats.user[user];
            seat.keyboard = m_seat[user] == Keyboard;
            for (int pad = 0; pad < MaxUsers; pad++)
                if (m_seat[user] != None && pads[pad] == m_seat[user])
                    seat.pad = pad;
            seat.alwaysConnected = user == 0 || m_seat[user] != None; // the title needs a first controller
        }
        return seats;
    }
}
