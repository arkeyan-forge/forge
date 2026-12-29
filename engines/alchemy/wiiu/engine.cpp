#include "alchemy/wiiu/engine.h"
#include "host/env.h"
#include "host/launcher.h"
#include "wiiu/guest.h"
#include <cstdio>
#include <cstring>

namespace alchemy
{
    const RuntimeSettings& Settings()
    {
        static const RuntimeSettings settings = [] {
            RuntimeSettings read;
            std::vector<std::string> warnings;
            std::string error;
            char program[] = "";
            char* arguments[] = { program, nullptr };
            // What is wrong in them is the program's to say: it reads the same ones.
            ParseSettings(
                LoadLauncherConfig(LauncherConfigPath()), ARKEYAN_GAME_ID,
                [](const char* name) { return arkeyanenv::Get(name); }, 1, arguments, read, warnings, error);
            return read;
        }();
        return settings;
    }

    uint32_t FieldOffset(const char* symbol)
    {
        constexpr uint32_t MetaFieldOffset = 0x10; // igMetaField, a half word
        const uint32_t field = Global(symbol);
        return field != 0 ? g_memory.Read<uint16_t>(field + MetaFieldOffset) : 0;
    }

    uint32_t Global(const char* symbol)
    {
        const uint32_t address = wiiu::SymbolAddress(symbol);
        return address != 0 ? g_memory.Read<uint32_t>(address) : 0;
    }

    std::string_view GuestString(uint32_t address)
    {
        if (address == 0)
            return {};
        const auto* text = static_cast<const char*>(g_memory.Translate(address));
        return { text, strnlen(text, 256) };
    }

    std::string_view Text(uint32_t stringRef)
    {
        // Bit 0 marks a borrowed text, but in the program's own literals, which are always borrowed.
        if (stringRef < Global("_codeStart__4Core") || stringRef >= Global("_codeEnd__4Core"))
            stringRef &= ~1u;
        return GuestString(stringRef);
    }
}
