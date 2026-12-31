// The levels, by this engine's own path (the later games': engines/alchemy/wiiu/nova/zone.cpp): the menus send the client the name of
// the next zone, and every zone loads through CZone::load.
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
    constexpr uint32_t ZoneName = 8, ZoneIsSubZone = 0xC; // CZone::_name, _isSubZone
    constexpr uint32_t ClientNextMode = 0x4A0, SoloSurvival = 64; // the game mode the next zone starts in

    std::optional<std::string> ZoneOf(const char* variable, std::string_view otherwise)
    {
        const char* value = arkeyanenv::Get(variable);
        return alchemy::BackslashZone(value != nullptr && *value != '\0' ? std::string_view(value) : otherwise);
    }

    // ARKEYAN_LEVEL=<area>/<map> (test aid), in guest memory; 0 without it.
    uint32_t WantedZone()
    {
        static const uint32_t zone = []() -> uint32_t {
            const auto name = ZoneOf("ARKEYAN_LEVEL", "");
            if (!name)
                return 0;
            const uint32_t text = g_memory.SystemAlloc(uint32_t(name->size()) + 1, 4);
            memcpy(g_memory.Translate(text), name->c_str(), name->size() + 1);
            return text;
        }();
        return zone;
    }
}

// (client, zone name, flag): the "loadmap" command, which every change of zone sends. ARKEYAN_LEVEL opens instead of a new game's
// first zone (or of the one ARKEYAN_LEVEL_FROM names).
WIIU_ORIGINAL(loadMap__7CClientFPCcb);
WIIU_HOOK(loadMap__7CClientFPCcb)
{
    if (const uint32_t wanted = WantedZone(); wanted != 0)
    {
        static const std::optional<std::string> from = ZoneOf("ARKEYAN_LEVEL_FROM", nova::FirstZone);
        const auto asked = alchemy::BackslashZone(alchemy::GuestString(ctx.r4.u32));
        if (asked && asked == from)
        {
            fprintf(stderr, "[level] %s instead of %s (ARKEYAN_LEVEL)\n", alchemy::GuestString(wanted).data(),
                asked->c_str());
            ctx.r4.u64 = wanted;
            // An arena's rules exist in its own modes only: the mode Arena Modes > Solo Survival sets.
            if (alchemy::GuestString(wanted).starts_with("multiplayer\\survival\\"))
                g_memory.Write<uint32_t>(ctx.r3.u32 + ClientNextMode, SoloSurvival);
        }
    }
    WIIU_CALL_ORIGINAL(loadMap__7CClientFPCcb);
}

// Every zone, the front end's too, just before it loads.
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
