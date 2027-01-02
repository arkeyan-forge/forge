#pragma once

// The disc's script macros, called by name, and the objects their arguments are.
#include "wiiu/guest.h"
#include <cstdint>
#include <string_view>

namespace macros
{
    // An object list's count and data; ScriptSet's list.
    constexpr uint32_t ListCount = 8, ListData = 0x14, SetList = 0x18;

    std::string_view NameOf(uint32_t object);
    // The argument `name` of a macro, bound when it is called; 0 for none.
    uint32_t Argument(uint32_t macro, std::string_view name);
    // A number's, 0 for none; and an object reference's object.
    double Value(uint32_t argument);
    void SetValue(uint32_t argument, double value);
    uint32_t Referred(uint32_t argument);
    // The member `name` of a script structure: its definition's operations declare one each, by name and place.
    uint32_t Member(uint32_t structure, std::string_view name);

    // Who follows the macros, each told of a call before the macro runs: cheats.cpp when a cheat is on, and awards.cpp.
    void CheatsCalled(uint32_t macro, std::string_view name);
    void AwardsCalled(uint32_t macro, std::string_view name);
}
