// The game's save tasks can stop it at the save slots, the same race as on Xbox 360 (games/swap-force/swapforce/save_tasks.cpp says why): a
// task starts its thread first and clears the done flag after, so a short task that ends in between is waited for ever.
#include "wiiu/guest.h"
#include <cstdio>

namespace
{
    constexpr uint32_t Busy = 0xB5, Thread = 0xB8, ThreadRunning = 0x10;
}

// (save object) -> whether a task is on; asked every frame
WIIU_ORIGINAL(IsActionPending__9CSaveLoadFv);
WIIU_HOOK(IsActionPending__9CSaveLoadFv)
{
    static const uint32_t done = wiiu::SymbolAddress("m_bWorkerDone__9CSaveLoad");
    const uint32_t save = ctx.r3.u32;
    if (g_memory.Read<uint8_t>(save + Busy) != 0 && g_memory.Read<uint8_t>(done) == 0)
    {
        const uint32_t thread = g_memory.Read<uint32_t>(save + Thread);
        if (thread != 0 && g_memory.Read<uint8_t>(thread + ThreadRunning) == 0)
        {
            fprintf(stderr, "[save] the task's thread ended before its start cleared the done flag: set again\n");
            g_memory.Write<uint8_t>(done, 1);
        }
    }
    WIIU_CALL_ORIGINAL(IsActionPending__9CSaveLoadFv);
}
