// [trapteam_wiiu] cheats (docs/runtime/host/cheats.md). The disc's scripts keep the gold, the health and the gates; they call
// their macros by name, so what a cheat changes is a macro's argument, once bound and before the macro runs.
#include "host/cheats.h"
#include "macros.h"
#include "alchemy/wiiu/engine.h"
#include "wiiu/guest.h"
#include <algorithm>
#include <string_view>

namespace
{
    using namespace macros;

    constexpr uint32_t ActorController = 0xE8; // tfbActorInfo's, set on the Skylanders alone
    constexpr uint32_t CheckLeftSide = 0x1C; // the "a . b . c" a check reads, one accessor an object
    constexpr int32_t GoldCap = 65000; // the award macro refuses more

    // The check of an elemental gate's script: is this Skylander's element the gate's?
    bool IsGateCheck(uint32_t check)
    {
        const std::string_view script = NameOf(alchemy::Global("_executingScript__Q2_9tfbScript6OpCode"));
        if (!script.ends_with("/Elemetal_Gate_Template.ai"))
            return false;
        const uint32_t path = g_memory.Read<uint32_t>(check + CheckLeftSide);
        const uint32_t count = path != 0 ? g_memory.Read<uint32_t>(path + ListCount) : 0;
        return count != 0 && NameOf(g_memory.Read<uint32_t>(
                                 g_memory.Read<uint32_t>(path + ListData) + (count - 1) * 4)) == "element icon";
    }

}

void macros::CheatsCalled(uint32_t macro, std::string_view name)
{
    const bool gold = cheats::On(cheats::Gold);
    if (name == "Game - Award Money") // a purchase is a negative amount
    {
        const uint32_t amount = Argument(macro, "amount");
        const double gain = Value(amount);
        if (gold)
            SetValue(amount, gain > 0 ? GoldCap : 0);
        else if (gain > 0)
            SetValue(amount, std::min(gain * cheats::ActiveMultiplier(), double(GoldCap)));
    }
    else if (name == "Game - Award Experience")
    {
        const uint32_t amount = Argument(macro, "amount");
        SetValue(amount, Value(amount) * cheats::ActiveMultiplier());
    }
    else if (name == "Combat - Hurt Creature")
    {
        const uint32_t target = Referred(Argument(macro, "target"));
        if (cheats::On(cheats::Invincible) && target != 0 && g_memory.Read<uint32_t>(target + ActorController) != 0)
            SetValue(Argument(macro, "damage"), 0);
    }
}

// (check): a check that fails jumps over its block, by the count of the next operation.
WIIU_ORIGINAL(execute__Q2_9tfbScript16OpCheckReferenceCFv);
WIIU_HOOK(execute__Q2_9tfbScript16OpCheckReferenceCFv)
{
    if (!cheats::On(cheats::Gates) || !IsGateCheck(ctx.r3.u32))
        return WIIU_CALL_ORIGINAL(execute__Q2_9tfbScript16OpCheckReferenceCFv);
    const uint32_t next = wiiu::SymbolAddress("_PC__Q2_9tfbScript6OpCode");
    const uint32_t inside = g_memory.Read<uint32_t>(next);
    WIIU_CALL_ORIGINAL(execute__Q2_9tfbScript16OpCheckReferenceCFv);
    g_memory.Write<uint32_t>(next, inside);
}
