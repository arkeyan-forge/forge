// The figure sheet's actions (host/toybox/sheet.h): no font, window or game needed.
#include "host/toybox/sheet.h"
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
    using namespace toybox::sheet;

    // The launcher's shape: Put on the portal, Edit, Favourite, the wheel, More, Details; nothing that edits the figure.
    CHECK((Main({}) == std::vector<Action>{ Action::PutOn, Action::Edit, Action::Favourite, Action::Wheel, Action::More,
                           Action::Details }));
    // A real portal: no Put on; another program holds it: Unlock after it.
    CHECK((Main({ .emulated = false, .busy = true, .wheelPossible = false }) ==
           std::vector<Action>{ Action::Unlock, Action::Edit, Action::Favourite, Action::More, Action::Details }));

    // A swapper or a lone half: Swap halves right under Edit; any other figure has none.
    CHECK((Main({ .swapHalf = true }) == std::vector<Action>{ Action::PutOn, Action::Edit, Action::SwapHalves,
                                             Action::Favourite, Action::Wheel, Action::More, Action::Details }));
    const std::vector<Action> plain = Main({});
    CHECK(std::count(plain.begin(), plain.end(), Action::SwapHalves) == 0);

    // More: the file's actions, no wheel (it is on the sheet, once); Reset only for a figure that keeps progress.
    const std::vector<Action> more = More({});
    CHECK(std::count(more.begin(), more.end(), Action::Wheel) == 0);
    CHECK((more == std::vector<Action>{ Action::Move, Action::Duplicate, Action::BackUp, Action::Restore, Action::Reset,
                       Action::Delete }));
    CHECK((More({ .keepsProgress = false, .wheelPossible = false }) ==
           std::vector<Action>{ Action::Move, Action::Duplicate, Action::BackUp, Action::Restore, Action::Delete }));
    // A creation crystal's Edit is the creation: its name in the lists stays in More.
    CHECK(More({ .creation = true }).front() == Action::Rename);
    CHECK(std::count(more.begin(), more.end(), Action::Rename) == 0);

    // Put on: the figure on Player 1 (seat 0) is not offered Player 1 again as a move; its seat is checked, Take it
    // off last. A seat that would refuse it is left out.
    CHECK((Places({ true, true, false, true }, 0) ==
           std::vector<Place>{ { 0, true }, { 1, false }, { 3, false }, { -1, false } }));
    CHECK((Places({ true, false }, -1) == std::vector<Place>{ { 0, false } }));
    // The seat it sits on stays listed even when the seat would refuse it now (another program took a half).
    CHECK((Places({ false, true }, 0) == std::vector<Place>{ { 0, true }, { 1, false }, { -1, false } }));

    printf("%d checks, %d failures\n", g_checks, g_failures);
    puts(g_failures ? "FAIL: sheet"
                    : "PASS: sheet: the launcher's actions, the wheel on the sheet, the seat it is on checked");
    return g_failures ? 1 : 0;
}
