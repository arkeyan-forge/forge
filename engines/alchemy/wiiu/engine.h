#pragma once

// What the hooks of the Wii U games share: the player's settings, and the engine's objects read by the names of its own class tables, so that
// nothing here depends on the executable (the base game's or its update's, whose classes differ in size).
#include "host/settings.h"
#include <cstdint>
#include <string_view>

namespace alchemy
{
    // The game's settings, read once (its section of launcher.ini, the ARKEYAN_ variables).
    const RuntimeSettings& Settings();

    // The offset of a class's field, from the engine's meta field `symbol` (k_<field>__Q2_<class>10MetaFields, listed in
    // hooks.txt): 0 until the engine has registered its classes.
    uint32_t FieldOffset(const char* symbol);
    // The word at `symbol` (a class's _Instance), 0 when this executable has none.
    uint32_t Global(const char* symbol);
    // The text of an igStringRef; empty for none.
    std::string_view Text(uint32_t stringRef);
    std::string_view GuestString(uint32_t address);
}
