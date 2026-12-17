// A guest clock through a pause (host/pause.h): it stands still while paused and goes on without a jump after.
#include "host/pause.h"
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
    hostpause::Clock clock;
    CHECK(clock.Read(1000) == 1000);

    clock.Pause(1000);
    CHECK(clock.Read(1000) == 1000);
    CHECK(clock.Read(5000) == 1000); // stands still

    clock.Resume(5000);
    CHECK(clock.Read(5000) == 1000); // no jump on resume
    CHECK(clock.Read(5100) == 1100);

    // A second pause adds to the first.
    clock.Pause(6000);
    CHECK(clock.Read(9000) == 2000);
    clock.Resume(9000);
    CHECK(clock.Read(9500) == 2500);

    fprintf(stderr, "%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
