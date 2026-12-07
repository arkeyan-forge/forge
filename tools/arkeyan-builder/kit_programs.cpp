#include "kit_programs.h"

#include <cctype>

namespace arkeyan_builder
{
    std::string NativeLibraryName(const std::string& program)
    {
        std::string name = "lib";
        for (char c : program)
            name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return name + ".so";
    }

    fs::path KitProgram(ProgramLayout layout, const fs::path& kit, const fs::path& self, const std::string& program,
        const std::string& exeSuffix)
    {
        if (layout == ProgramLayout::NativeLibraries)
            return self / NativeLibraryName(program);
        return kit / "bin" / (program + exeSuffix);
    }
}
