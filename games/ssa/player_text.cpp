#include "player_text.h"

#include <atomic>
#include <cctype>

namespace ssaplayers
{
    namespace
    {
        constexpr std::string_view FullWidthTwo = "\xEF\xBC\x92"; // U+FF12; U+FF10 + n is the digit n

        bool IsDigitAt(std::string_view line, size_t at)
        {
            if (at >= line.size())
                return false;
            if (std::isdigit(static_cast<unsigned char>(line[at])))
                return true;
            return line.substr(at, 2) == "\xEF\xBC" && at + 2 < line.size() &&
                   static_cast<unsigned char>(line[at + 2]) >= 0x90 && static_cast<unsigned char>(line[at + 2]) <= 0x99;
        }

        // Whether the character ending just before `at` is a digit (ASCII, or the last byte of a full-width one).
        bool DigitBefore(std::string_view line, size_t at)
        {
            if (at == 0)
                return false;
            if (std::isdigit(static_cast<unsigned char>(line[at - 1])))
                return true;
            return at >= 3 && IsDigitAt(line, at - 3);
        }
    }

    int PromptPlayer(uint32_t key) { return key == Player3Prompt ? 3 : key == Player4Prompt ? 4 : 0; }

    namespace
    {
        std::atomic<int> g_standIn{ 0 };
    }

    void SetPromptStandIn(int player) { g_standIn = player; }

    int PromptStandIn() { return g_standIn; }

    std::string WithPlayerNumber(std::string_view line, int player)
    {
        for (size_t at = 0; at < line.size();)
        {
            const char c = line[at];
            if (c == '&')
            {
                if (at + 1 < line.size() && line[at + 1] == '&')
                {
                    at += 2;
                    continue;
                }
                at++;
                while (at < line.size() && (std::isalnum(static_cast<unsigned char>(line[at])) || line[at] == '_'))
                    at++;
                if (at < line.size() && line[at] == '(')
                {
                    const size_t close = line.find(')', at);
                    at = close == std::string_view::npos ? line.size() : close + 1;
                }
                continue;
            }
            if (c == '$')
            {
                const size_t close = line.find('$', at + 1);
                at = close == std::string_view::npos ? line.size() : close + 1;
                continue;
            }
            const bool ascii = c == '2';
            const bool wide = line.substr(at, FullWidthTwo.size()) == FullWidthTwo;
            const size_t width = ascii ? 1 : wide ? FullWidthTwo.size() : 0;
            if (width != 0 && !DigitBefore(line, at) && !IsDigitAt(line, at + width))
            {
                std::string out(line);
                if (ascii)
                    out[at] = char('0' + player);
                else
                    out[at + 2] = char(0x90 + player);
                return out;
            }
            at++;
        }
        return {};
    }

    std::string OwnLine(int player)
    {
        return "Player " + std::to_string(player) + ", put a Skylander on the Portal of Power";
    }
}
