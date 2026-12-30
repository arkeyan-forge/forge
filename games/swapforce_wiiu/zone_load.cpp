// Every zone, the front end's too, just before it loads: the later games' CMap::LoadMap (engines/alchemy/wiiu/nova/zone.cpp).
#include "alchemy/wiiu/engine.h"
#include "game.h"
#include "gpu/draw.h"
#include "wiiu/guest.h"

namespace
{
    constexpr uint32_t ZoneName = 8, ZoneIsSubZone = 0xC; // CZone::_name, _isSubZone
}

WIIU_ORIGINAL(load__5CZoneFv);
WIIU_HOOK(load__5CZoneFv)
{
    if (const uint32_t zone = ctx.r3.u32; zone != 0 && g_memory.Read<uint8_t>(zone + ZoneIsSubZone) == 0)
    {
        game::LevelStarted(alchemy::Text(g_memory.Read<uint32_t>(zone + ZoneName)));
        gpu::WaitForPipelineList("zone");
    }
    WIIU_CALL_ORIGINAL(load__5CZoneFv);
}
