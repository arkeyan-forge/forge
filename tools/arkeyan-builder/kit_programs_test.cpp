// Program paths in the kit's bin/ and in Android's native library folder.
#include "kit_programs.h"

#include <cstdio>

using namespace arkeyan_builder;

namespace
{
    int failures = 0;

    void Expect(const fs::path& got, const fs::path& want, const char* what)
    {
        if (got != want)
        {
            std::fprintf(stderr, "FAIL %s: %s, expected %s\n", what, got.string().c_str(), want.string().c_str());
            ++failures;
        }
    }
}

int main()
{
    const fs::path kit = "/kit";
    const fs::path self = "/app/lib/arm64";
    Expect(KitProgram(ProgramLayout::KitBin, kit, self, "XenonRecomp", ".exe"), "/kit/bin/XenonRecomp.exe",
        "desktop, Windows");
    Expect(KitProgram(ProgramLayout::KitBin, kit, self, "XenosRecomp", ""), "/kit/bin/XenosRecomp", "desktop");
    Expect(KitProgram(ProgramLayout::NativeLibraries, kit, self, "XenonRecomp", ""), "/app/lib/arm64/libxenonrecomp.so",
        "Android");
    // Android extracts from an APK only the files named lib*.so; the toolchain build (tools/android/build.sh) uses these.
    Expect(NativeLibraryName("Arkeyan-Builder"), "libarkeyan-builder.so", "builder name");
    Expect(NativeLibraryName("clang"), "libclang.so", "clang name");
    if (failures == 0)
        std::printf("kit programs: all passed\n");
    return failures == 0 ? 0 : 1;
}
