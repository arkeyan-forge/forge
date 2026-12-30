// When a guest's spin loop gives its processor away: ./ArkeyanSpinWaitTest
#include "platform/spin_wait.h"
#include <cstdio>

int main()
{
    int failures = 0;
    const auto check = [&](bool condition, const char* what) {
        if (condition)
            return;
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    };
    SpinWait wait;
    uint64_t now = 5'000'000'000;
    bool early = false;
    for (uint64_t end = now + 20'000; now < end; now += 50)
        early |= wait.Turn(now);
    check(!early, "a short wait keeps its processor");
    check(wait.Turn(now + 50), "a long one gives it away");
    now += 3'000'000;
    wait.Back(now);
    check(wait.Turn(now + 50), "still the same wait after giving it away");
    check(!wait.Turn(now + 1'000'000), "a later wait starts again");
    if (failures == 0)
        printf("ArkeyanSpinWaitTest: all passed\n");
    return failures == 0 ? 0 : 1;
}
