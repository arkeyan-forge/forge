#include "alchemy/wiiu/nova/objects.h"
#include "alchemy/wiiu/engine.h"
#include "host/portal.h"
#include "memory.h"
#include <chrono>
#include <cstdio>

nova::MagicMoment nova::ReadMagicMoment()
{
    if (g_memory.base == nullptr)
        return {};
    const uint32_t instance = alchemy::Global("_Instance__12CMagicMoment");
    if (instance == 0)
        return {};
    static const uint32_t state = alchemy::FieldOffset("k_magicMomentState__Q2_12CMagicMoment10MetaFields"),
                          reason = alchemy::FieldOffset("k_reason__Q2_12CMagicMoment10MetaFields"),
                          player = alchemy::FieldOffset("k_currentPlayerId__Q2_12CMagicMoment10MetaFields");
    if (state == 0 || reason == 0 || player == 0)
        return {};
    return { g_memory.Read<uint32_t>(instance + state), g_memory.Read<uint32_t>(instance + reason),
        g_memory.Read<uint32_t>(instance + player) };
}

portalprompt::Prompt nova::HeldPrompt(portalprompt::Prompt (*classify)(const MagicMoment& moment))
{
    constexpr std::chrono::milliseconds Hold{ 2500 }; // the Xbox 360 editions' measure
    const MagicMoment moment = ReadMagicMoment();
    static MagicMoment logged{ ~0u, ~0u, ~0u };
    if (PortalLogEnabled() && moment != logged)
        fprintf(stderr, "[toybox] portal prompt: magic moment state %u, player %d, reason %u\n", moment.state,
            int32_t(moment.player), moment.reason);
    logged = moment;
    static portalprompt::Prompt last;
    static std::chrono::steady_clock::time_point since;
    const auto now = std::chrono::steady_clock::now();
    const portalprompt::Prompt prompt = classify(moment);
    if (!(prompt == last))
    {
        last = prompt;
        since = now;
    }
    return now - since >= Hold ? prompt : portalprompt::Prompt{};
}

// CGuiManager has one flag a screen; a third context has the loading's.
bool nova::MenuOpen()
{
    const uint32_t manager = g_memory.base != nullptr ? alchemy::Global("_Instance__11CGuiManager") : 0;
    if (manager == 0)
        return false;
    static const uint32_t active = alchemy::FieldOffset("k_activeContext__Q2_11CGuiManager10MetaFields"),
                          opened = alchemy::FieldOffset("k_menuOpened__Q2_11CGuiManager10MetaFields");
    if (active == 0 || opened == 0)
        return false;
    const auto context = g_memory.Read<uint32_t>(manager + active);
    return context < 2 && g_memory.Read<uint8_t>(manager + opened + context) != 0;
}
