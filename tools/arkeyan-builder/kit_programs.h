// Where Arkeyan-Builder finds the programs it runs (XenonRecomp, XenosRecomp, the compiler).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace arkeyan_builder
{
    namespace fs = std::filesystem;

    // How the programs are laid out: in the kit's bin/ (desktop), or beside Arkeyan-Builder as lib<name>.so (Android,
    // where only an app's native library folder may hold programs, and only under such names).
    enum class ProgramLayout
    {
        KitBin,
        NativeLibraries,
    };

    // The file name a program has in the native library folder: "XenonRecomp" -> "libxenonrecomp.so".
    std::string NativeLibraryName(const std::string& program);

    // The path of a program: <kit>/bin/<program><exe suffix>, or <self>/lib<program>.so.
    fs::path KitProgram(ProgramLayout layout, const fs::path& kit, const fs::path& self, const std::string& program,
        const std::string& exeSuffix);

    // The shader compilers XenosRecomp loads, whose files key the compiled shader cache: every file of the kit's bin/
    // but the two translators (desktop), or libdxcompiler.so beside Arkeyan-Builder (Android).
    std::vector<fs::path> ShaderCompilerFiles(ProgramLayout layout, const fs::path& kit, const fs::path& self);

    // This build's layout.
    constexpr ProgramLayout HostProgramLayout =
#ifdef __ANDROID__
        ProgramLayout::NativeLibraries;
#else
        ProgramLayout::KitBin;
#endif
}
