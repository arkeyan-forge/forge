// The script variables the host follows, read as the scripts assign them. The engine and the scripts are those of Giants
// (engines/alchemy/shared/giants_portal_prompt.h), one game later.
#include "scripts.h"
#include "alchemy/wiiu/engine.h"
#include "host/portal.h"
#include "wiiu/guest.h"
#include "alchemy/shared/giants_portal_prompt.h"
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

namespace
{
    using namespace portalprompt;

    // ScriptReference, and the objects it refers to: igNamedObject's name, then the value.
    constexpr uint32_t Name = 8, Value = 0x1C;
    // The message that asks to take a figure off: its Skylander is out of health.
    constexpr std::string_view TakeOff = "304_";

    std::mutex g_portalMutex;
    std::string g_error, g_state; // the portal's message, and the step of its state machine
    std::atomic<uint32_t> g_prompt{ 0 };
    std::atomic<bool> g_arriving{ false }, g_menu{ false }, g_asksToTakeOff{ false };

    void PortalChanged(std::string* what, std::string_view value)
    {
        std::lock_guard lock(g_portalMutex);
        if (*what == value)
            return;
        *what = value;
        const Prompt prompt = ClassifyGiants(g_error, g_state);
        g_prompt = uint32_t(prompt.kind) | uint32_t(prompt.player) << 8;
        g_arriving = GiantsArriving(g_state);
        if (PortalLogEnabled())
            fprintf(stderr, "[toybox] portal prompt: state \"%s\", message \"%s\"\n", g_state.c_str(), g_error.c_str());
    }

    void Assigned(uint32_t variable)
    {
        const std::string_view name = alchemy::Text(g_memory.Read<uint32_t>(variable + Name));
        const uint32_t value = g_memory.Read<uint32_t>(variable + Value);
        const auto valueName = [&] {
            return value != 0 ? alchemy::Text(g_memory.Read<uint32_t>(value + Name)) : std::string_view();
        };
        if (name == "current menu")
            g_menu = value != 0; // the page on screen: the title's, the pause menu's
        else if (name == GiantsErrorVariable)
        {
            const std::string_view error = valueName();
            if (g_asksToTakeOff.exchange(error.starts_with(TakeOff)) && !error.starts_with(TakeOff))
                scripts::FigureTakenOff();
            PortalChanged(&g_error, error);
        }
        else if (name == GiantsStateVariable) // every state machine has one
        {
            if (const std::string_view state = valueName(); state.starts_with(GiantsPortalStatePrefix))
                PortalChanged(&g_state, state);
        }
    }
}

portalprompt::Prompt scripts::PortalPrompt()
{
    const uint32_t packed = g_prompt;
    return { Kind(packed & 0xFF), int(packed >> 8) };
}

bool scripts::FigureArriving() { return g_arriving; }
bool scripts::MenuOpen() { return g_menu; }

void scripts::LevelStarted()
{
    g_menu = false;
    g_asksToTakeOff = false;
    PortalChanged(&g_error, {});
}

// (value, variable): every assignment of an object to a variable.
WIIU_ORIGINAL(__CPR102__setThis__Q2_9tfbScript15ScriptReferenceSFRCQ2_J12J13ScriptVariantPQ2_J12JJ22J);
WIIU_HOOK(__CPR102__setThis__Q2_9tfbScript15ScriptReferenceSFRCQ2_J12J13ScriptVariantPQ2_J12JJ22J)
{
    const uint32_t variable = ctx.r4.u32;
    WIIU_CALL_ORIGINAL(__CPR102__setThis__Q2_9tfbScript15ScriptReferenceSFRCQ2_J12J13ScriptVariantPQ2_J12JJ22J);
    Assigned(variable);
}
