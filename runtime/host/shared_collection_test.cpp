// The shared collection's pure parts (host/shared_collection.h): which figures count, the notice. No game data.
#include "host/shared_collection.h"
#include <cstdio>

namespace
{
    int g_failures = 0;
    int g_checks = 0;
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);                                               \
        }                                                                                                              \
    } while (0)
}

int main()
{
    collection::Figure figure;
    CHECK(!sharedcollection::Played(figure)); // never on a portal: left out
    figure.uses.push_back({ "ssa", "2026-12-30T10:00:00Z", 3 });
    CHECK(sharedcollection::Played(figure)); // taken by any game, this one included

    CHECK(sharedcollection::NoticeText(1, false) == "Collection: 1 figure added from your other games");
    CHECK(sharedcollection::NoticeText(12, false) == "Collection: 12 figures added from your other games");
    CHECK(sharedcollection::NoticeText(1, true) == "Collection : 1 figurine ajoutée depuis vos autres jeux");
    CHECK(sharedcollection::NoticeText(12, true) == "Collection : 12 figurines ajoutées depuis vos autres jeux");

    fprintf(stderr, "shared collection test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
