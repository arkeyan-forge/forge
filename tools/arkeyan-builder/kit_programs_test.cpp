// Program paths in the kit's bin/ and in Android's native library folder.
#include "kit_programs.h"

#include <cstdio>
#include <fstream>
#include <set>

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

    // The shader cache is keyed by the compilers XenosRecomp loads: on Android the library beside it, never the
    // other programs there (clang would void the cache at every toolchain update).
    auto android = ShaderCompilerFiles(ProgramLayout::NativeLibraries, kit, self);
    if (android.size() != 1)
        ++failures, std::fprintf(stderr, "FAIL Android compilers: %zu files\n", android.size());
    else
        Expect(android[0], "/app/lib/arm64/libdxcompiler.so", "Android compiler");
    const fs::path scratch = fs::temp_directory_path() / "arkeyan-kit-programs-test";
    fs::remove_all(scratch);
    fs::create_directories(scratch / "bin");
    for (const char* name :
        { "XenonRecomp", "XenosRecomp.exe", "ArkeyanLatteRecomp.exe", "dxcompiler.dll", "dxil.dll" })
        std::ofstream(scratch / "bin" / name) << name;
    std::set<fs::path> desktop;
    for (const fs::path& file : ShaderCompilerFiles(ProgramLayout::KitBin, scratch, self))
        desktop.insert(file.filename());
    if (desktop != std::set<fs::path>{ "dxcompiler.dll", "dxil.dll" })
        ++failures, std::fprintf(stderr, "FAIL desktop compilers: %zu files\n", desktop.size());
    fs::remove_all(scratch);
    if (failures == 0)
        std::printf("kit programs: all passed\n");
    return failures == 0 ? 0 : 1;
}
