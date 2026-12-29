// The player's owner id, the same from one session to the next (docs/runtime/host/figures.md, "Owner"): the game takes it when
// a controller is chosen, before its options save is read, and makes a new one each time. It takes it again here once the
// save is read, when the saves' screen looks up the last slot: the save's own id is then found, a new one is saved.
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include <cstdio>

namespace
{
    // The game drops an options save asked for in its first minute, or less than a minute after another, unless this byte of
    // CSaveLoad is set, as its brightness and subtitles menus do.
    constexpr uint32_t SaveOptionsAnyway = 0xAD;
    constexpr uint32_t SaveOptions = 1; // ESaveLoad
}

// (saves, slot out) -> 0 when the options save names one.
WIIU_ORIGINAL(getMostRecentSlot__9CSaveLoadCFRi);
WIIU_HOOK(getMostRecentSlot__9CSaveLoadCFRi)
{
    const uint32_t saves = ctx.r3.u32;
    WIIU_CALL_ORIGINAL(getMostRecentSlot__9CSaveLoadCFRi);
    const uint32_t result = ctx.r3.u32;
    const uint32_t activate = wiiu::SymbolAddress("activateOfflineOwnerId__13CPortalStatusFv");
    const uint32_t portal = alchemy::Global("_Instance__13CPortalStatus");
    if (activate != 0 && portal != 0)
    {
        const bool made = wiiu::CallGuest(ctx, base, activate, { portal }) != 0;
        const uint32_t field = alchemy::FieldOffset("k_offlineOwnerId__Q2_13CPortalStatus10MetaFields");
        const uint32_t id = field != 0 ? g_memory.Read<uint32_t>(portal + field) : 0;
        static uint32_t logged = 0;
        if (id != logged)
            fprintf(stderr, "[owner] the player's owner id: %08X (%s)\n", id, made ? "new" : "the save's");
        logged = id;
        if (const uint32_t save = wiiu::SymbolAddress("beginProcess__9CSaveLoadF9ESaveLoad"); made && save != 0)
        {
            g_memory.Write<uint8_t>(saves + SaveOptionsAnyway, 1);
            wiiu::CallGuest(ctx, base, save, { saves, SaveOptions });
        }
    }
    wiiu::Return(ctx, result);
}
