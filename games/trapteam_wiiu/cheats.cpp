// [trapteam_wiiu] cheats (docs/runtime/host/cheats.md). The disc's scripts keep the gold and the health; they call their macros
// by name, so what a cheat changes is a macro's argument, once bound and before the macro runs.
#include "host/cheats.h"
#include "macros.h"
#include <algorithm>
#include <string_view>

namespace
{
    using namespace macros;

    constexpr uint32_t ActorController = 0xE8; // tfbActorInfo's, set on the Skylanders alone
    constexpr int32_t GoldCap = 65000; // the award macro refuses more
}

void macros::CheatsCalled(uint32_t macro, std::string_view name)
{
    const bool gold = cheats::On(cheats::Gold);
    if (name == "Player - Minion - Award Money") // a purchase is a negative amount
    {
        const uint32_t amount = Argument(macro, "amount");
        const double gain = Value(amount);
        if (gold)
            SetValue(amount, gain > 0 ? GoldCap : 0);
        else if (gain > 0)
            SetValue(amount, std::min(gain * cheats::ActiveMultiplier(), double(GoldCap)));
    }
    else if (name == "Player - Minion - Award Experience")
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
