// The achievements. The console has none, but the game kept them as awards (CAccolade), each with its number on the Xbox 360,
// and still completes them: they are recorded as the other games' (host/collection/progress.h), for the launcher and the F3
// menu to show.
#include "engine.h"
#include "host/art/game_art.h"
#include "host/collection/achievements.h"
#include "host/collection/progress.h"
#include "host/toybox.h"
#include "language.h"
#include "wiiu/guest.h"
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>

namespace
{
    constexpr uint32_t Name = 8; // igNamedObject::_name

    // The list the launcher made, with the points and the pictures of the Xbox 360 edition's when the player has that one
    // too. `pictures`: the folder of the pictures.
    achievements::List Listed(std::filesystem::path& pictures)
    {
        pictures = art::CacheFolder("superchargers") / "achievements";
        achievements::List list =
            achievements::ReadCache(art::CacheFolder(ARKEYAN_GAME_ID) / "achievements", TextLanguage());
        achievements::AddRewards(list, achievements::ReadCache(pictures, TextLanguage()));
        return list;
    }

    // The F3 menu's page.
    std::vector<ToyboxAchievementRow> Rows()
    {
        std::filesystem::path pictures;
        const std::vector<progress::Unlock> unlocks = progress::ReadUnlocks(progress::Folder(ARKEYAN_GAME_ID));
        std::vector<ToyboxAchievementRow> rows;
        for (const achievements::Info& info : Listed(pictures).items)
        {
            const auto unlock = std::find_if(
                unlocks.begin(), unlocks.end(), [&](const progress::Unlock& each) { return each.id == info.id; });
            ToyboxAchievementRow row;
            row.points = info.gamerscore;
            row.secret = unlock == unlocks.end() && info.hidden;
            if (unlock != unlocks.end())
                row.unlocked = std::max<int64_t>(unlock->time, 1);
            if (!row.secret)
            {
                row.name = info.name;
                row.description = row.unlocked != 0 || info.lockedDescription.empty() ? info.unlockedDescription
                                                                                      : info.lockedDescription;
            }
            rows.push_back(std::move(row));
        }
        return rows;
    }
    [[maybe_unused]] const bool g_listSet = (ToyboxSetAchievementList(Rows), true);

    void Unlock(uint32_t id, std::string name)
    {
        bool added = false;
        if (!progress::WriteUnlock(progress::Folder(ARKEYAN_GAME_ID), id, int64_t(std::time(nullptr)), &added))
            fprintf(stderr, "[achievement] cannot write the unlock %u\n", id);
        if (!added)
            return;
        fprintf(stderr, "[achievement] unlocked achievement %u (%s)\n", id, name.c_str());
        uint32_t points = 0;
        std::vector<uint8_t> picture;
        std::filesystem::path pictures;
        for (const achievements::Info& info : Listed(pictures).items)
            if (info.id == id)
            {
                name = info.name;
                points = info.gamerscore;
                std::ifstream in(achievements::CachedImage(pictures, info.imageId), std::ios::binary);
                picture.assign(std::istreambuf_iterator<char>(in), {});
            }
        ToyboxAchievement(name, points, std::move(picture));
    }
}

// (award): when it is completed, and for each completed one of a save being loaded.
WIIU_ORIGINAL(unlockRewards__9CAccoladeFv);
WIIU_HOOK(unlockRewards__9CAccoladeFv)
{
    using superchargers::FieldOffset;
    const uint32_t award = ctx.r3.u32;
    WIIU_CALL_ORIGINAL(unlockRewards__9CAccoladeFv);
    const uint32_t players = superchargers::Global("_Instance__13CInputManager");
    const uint32_t number = FieldOffset("k_achievementId__Q2_13CAccoladeData10MetaFields");
    if (players == 0 || number == 0)
        return;
    // As on the Xbox 360, the first player's only.
    if (g_memory.Read<uint32_t>(award + FieldOffset("k_slot__Q2_9CAccolade10MetaFields")) !=
        g_memory.Read<uint32_t>(players + FieldOffset("k_primaryPlayerId__Q2_13CInputManager10MetaFields")))
        return;
    const uint32_t data = g_memory.Read<uint32_t>(award + FieldOffset("k_accoladeData__Q2_9CAccolade10MetaFields"));
    if (data == 0)
        return;
    if (const auto id = g_memory.Read<uint32_t>(data + number); id != 0 && id != UINT32_MAX)
        Unlock(id, std::string(superchargers::Text(g_memory.Read<uint32_t>(data + Name))));
}
