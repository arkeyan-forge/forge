// See awards.h.
#include "alchemy/wiiu/awards.h"
#include "host/art/game_art.h"
#include "host/collection/achievements.h"
#include "host/collection/progress.h"
#include "host/toybox.h"
#include "language.h"
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>

namespace
{
    const char* g_picturesOf = nullptr;

    // The list the launcher made, with the points and the pictures of the Xbox 360 edition's when the player has that one
    // too. `pictures`: the folder of the pictures.
    achievements::List Listed(std::filesystem::path& pictures)
    {
        achievements::List list =
            achievements::ReadCache(art::CacheFolder(ARKEYAN_GAME_ID) / "achievements", TextLanguage());
        if (g_picturesOf != nullptr)
        {
            pictures = art::CacheFolder(g_picturesOf) / "achievements";
            achievements::AddRewards(list, achievements::ReadCache(pictures, TextLanguage()));
        }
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
}

void alchemy::awards::PicturesOf(const char* game) { g_picturesOf = game; }

void alchemy::awards::Unlock(uint32_t id, std::string name)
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
