#include "host/toybox/trap_villain.h"
#include <algorithm>

namespace toybox
{
    std::vector<const collection::Villain*> TrapVillains(const collection::Game* game, const collection::Figure& f)
    {
        std::vector<const collection::Villain*> villains;
        if (game == nullptr || f.toy == nullptr || f.toy->category != collection::Category::Trap ||
            f.state == figures::AreaState::Damaged)
            return villains;
        for (const collection::Villain& villain : game->villains)
            if (villain.element == f.toy->element)
                villains.push_back(&villain);
        return villains;
    }

    uint8_t VillainId(const collection::Villain& villain) { return uint8_t(villain.id - figures::VillainResourceBase); }

    uint8_t StepVillain(const std::vector<const collection::Villain*>& villains, uint8_t current, int step)
    {
        auto at = std::find_if(villains.begin(), villains.end(),
            [current](const collection::Villain* villain) { return VillainId(*villain) == current; });
        const int count = int(villains.size()) + 1; // place 0 is none
        const int place = at == villains.end() ? 0 : int(at - villains.begin()) + 1;
        const int next = ((place + step) % count + count) % count;
        return next == 0 ? 0 : VillainId(*villains[size_t(next) - 1]);
    }

    bool KeptEvolved(const figures::TrapStats& stats, uint8_t id)
    {
        for (const figures::TrapVillain& record : stats.villains)
            if (id != 0 && record.id == id)
                return record.questComplete;
        return false;
    }
}
