// The levels: which one starts (the Toy Box, the launcher), and ARKEYAN_LEVEL=<map> or <map>/<map> (test aid): the zone that
// opens instead of a new game's first (or of the zone ARKEYAN_LEVEL_FROM names: academy/academy, a continued save's).
#include "alchemy/zone_name.h"
#include "alchemy/wiiu/engine.h"
#include "game.h"
#include "gpu/draw.h"
#include "host/env.h"
#include "nova_game.h"
#include "wiiu/guest.h"
#include <cstdio>
#include <cstring>

namespace
{
    constexpr uint32_t ZoneInfoName = 8; // CZoneInfo::_zoneName

    // The zone asked for by the test aid, in guest memory; 0 without it.
    uint32_t WantedZone()
    {
        static const uint32_t zone = []() -> uint32_t {
            const char* value = arkeyanenv::Get("ARKEYAN_LEVEL");
            if (value == nullptr || *value == '\0')
                return 0;
            const auto name =
                nova::BackslashZones ? alchemy::BackslashZone(value) : alchemy::LevelZone(value, nova::ZonePrefix);
            if (!name)
            {
                fprintf(stderr, "[level] ARKEYAN_LEVEL=%s is not a zone's name\n", value);
                return 0;
            }
            const uint32_t text = g_memory.SystemAlloc(uint32_t(name->size()) + 1, 4);
            memcpy(g_memory.Translate(text), name->c_str(), name->size() + 1);
            return text;
        }();
        return zone;
    }

    // The zone info of a name, 0 without one. Swap Force's engine finds an index first.
    uint32_t FindZone(PPCContext& ctx, uint8_t* base, uint32_t name)
    {
        const uint32_t zones = alchemy::Global("_Instance__15CZoneInfoSystem");
        if (zones == 0)
            return 0;
        if (const uint32_t find = wiiu::SymbolAddress("findZoneInfoByName__15CZoneInfoSystemCFPCc"); find != 0)
            return wiiu::CallGuest(ctx, base, find, { zones, name });
        const uint32_t index = wiiu::SymbolAddress("findZoneIndexByName__15CZoneInfoSystemCFPCc");
        const uint32_t at = wiiu::SymbolAddress("zoneInfoAt__15CZoneInfoSystemCFi");
        return index != 0 && at != 0
                   ? wiiu::CallGuest(ctx, base, at, { zones, wiiu::CallGuest(ctx, base, index, { zones, name }) })
                   : 0;
    }
}

// (client, zone info, mode)
WIIU_ORIGINAL(fadeAndLoadZone__7CClientFPC9CZoneInfoQ2_7CClient13ELoadZoneMode);
WIIU_HOOK(fadeAndLoadZone__7CClientFPC9CZoneInfoQ2_7CClient13ELoadZoneMode)
{
    const uint32_t info = ctx.r4.u32, wanted = WantedZone();
    const char* from = arkeyanenv::Get("ARKEYAN_LEVEL_FROM");
    const std::string_view asked =
        info != 0 ? alchemy::Text(g_memory.Read<uint32_t>(info + ZoneInfoName)) : std::string_view();
    if (wanted != 0 && asked == (from != nullptr && *from != '\0' ? std::string_view(from) : nova::FirstZone))
    {
        const uint32_t found = FindZone(ctx, base, wanted);
        fprintf(stderr, "[level] %s instead of %.*s (ARKEYAN_LEVEL)%s\n", alchemy::GuestString(wanted).data(),
            int(asked.size()), asked.data(), found == 0 ? ": the game has no such zone" : "");
        if (found != 0)
            ctx.r4.u64 = found;
    }
    WIIU_CALL_ORIGINAL(fadeAndLoadZone__7CClientFPC9CZoneInfoQ2_7CClient13ELoadZoneMode);
}

// (map, zone name): every zone, the front end's too, just before it loads.
WIIU_ORIGINAL(LoadMap__4CMapFPCc);
WIIU_HOOK(LoadMap__4CMapFPCc)
{
    const std::string_view zone = alchemy::GuestString(ctx.r4.u32);
    game::LevelStarted(zone);
    if (nova::ZoneEntered != nullptr)
        nova::ZoneEntered(ctx, base, zone);
    gpu::WaitForPipelineList("zone");
    WIIU_CALL_ORIGINAL(LoadMap__4CMapFPCc);
}
