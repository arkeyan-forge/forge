#include "portal_prompt.h"
#include "host/portal.h"
#include "memory.h"
#include "script_objects.h"
#include "host/toybox.h"
#include <cstdio>

namespace
{
    trapteam::script::Global g_portalUi("portal ui");

}

void trapteam::PortalCaption()
{
    using namespace trapteam::script;
    static std::string_view shown;
    const uint32_t ui = g_memory.base != nullptr ? g_portalUi.Get() : 0;
    std::string_view player;
    if (ui != 0)
    {
        const uint32_t state = Target(Member(ui, "cur player state"));
        player = CaptionPlayer(
            NameOf(Target(Member(ui, "cur mode"))), state != 0 ? Value(Member(state, "player number")) : ~0u);
    }
    if (!CaptionNameFlat())
        player = {};
    if (player == shown)
        return;
    shown = player;
    if (player.empty())
        ToyboxSetCaption({}, {});
    else
        ToyboxSetCaption(std::string(player) + "\nPLACE A SKYLANDER ON THE", "TRAPTANIUM PORTAL");
}

portalprompt::Prompt trapteam::ReadPortalPrompt()
{
    using namespace trapteam::script;
    if (g_memory.base == nullptr)
        return {};
    const uint32_t ui = g_portalUi.Get();
    if (ui == 0)
        return {};
    const std::string_view mode = NameOf(Target(Member(ui, "cur mode")));
    const uint32_t state = Target(Member(ui, "cur player state"));
    const uint32_t player = state != 0 ? Value(Member(state, "player number")) : ~0u;
    const portalprompt::Prompt prompt = ClassifyPrompt(mode, player);
    static std::string_view lastMode;
    static uint32_t lastPlayer = ~0u;
    if (PortalLogEnabled() && (mode != lastMode || player != lastPlayer))
        fprintf(
            stderr, "[toybox] portal prompt: mode '%.*s', player %d\n", int(mode.size()), mode.data(), int32_t(player));
    lastMode = mode;
    lastPlayer = player;
    return prompt;
}
