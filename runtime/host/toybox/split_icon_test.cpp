// The cut of a swapper's corner icon (host/toybox/split_icon.h): no files, device, window or game needed.
#include "host/toybox/split_icon.h"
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
    using toybox::spliticon::Upper;
    // A square icon: the top left corner is the top's, the bottom right one the bottom's.
    CHECK(Upper(-10, -10, 22, 22));
    CHECK(!Upper(10, 10, 22, 22));
    // Near the two ends of the cut, each side keeps its own half.
    CHECK(Upper(9, -11, 22, 22) && !Upper(11, -9, 22, 22));
    CHECK(Upper(-11, 9, 22, 22) && !Upper(-9, 11, 22, 22));
    // The cut runs corner to corner on a wide icon too.
    CHECK(Upper(19, -10.5f, 40, 22) && !Upper(21, -10.5f, 40, 22));
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
