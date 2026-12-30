// Checks the Metal text of a group of shaders: the common header once, one namespace per shader, no macro left for the
// next one. usage: ArkeyanShaderGroupTest
#include "gpu/shader_group.h"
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
    using namespace gpu::shadergroup;
    CHECK(Namespace(0xABC) == "s0000000000000ABC");
    CHECK(Undefine("no macro") == "");
    // With and without arguments, in a branch the compiler skips too, and at the text's end.
    CHECK(Undefine("#ifdef A\n#define g_Color(I) x\n#else\n    #define g_Pos y\n#endif\n#define LAST") ==
          "#undef g_Color\n#undef g_Pos\n#undef LAST\n");

    const Shader shaders[] = { { 1, "#define C 1\nvoid shaderMain() {}\n" }, { 2, "void shaderMain() {}\n" } };
    const std::string text = Join("COMMON\n", shaders);
    CHECK(text.starts_with("#ifndef __air__\n#define __air__ 1\n#endif\nCOMMON\n"));
    CHECK(text.find("COMMON") == text.rfind("COMMON"));
    const size_t first = text.find("namespace s0000000000000001\n{\n#define C 1\n");
    const size_t undefined = text.find("}\n#undef C\n");
    const size_t second = text.find("namespace s0000000000000002\n{\nvoid shaderMain() {}\n");
    CHECK(first != std::string::npos && second != std::string::npos);
    CHECK(first < undefined && undefined < second);

    if (g_failures == 0)
        printf("shader group: OK\n");
    return g_failures != 0;
}
