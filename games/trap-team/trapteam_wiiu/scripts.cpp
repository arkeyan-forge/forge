// The script variables the host follows, read as the scripts assign them: the menu's page, and the portal's screen, which
// the Xbox 360 edition's scripts keep in the same variables (games/trap-team/trapteam/portal_prompt.h).
#include "scripts.h"
#include "macros.h"
#include "alchemy/wiiu/engine.h"
#include "host/portal.h"
#include "wiiu/guest.h"
#include "../trapteam/portal_prompt.h"
#include <atomic>
#include <cstdio>

namespace
{
    // ScriptReference: the object it refers to.
    constexpr uint32_t Object = 0x1C;

    std::atomic<uint32_t> g_mode{ 0 }, g_playerState{ 0 }; // the variables of the portal's screen, once assigned
    std::atomic<uint32_t> g_prompt{ 0 };
    std::atomic<bool> g_menu{ false };

    // The card over a cannon or a chest: the GamePad's has its letters in its geometry, the Pro Controller's in a picture,
    // which glyphs.cpp redraws. global.bld has one right after the other, the game's and the update's.
    constexpr uint32_t NextActor = 0x610;
    uint32_t CardActor(uint32_t actor)
    {
        return macros::NameOf(actor) == "wiiu_ActionButton" &&
                       macros::NameOf(actor + NextActor) == "wiiu_ActionButton_Pro"
                   ? actor + NextActor
                   : actor;
    }

    void PortalChanged()
    {
        const uint32_t mode = g_mode, state = g_playerState;
        const std::string_view modeName = mode != 0 ? macros::NameOf(macros::Referred(mode)) : std::string_view();
        const uint32_t number = state != 0 ? macros::Member(macros::Referred(state), "player number") : 0;
        const uint32_t player = number != 0 ? uint32_t(int32_t(macros::Value(number))) : ~0u;
        const portalprompt::Prompt prompt = trapteam::ClassifyPrompt(modeName, player);
        const uint32_t packed = uint32_t(prompt.kind) | uint32_t(prompt.player) << 8;
        g_prompt = packed;
        if (PortalLogEnabled())
            fprintf(stderr, "[toybox] portal prompt: mode \"%.*s\", player %d\n", int(modeName.size()), modeName.data(),
                int32_t(player));
    }

    void Assigned(uint32_t variable)
    {
        const std::string_view name = macros::NameOf(variable);
        if (name == "current menu")
            g_menu =
                g_memory.Read<uint32_t>(variable + Object) != 0; // the page on screen: the title's, the pause menu's
        else if (name == "cur mode")
            g_mode = variable, PortalChanged();
        else if (name == "cur player state")
            g_playerState = variable, PortalChanged();
    }
}

portalprompt::Prompt scripts::PortalPrompt()
{
    const uint32_t packed = g_prompt;
    return { portalprompt::Kind(packed & 0xFF), int(packed >> 8) };
}

bool scripts::MenuOpen() { return g_menu; }

void scripts::LevelStarted()
{
    g_menu = false;
    g_mode = g_playerState = g_prompt = 0;
}

// (the object, the variable, each by its address): every assignment of an object to a variable.
WIIU_ORIGINAL(__CPR100__setThis__Q2_9tfbScript15ScriptReferenceSFRCQ2_J12J13ScriptVariantRQ2_J12JJ56J);
WIIU_HOOK(__CPR100__setThis__Q2_9tfbScript15ScriptReferenceSFRCQ2_J12J13ScriptVariantRQ2_J12JJ56J)
{
    const uint32_t variable = g_memory.Read<uint32_t>(ctx.r4.u32);
    WIIU_CALL_ORIGINAL(__CPR100__setThis__Q2_9tfbScript15ScriptReferenceSFRCQ2_J12J13ScriptVariantRQ2_J12JJ56J);
    Assigned(variable);
}

// The same, of something a script can place in the level.
WIIU_ORIGINAL(__CPR103__setThis__Q2_9tfbScript18PlacementReferenceSFRCQ2_J12J13ScriptVariantRQ2_J12JJ59J);
WIIU_HOOK(__CPR103__setThis__Q2_9tfbScript18PlacementReferenceSFRCQ2_J12J13ScriptVariantRQ2_J12JJ59J)
{
    const uint32_t value = ctx.r3.u32, object = g_memory.Read<uint32_t>(value);
    const bool card = macros::NameOf(g_memory.Read<uint32_t>(ctx.r4.u32)) == "Action Button Actor";
    if (card)
        g_memory.Write<uint32_t>(value, CardActor(object));
    WIIU_CALL_ORIGINAL(__CPR103__setThis__Q2_9tfbScript18PlacementReferenceSFRCQ2_J12J13ScriptVariantRQ2_J12JJ59J);
    if (card)
        g_memory.Write<uint32_t>(value, object);
}
