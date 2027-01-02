// The achievements (alchemy/wiiu/awards.h). The scripts give one by its number, the Xbox 360 edition's, to the engine's
// `achievement` variable, which nothing reads on this console.
#include "alchemy/wiiu/awards.h"
#include "wiiu/guest.h"
#include <string>

namespace
{
    constexpr uint32_t MaxAchievements = 64;

    const bool g_picturesSet = (alchemy::awards::PicturesOf("trapteam"), true);
}

// (value, variable): `system.achievement = number`.
WIIU_ORIGINAL(__CPR108__setAchievementFromVariant__Q2_9tfbScript6SystemSFRCQ2_J30J13ScriptVariantRQ2_J30JJ64J);
WIIU_HOOK(__CPR108__setAchievementFromVariant__Q2_9tfbScript6SystemSFRCQ2_J30J13ScriptVariantRQ2_J30JJ64J)
{
    static uint64_t given = 0;
    const uint32_t number = g_memory.Read<uint32_t>(ctx.r3.u32);
    WIIU_CALL_ORIGINAL(__CPR108__setAchievementFromVariant__Q2_9tfbScript6SystemSFRCQ2_J30J13ScriptVariantRQ2_J30JJ64J);
    if (number == 0 || number >= MaxAchievements || (given >> number & 1) != 0)
        return;
    given |= uint64_t(1) << number;
    alchemy::awards::Unlock(number, "Achievement " + std::to_string(number));
}
