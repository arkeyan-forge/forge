// The achievements (alchemy/wiiu/awards.h): the game's own titles, "Captain" and the others, which its scripts check and
// keep in the save.
#include "alchemy/wiiu/awards.h"
#include "macros.h"
#include <algorithm>
#include <cstdlib>
#include <string>

namespace
{
    // `award`: the scripts' structure of a title. Its number is in its text's name, "Accolade_Title_(01)_Captain", as in
    // the launcher's list (host/art/game_text.cpp).
    void Won(uint32_t award)
    {
        constexpr std::string_view Prefix = "Accolade_Title_(";
        const std::string title(macros::NameOf(macros::Referred(macros::Member(award, "title"))));
        const size_t name = title.find(")_");
        const uint32_t number =
            uint32_t(std::strtoul(title.c_str() + std::min(title.size(), Prefix.size()), nullptr, 10));
        static uint32_t recorded = 0; // the scripts ask again at each level, the file once
        if (!title.starts_with(Prefix) || name == std::string::npos || number >= 32 || (recorded >> number & 1) != 0)
            return;
        recorded |= 1u << number;
        alchemy::awards::Unlock(number + 1, title.substr(name + 2));
    }
}

// The check of a title reads its bit in the save, then what it asks for; a title just won is announced.
void macros::AwardsCalled(uint32_t macro, std::string_view name)
{
    static uint32_t checked = 0;
    if (!name.starts_with("Save - "))
        return;
    if (name == "Save - Accolade Check")
        checked = Referred(Argument(macro, "accolade check"));
    else if (name == "Save - Accolade Queue Message")
        Won(Referred(Argument(macro, "accolade struct")));
    else if (name == "Save - Bit Field - Get Bit Field" && checked != 0)
    {
        // The save's titles are one number of 32 bits, the first of its set.
        const uint32_t set = Referred(Argument(macro, "values in"));
        const uint32_t list = set != 0 ? g_memory.Read<uint32_t>(set + SetList) : 0;
        const auto bit = uint32_t(Value(Member(checked, "save bit index")));
        if (list != 0 && g_memory.Read<uint32_t>(list + ListCount) != 0 && bit < 32 &&
            (uint32_t(int64_t(Value(g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(list + ListData))))) >> bit & 1) !=
                0)
            Won(checked);
        checked = 0;
    }
}
