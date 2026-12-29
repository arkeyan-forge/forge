// The game's reads and writes go through coreinit's asynchronous calls, and it notes a transfer's size only once the call
// has returned. The console's disc takes longer than that; a computer's can answer before, and the size was then read
// unset. The answer waits here for the call that asked for it.
#include "wiiu/guest.h"
#include <mutex>

namespace
{
    std::mutex g_asking;
}

WIIU_ORIGINAL(read__Q2_4Core19igCafeStorageDeviceFPQ2_4Core14igFileWorkItem);
WIIU_HOOK(read__Q2_4Core19igCafeStorageDeviceFPQ2_4Core14igFileWorkItem)
{
    std::lock_guard lock(g_asking);
    WIIU_CALL_ORIGINAL(read__Q2_4Core19igCafeStorageDeviceFPQ2_4Core14igFileWorkItem);
}

WIIU_ORIGINAL(write__Q2_4Core19igCafeStorageDeviceFPQ2_4Core14igFileWorkItem);
WIIU_HOOK(write__Q2_4Core19igCafeStorageDeviceFPQ2_4Core14igFileWorkItem)
{
    std::lock_guard lock(g_asking);
    WIIU_CALL_ORIGINAL(write__Q2_4Core19igCafeStorageDeviceFPQ2_4Core14igFileWorkItem);
}

WIIU_ORIGINAL(asyncCallback__Q2_4Core19igCafeStorageDeviceSFP8FSClientP10FSCmdBlockiPv);
WIIU_HOOK(asyncCallback__Q2_4Core19igCafeStorageDeviceSFP8FSClientP10FSCmdBlockiPv)
{
    {
        std::lock_guard asked(g_asking);
    }
    WIIU_CALL_ORIGINAL(asyncCallback__Q2_4Core19igCafeStorageDeviceSFP8FSClientP10FSCmdBlockiPv);
}
