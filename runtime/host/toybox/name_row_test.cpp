// A card's name line (host/toybox/name_row.h): no font, window or game needed.
#include "host/toybox/name_row.h"
#include <cstdio>

namespace
{
    int g_checks, g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)
}

int main()
{
    using namespace toybox::name_row;
    const float icon = 18, gap = 4;

    // The icons and their gaps take the name's room: two with a type icon, one without.
    CHECK(Room(160, icon, gap, true) == 160 - 2 * (icon + gap));
    CHECK(Room(160, icon, gap, false) == 160 - (icon + gap));

    // A short name with a type icon: element, gap, name, gap, type, the group centred on the card.
    Row row = Place(100, 60, icon, gap, true);
    CHECK(row.element == 100 - (60 + 2 * (icon + gap)) / 2);
    CHECK(row.name == row.element + icon + gap);
    CHECK(row.type == row.name + 60 + gap);
    CHECK(row.type + icon - 100 == 100 - row.element);

    // No type icon: the element icon and the name are centred together.
    Row alone = Place(100, 60, icon, gap, false);
    CHECK(alone.element == 100 - (60 + icon + gap) / 2);
    CHECK(alone.name + 60 - 100 == 100 - alone.element);

    // A name cut to its room fills the card's text width exactly.
    const float room = Room(160, icon, gap, true);
    Row cut = Place(100, room, icon, gap, true);
    CHECK(cut.element == 100 - 160 / 2.0f);
    CHECK(cut.type + icon == 100 + 160 / 2.0f);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    puts(g_failures ? "FAIL: card name line" : "PASS: card name line: room, centred group, with and without type icon");
    return g_failures ? 1 : 0;
}
