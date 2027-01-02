// A figure with every upgrade in Spyro's Adventure (games/spyros-adventure/ssa/upgrades.h): the count of other Skylanders kept in the
// same word does not hide it. No game data: ./ArkeyanSsaUpgradesTest
#include "upgrades.h"
#include <cstdio>

int main()
{
    int failures = 0;
    auto expect = [&](uint32_t word, bool complete) {
        if (ssaupgrades::Complete(word) == complete)
            return;
        fprintf(stderr, "FAIL 0x%X: %s expected\n", unsigned(word), complete ? "complete" : "not complete");
        failures++;
    };
    expect(0x1FF, true);
    expect(0x2FF, true);
    expect(0x9FF, true); // one other Skylander of the element
    expect(0x1AFF, true); // three others, the second path
    expect(0x9BF, false); // one upgrade left
    expect(0x97F, false); // no Soul Gem
    expect(0x8FF, false); // no path
    expect(0, false);
    printf("%d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
