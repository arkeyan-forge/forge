// The box step factor (games/imaginators/imaginators/physics_box.h): a step shorter than 1/30 s gets the factor that makes it 1/30
// s; 30 FPS, slower steps and data that is not a step are left alone.
#include "physics_box.h"
#include <cmath>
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

    bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
}

int main()
{
    using imaginators::BoxStepFactor;
    CHECK(Near(BoxStepFactor(1.0f / 60.0f, 60.0f), 2.0f));
    CHECK(Near(BoxStepFactor(1.0f / 120.0f, 120.0f), 4.0f));
    // The step the game gave at 60 FPS in level_500.
    CHECK(Near(BoxStepFactor(0.0161133f, 62.0606f) * 0.0161133f, 1.0f / 30.0f));
    // 30 FPS and slower: unchanged.
    CHECK(BoxStepFactor(1.0f / 30.0f, 30.0f) == 1.0f);
    CHECK(BoxStepFactor(0.05f, 20.0f) == 1.0f);
    // Not a step: no step, a negative one, an inverse that does not match.
    CHECK(BoxStepFactor(0.0f, 0.0f) == 1.0f);
    CHECK(BoxStepFactor(-1.0f / 60.0f, -60.0f) == 1.0f);
    CHECK(BoxStepFactor(1.0f / 60.0f, 1.0f) == 1.0f);
    CHECK(BoxStepFactor(std::nanf(""), 60.0f) == 1.0f);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
