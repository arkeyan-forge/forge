// Mono's assembly made ready for LLVM's assembler (mono_aot.h), on an invented source: no game data.
#include "mono_aot.h"
#include <cstdio>
#include <string>

using namespace arkeyan_builder;
static int g_checks = 0, g_failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

int main()
{
    const std::string source = ".text\n"
                               "\t.type stubs,#function\n"
                               "stubs:\n"
                               "\t.byte 1,2,3,4\n"
                               "\t.long 7\n"
                               "\t.byte 1,2,3,4\n"
                               "\t.long 8\n"
                               "\t.type sized,#function\n"
                               "sized:\n"
                               "\t.byte 9\n"
                               "\t.size sized,.-sized\n"
                               "\t.type mixed,#function\n"
                               "mixed:\n"
                               "\t.byte 1\n"
                               "\t.long 1\n"
                               "\t.byte 2\n"
                               "\t.long 2\n"
                               ".text 1\n"
                               "later:\n"
                               ".text\n"
                               "sooner:\n"
                               ".section \".debug_info\"\n"
                               ".subsection 1\n"
                               "\t.byte 22\n"
                               ".subsection 0\n"
                               "\t.byte 11\n";
    const std::string out = PrepareMonoAssembly(source);
    // Each identical stub: a sized symbol over its instructions, its word after.
    CHECK(
        out.find("\t.type stubs_e0,#function\nstubs_e0:\n\t.byte 1,2,3,4\n\t.size stubs_e0,.-stubs_e0\n\t.long 7\n") !=
        std::string::npos);
    CHECK(out.find("stubs_e1:\n\t.byte 1,2,3,4\n\t.size stubs_e1,.-stubs_e1\n\t.long 8\n") != std::string::npos);
    CHECK(out.find("stubs:\n") != std::string::npos && out.find("stubs_e2") == std::string::npos);
    // A sized function, and a table whose entries differ, stay as they are.
    CHECK(out.find("sized_e0") == std::string::npos && out.find("mixed_e0") == std::string::npos);
    // Subsections in order, then gone: the section's subsection 1 after its subsection 0.
    CHECK(out.find("sooner:") < out.find("later:") && out.find("\t.byte 11") < out.find("\t.byte 22"));
    CHECK(out.find(".subsection") == std::string::npos && out.find(".text 1") == std::string::npos);
    CHECK(out.find(".section \".debug_info\"\n") != std::string::npos);
    // Windows line ends read as the others.
    CHECK(PrepareMonoAssembly(".text\r\nname:\r\n") == ".text\nname:\n");
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
