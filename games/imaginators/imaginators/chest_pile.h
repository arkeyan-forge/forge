#pragma once

#include "chest_kinds.h"
#include "host/collection/chests.h"
#include "memory.h"
#include <cstdio>
#include <string>

// The chests waiting in the save slot's pile and those the launcher asks for (launcher #152), the same in both editions:
// each gives its pile's address and its way to the game's own award (chests.cpp here and in games/imaginators/imaginators_wiiu).
namespace imaginators
{
    // The pile, a list of chests; a chest's toy id and whether it was opened.
    constexpr uint32_t PileCount = 8, PileItems = 0x14, ChestId = 8, ChestOpened = 0x18;

    inline int PileSize(uint32_t pile) { return pile != 0 ? g_memory.Read<int32_t>(pile + PileCount) : 0; }

    // The chests not opened yet, by kind.
    inline chests::Status ReadPile(uint32_t pile, int slot)
    {
        chests::Status status{ slot, std::vector<int>(ChestKinds.size(), 0), 0 };
        const int count = PileSize(pile);
        const uint32_t items = pile != 0 ? g_memory.Read<uint32_t>(pile + PileItems) : 0;
        for (int i = 0; i < count && items != 0; i++)
        {
            const uint32_t chest = g_memory.Read<uint32_t>(items + 4 * uint32_t(i));
            if (chest == 0 || g_memory.Read<uint8_t>(chest + ChestOpened) != 0)
                continue;
            const int kind = ChestKindOf(g_memory.Read<uint64_t>(chest + ChestId));
            if (kind >= 0)
                status.pile[size_t(kind)]++;
            else
                status.other++;
        }
        return status;
    }

    // The chests the launcher waits to add to `slot`, each through `add(kind)`, the game's award, which makes none when it
    // has no loot for the kind.
    template <typename Pile, typename Add>
    void AddAskedChests(chests::Folder& files, int slot, Pile pile, Add add)
    {
        const std::optional<chests::Request> request = files.Claim(slot, ChestKindNames);
        if (!request)
            return;
        const std::vector<int> plan = chests::Plan(*request, ReadPile(pile(), slot).Total());
        std::string added;
        int total = 0, refused = 0;
        for (size_t i = 0; i < ChestKinds.size(); i++)
        {
            int done = 0;
            for (int n = 0; n < plan[i]; n++)
            {
                const int before = PileSize(pile());
                add(ChestKinds[i]);
                done += PileSize(pile()) == before + 1 ? 1 : 0;
            }
            refused += plan[i] - done;
            total += done;
            if (done > 0)
                added += (added.empty() ? "" : " ") + std::string(ChestKinds[i].name) + "=" + std::to_string(done);
        }
        fprintf(stderr, "[chests] added %d (%s) to slot %d, %d asked, %d past the limit, %d refused by the game\n",
            total, added.c_str(), slot, request->Total(), request->Total() - (total + refused), refused);
    }
}
