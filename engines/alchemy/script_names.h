#pragma once

#include "memory.h"
#include <cstdint>
#include <string_view>

namespace alchemy
{
    // Whether a script variable's name pointer, as its record holds it (one character in, in Trap Team: `offset` 1),
    // points at `name`. The first character is read first: most names differ there.
    inline bool ScriptNameIs(uint32_t pointer, std::string_view name, uint32_t offset)
    {
        const uint32_t text = pointer - offset;
        if (pointer == 0 || g_memory.Read<uint8_t>(text) != uint8_t(name[0]))
            return false;
        for (size_t i = 1; i <= name.size(); i++)
        {
            const uint8_t c = g_memory.Read<uint8_t>(text + uint32_t(i));
            if (c != (i < name.size() ? uint8_t(name[i]) : 0))
                return false;
        }
        return true;
    }
}
