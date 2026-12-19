// A creation crystal's Edit rows (host/toybox/creation_rows.h): no font, window or game needed.
#include "host/toybox/creation_rows.h"
#include <algorithm>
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
    using namespace toybox::creation_rows;
    auto has = [](const std::vector<Item>& rows, Row row) {
        return std::any_of(rows.begin(), rows.end(), [row](const Item& item) { return item.row == row; });
    };

    // A made crystal on its Stats tab edits like a Skylander: the tabs, name, level, experience, gold, All and None, then
    // each kind's attack and its mastery, the Soul Gem; no class, element or part. Cancel and Save last.
    std::vector<Item> stats = Rows(true, false, 11, 74);
    CHECK((std::vector<Item>(stats.begin(), stats.begin() + 14) ==
           std::vector<Item>{ { Row::Tab }, { Row::Name }, { Row::Level }, { Row::Experience }, { Row::Gold },
               { Row::AllUpgrades }, { Row::NoUpgrades }, { Row::Attack, 0 }, { Row::Mastered, 0 }, { Row::Attack, 1 },
               { Row::Mastered, 1 }, { Row::Attack, 2 }, { Row::Mastered, 2 }, { Row::Upgrade, 11 } }));
    CHECK(stats.size() == 1 + 6 + 7 + 2);
    CHECK(!has(stats, Row::Class) && !has(stats, Row::Element) && !has(stats, Row::Param));
    CHECK(stats[stats.size() - 2].row == Row::Cancel && stats.back().row == Row::Save);

    // The Advanced tab: the class, the element and every part, none of the Stats rows.
    std::vector<Item> advanced = Rows(true, true, 11, 74);
    CHECK(advanced.size() == 1 + 2 + 74 + 2 && advanced[1].row == Row::Class && advanced[2].row == Row::Element &&
          advanced[3] == (Item{ Row::Param, 0 }) && advanced[76] == (Item{ Row::Param, 73 }));
    CHECK(!has(advanced, Row::Name) && !has(advanced, Row::Upgrade));

    // A blank crystal: its Stats tab is empty (its first creation is made in Advanced).
    CHECK((Rows(false, false, 11, 74) == std::vector<Item>{ { Row::Tab }, { Row::Cancel }, { Row::Save } }));
    CHECK(Rows(false, true, 11, 74).size() == advanced.size());

    printf("%d checks, %d failures\n", g_checks, g_failures);
    puts(g_failures ? "FAIL: creation rows"
                    : "PASS: creation rows: a Stats tab like a Skylander's, the creation in Advanced");
    return g_failures ? 1 : 0;
}
