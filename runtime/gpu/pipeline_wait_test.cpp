// Checks the frame's wait for pipelines built in the background: spent across draws, never below zero, refilled by
// the next frame. usage: ArkeyanPipelineWaitTest
#include "gpu/pipeline_wait.h"
#include <cstdio>

namespace
{
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int main()
{
    gpu::PipelineWaitBudget budget(8'000'000);
    CHECK(budget.Left() == 8'000'000);

    // A burst of new pipelines in one frame: the draws share the frame's wait, then the rest wait for nothing.
    budget.Spend(3'000'000);
    CHECK(budget.Left() == 5'000'000);
    budget.Spend(5'000'000);
    CHECK(budget.Left() == 0);
    budget.Spend(1'000'000); // a wait woken late
    CHECK(budget.Left() == 0);

    budget.NewFrame();
    CHECK(budget.Left() == 8'000'000);
    budget.Spend(9'000'000);
    CHECK(budget.Left() == 0);

    if (g_failures == 0)
        printf("ArkeyanPipelineWaitTest: all passed\n");
    return g_failures == 0 ? 0 : 1;
}
