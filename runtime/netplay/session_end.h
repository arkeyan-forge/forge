#pragma once

#include "netplay/protocol.h"
#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace netplay
{
    inline bool ContinueSolo(bool established, EndReason reason, bool leftLocally)
    {
        return established && !leftLocally &&
               (reason == EndReason::Quit || reason == EndReason::Timeout || reason == EndReason::Transport ||
                   reason == EndReason::Desync);
    }

    class SavePolicy
    {
    public:
        bool Allowed() const { return !m_suppressed.load(std::memory_order_acquire); }
        void End(bool hosting, bool established, EndReason reason, bool leftLocally)
        {
            if (!hosting && ContinueSolo(established, reason, leftLocally))
                m_suppressed.store(true, std::memory_order_release);
        }

    private:
        std::atomic<bool> m_suppressed{ false };
    };

    inline bool WriteOpenOnlineFile(const std::filesystem::path& folder, std::string_view game)
    {
        if (game.empty() || game.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string_view::npos)
            return false;
        std::error_code error;
        if (!folder.empty())
            std::filesystem::create_directories(folder, error);
        if (error)
            return false;
        std::ofstream file(folder / "open-online.txt", std::ios::trunc);
        file << game << '\n';
        file.close();
        return !file.fail();
    }

    class EndScreenClock
    {
    public:
        void Show(uint64_t nowMs)
        {
            if (!m_shown)
            {
                m_shown = true;
                m_start = nowMs;
            }
        }
        bool QuitDue(uint64_t nowMs) const { return m_shown && nowMs >= m_start && nowMs - m_start >= 4000; }

    private:
        bool m_shown = false;
        uint64_t m_start = 0;
    };

    inline const char* ReasonCode(EndReason reason)
    {
        switch (reason)
        {
        case EndReason::None: return "none";
        case EndReason::Protocol: return "protocol";
        case EndReason::Game: return "game";
        case EndReason::Image: return "image";
        case EndReason::Runtime: return "runtime";
        case EndReason::Platform: return "platform";
        case EndReason::Fps: return "fps";
        case EndReason::Seats: return "seats";
        case EndReason::Timeout: return "timeout";
        case EndReason::Desync: return "desync";
        case EndReason::Quit: return "quit";
        case EndReason::Transport: return "transport";
        case EndReason::Invalid: return "invalid";
        case EndReason::Password: return "password";
        }
        return "invalid";
    }
    // Who or what ended the session, for the log's "[netplay] end:" line and the summary of a report.
    inline std::string EndText(EndReason reason, bool fromPeer, bool established, uint64_t silentMs)
    {
        switch (reason)
        {
        case EndReason::Quit: return fromPeer ? "the other player left the game" : "this player left the game";
        case EndReason::Timeout:
            if (!established)
                return "the other player's game never answered";
            if (fromPeer)
                return "the other player heard nothing from this PC and went on alone";
            if (silentMs < 3000)
                return "this player went on alone: the other game answered but did not advance";
            return "the connection was lost: nothing from the other player for " + std::to_string(silentMs / 1000) +
                   " s";
        case EndReason::Desync: return "the two games went apart, beyond repair";
        case EndReason::Transport: return fromPeer ? "the other PC's network failed" : "this PC's network failed";
        case EndReason::Password: return "refused: the two games do not come from the same room (another password)";
        case EndReason::Protocol:
        case EndReason::Runtime: return "refused: the two games are not the same version";
        case EndReason::Game: return "refused: not the same game";
        case EndReason::Image: return "refused: not the same disc edition";
        case EndReason::Platform: return "refused: another system, which a player does not allow";
        case EndReason::Fps: return "refused: not the same frame rate";
        case EndReason::Seats: return "refused: both players host, or both join";
        case EndReason::None:
        case EndReason::Invalid: break;
        }
        return established ? "invalid data between the two games"
                           : "the online game could not start (the lines above say why)";
    }
    // ARKEYAN_NETPLAY_ROOM, what the launcher knows of the room: "<its mark, eight digits> <path>". In words for the log;
    // empty for anything else, so that nothing else can get in it.
    inline std::string RoomText(std::string_view room)
    {
        if (room.size() < 10 || room[8] != ' ' || room.find_first_not_of("0123456789abcdef") != 8)
            return {};
        std::string_view path = room.substr(9);
        const bool router = path.ends_with("+router");
        if (router)
            path.remove_suffix(7);
        const char* words = path == "lan"      ? "same network"
                            : path == "ipv4"   ? "direct over the internet, IPv4"
                            : path == "ipv6"   ? "direct over the internet, IPv6"
                            : path == "tunnel" ? "over the internet through an IPv6 tunnel"
                                               : nullptr;
        if (!words)
            return {};
        return "room " + std::string(room.substr(0, 8)) + ", " + words + (router ? ", port opened on the router" : "");
    }
    inline const char* EndMessage(EndReason reason)
    {
        switch (reason)
        {
        case EndReason::Quit: return "The other player left the game";
        case EndReason::Timeout: return "The other player stopped responding";
        case EndReason::Desync: return "The games went out of sync. Both players continue alone.";
        case EndReason::Transport: return "The connection was lost";
        case EndReason::Invalid: return "The session received invalid data";
        case EndReason::Password: return "The room code is wrong or old";
        default: return "The online session was refused";
        }
    }
    // "Play together again" from the game's banner: the launcher reopens (host) or rejoins (guest) the same room and
    // both start again from the host's save.
    inline bool WriteReplayFile(const std::filesystem::path& folder)
    {
        std::error_code error;
        if (!folder.empty())
            std::filesystem::create_directories(folder, error);
        if (error)
            return false;
        std::ofstream file(folder / "online-replay.txt", std::ios::trunc);
        file << "replay\n";
        file.close();
        return !file.fail();
    }

    inline bool WriteEndFile(const std::filesystem::path& folder, EndReason reason)
    {
        std::error_code error;
        if (!folder.empty())
            std::filesystem::create_directories(folder, error);
        if (error)
            return false;
        std::ofstream file(folder / "online-ended.txt", std::ios::trunc);
        file << "reason=" << ReasonCode(reason) << '\n';
        file.close();
        return !file.fail();
    }
}
