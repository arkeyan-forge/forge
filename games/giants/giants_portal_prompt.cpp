#include "giants_portal_prompt.h"
#include <algorithm>
#include <utility>

namespace portalprompt
{
    Prompt ClassifyGiants(std::string_view errorKey, std::string_view stateName)
    {
        if (errorKey.empty())
            return {};
        bool asks = errorKey.starts_with("203_") || errorKey.starts_with("301_") || errorKey.starts_with("304_");
        if (asks)
            return { Kind::Player, stateName.find(" P2") != std::string_view::npos ? 2 : 1 };
        // 101 TooManyTags_Gen, 102 TooManyMinions, 103 TooManyItems, 105 RemoveItems, 106 RemoveLocations, 111
        // TooManyLocations, 112 ToyDataMismatch, 305 ClearThePortal; 306 ConfirmPVP is a question the buttons answer.
        for (const char* many : { "101_", "102_", "103_", "105_", "106_", "111_", "112_", "305_" })
        {
            if (errorKey.starts_with(many))
                return { Kind::TooMany, 0 };
        }
        return {};
    }

    bool GiantsArriving(std::string_view stateName)
    {
        return stateName.starts_with("Portal Control - Magic Moment - ") &&
               stateName.find(" - Z - ") == std::string_view::npos;
    }

    int GiantsControllerUser(std::string_view name)
    {
        if (!name.starts_with(GiantsControllerPrefix) || name.size() != GiantsControllerPrefix.size() + 1)
            return -1;
        const char number = name.back();
        return number >= '1' && number <= '4' ? number - '1' : -1;
    }

    int GiantsPlayerOfUser(int user, int player1User, int player2User)
    {
        int users[4] = { 0, 1, 2, 3 }; // by player
        const int known[2] = { player1User, player2User };
        for (int player = 0; player < 2; player++)
            if (known[player] >= 0)
                std::swap(users[player], *std::find(users, users + 3, known[player]));
        return int(std::find(users, users + 3, user) - users);
    }

    int GiantsPlayerOfFigure(uint32_t identity, uint32_t player1Figure, uint32_t player2Figure)
    {
        if (identity == 0)
            return -1;
        return identity == player1Figure ? 0 : identity == player2Figure ? 1 : -1;
    }
}
