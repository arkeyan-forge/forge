// This engine makes a heap and its pool in one go (engines/alchemy/wiiu/nova/heap_guard.cpp).
#include "alchemy/wiiu/nova/heap_guard.h"
#include "wiiu/guest.h"

// (memory, bytes) -> the heap
WIIU_ORIGINAL(tlsf_create);
WIIU_HOOK(tlsf_create)
{
    nova::HeapPoolMade(ctx.r3.u32, ctx.r4.u32);
    WIIU_CALL_ORIGINAL(tlsf_create);
}
