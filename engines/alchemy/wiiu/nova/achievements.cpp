// The achievements: the game kept the Xbox 360's as awards (CAccolade), each with its number there, and still completes
// them (alchemy/wiiu/awards.h).
#include "alchemy/wiiu/awards.h"
#include "alchemy/wiiu/engine.h"
#include "nova_game.h"
#include "wiiu/guest.h"

namespace
{
    constexpr uint32_t Name = 8; // igNamedObject::_name
    [[maybe_unused]] const bool g_picturesSet = (alchemy::awards::PicturesOf(nova::Xbox360Game), true);
}

// (award): when it is completed, and for each completed one of a save being loaded.
WIIU_ORIGINAL(unlockRewards__9CAccoladeFv);
WIIU_HOOK(unlockRewards__9CAccoladeFv)
{
    using alchemy::FieldOffset;
    const uint32_t award = ctx.r3.u32;
    WIIU_CALL_ORIGINAL(unlockRewards__9CAccoladeFv);
    const uint32_t players = alchemy::Global("_Instance__13CInputManager");
    const uint32_t number = FieldOffset("k_achievementId__Q2_13CAccoladeData10MetaFields");
    if (players == 0 || number == 0)
        return;
    // As on the Xbox 360, the first player's only.
    if (g_memory.Read<uint32_t>(award + FieldOffset("k_slot__Q2_9CAccolade10MetaFields")) !=
        g_memory.Read<uint32_t>(players + FieldOffset("k_primaryPlayerId__Q2_13CInputManager10MetaFields")))
        return;
    const uint32_t data = g_memory.Read<uint32_t>(award + FieldOffset("k_accoladeData__Q2_9CAccolade10MetaFields"));
    if (data == 0)
        return;
    if (const auto id = g_memory.Read<uint32_t>(data + number); id != 0 && id != UINT32_MAX)
        alchemy::awards::Unlock(id, std::string(alchemy::Text(g_memory.Read<uint32_t>(data + Name))));
}
