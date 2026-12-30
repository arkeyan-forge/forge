#pragma once

#include "host/collection/collection.h"
#include <string>
#include <vector>

// The shared collection ([collection] share, off by default; docs/runtime/host/collection.md "Shared collection"):
// when a game loads a save, each figure of the collection that a game took (Figure::uses) is marked collected in that
// game's own collection, as if put on its portal there. The game's own code marks it and its next save keeps it. It only
// adds, never writes a figure, and stays off in online play. Each game's hook calls Figures() after its load, then
// Report().
namespace sharedcollection
{
    void SetEnabled(bool enabled);
    // On, and not in an online session.
    bool Enabled();
    // The collection's figures this game reads that some game took; empty when off.
    std::vector<collection::Figure> Figures();
    // After a load: logs the count and, when some were added, shows the notice over the game.
    void Report(int added);

    inline bool Played(const collection::Figure& figure) { return !figure.uses.empty(); }

    // "Collection: 12 figures added from your other games", French with `french`.
    inline std::string NoticeText(int added, bool french)
    {
        const std::string count = std::to_string(added);
        if (french)
            return "Collection : " + count +
                   (added == 1 ? " figurine ajoutée depuis vos autres jeux"
                               : " figurines ajoutées depuis vos autres jeux");
        return "Collection: " + count +
               (added == 1 ? " figure added from your other games" : " figures added from your other games");
    }
}
