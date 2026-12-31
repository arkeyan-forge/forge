// The achievements: the awards (CAccolade) keep the Xbox 360's numbers, as in the later games (engines/alchemy/wiiu/nova/
// achievements.cpp), but this engine has no function for a completed one: the progress update sets its "complete" bit.
#include "alchemy/wiiu/awards.h"
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"

namespace
{
    constexpr uint32_t Name = 8; // igNamedObject::_name
    constexpr uint32_t Data = 8, Player = 0x10, Bits = 0x30, Complete = 4; // CAccolade
    constexpr uint32_t PrimaryPlayer = 0x2C; // CInputManager
}

// (award, ...): on progress, and for each award of a save being loaded.
WIIU_ORIGINAL(updateProgress__9CAccoladeFv);
WIIU_HOOK(updateProgress__9CAccoladeFv)
{
    const uint32_t award = ctx.r3.u32;
    WIIU_CALL_ORIGINAL(updateProgress__9CAccoladeFv);
    const uint32_t players = wiiu::SymbolAddress("object__13CInputManager");
    const uint32_t number = alchemy::FieldOffset("k_achievementId__Q2_13CAccoladeData10MetaFields");
    // As on the Xbox 360, the first player's only.
    if ((g_memory.Read<uint8_t>(award + Bits) & Complete) == 0 || players == 0 || number == 0 ||
        g_memory.Read<uint32_t>(award + Player) != g_memory.Read<uint32_t>(players + PrimaryPlayer))
        return;
    const uint32_t data = g_memory.Read<uint32_t>(award + Data);
    if (data == 0)
        return;
    if (const auto id = g_memory.Read<uint32_t>(data + number); id != 0 && id != UINT32_MAX)
        alchemy::awards::Unlock(id, std::string(alchemy::Text(g_memory.Read<uint32_t>(data + Name))));
}
