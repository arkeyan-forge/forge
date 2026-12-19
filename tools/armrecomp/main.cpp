// ArkeyanArmRecomp <library.so> <folder> [base]: an Android ARMv7 library translated to C++
// (docs/tools/toolchain/armrecomp.md). The folder's content comes from the game: never share or commit it.
#include "arm_translate.h"
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace armrecomp;

namespace
{
    constexpr uint32_t DefaultBase = 0x10000000;
    constexpr size_t FileSize = 768 << 10; // of C++ per file: small enough to compile many at once

    // Only when it changes: an unchanged file keeps its date, and its object.
    void Put(const fs::path& path, const std::string& text)
    {
        {
            std::ifstream old(path, std::ios::binary);
            if (old && std::string(std::istreambuf_iterator<char>(old), {}) == text)
                return;
        }
        std::ofstream file(path, std::ios::binary);
        file.write(text.data(), std::streamsize(text.size()));
        if (!file.flush())
            throw std::runtime_error("cannot write " + path.filename().string());
    }

    int Run(const fs::path& library, const fs::path& folder, uint32_t base)
    {
        std::ifstream file(library, std::ios::binary);
        if (!file)
            throw std::runtime_error("cannot read the library");
        const std::vector<uint8_t> bytes{ std::istreambuf_iterator<char>(file), {} };
        const Image image = LoadElf(bytes, base);
        Translator translator(image);
        translator.Analyze();
        fs::create_directories(folder);

        Put(folder / "arm_config.h",
            fmt::format("#pragma once\n\n#define ARM_IMAGE_BASE 0x{:X}u\n#define ARM_IMAGE_SIZE 0x{:X}u\n"
                        "#define ARM_IMAGE_END 0x{:X}u\n#define ARM_CODE_BASE 0x{:X}u\n#define ARM_CODE_SIZE 0x{:X}u\n",
                image.base, image.bytes.size(), image.end, image.codeBase, image.codeEnd - image.codeBase));

        std::string shared = "#pragma once\n\n#include \"arm_config.h\"\n#include \"arm_context.h\"\n\n"
                             "extern const ArmFuncMapping g_armFunctions[]; // ends with { 0, nullptr }\n"
                             "extern const ArmImport g_armImports[]; // ends with a null name\n"
                             "extern const uint32_t g_armInitializers[]; // ends with 0\n"
                             "extern const ArmExport g_armExports[]; // the functions; ends with a null name\n\n";
        std::string mapping = "#include \"arm_recomp_shared.h\"\n\n";
        std::string imports = "const ArmImport g_armImports[] = {\n";
        std::string table = "const ArmFuncMapping g_armFunctions[] = {\n";
        for (const Import& import : image.imports)
        {
            imports += fmt::format("    {{ \"{}\", 0x{:X}u, {} }},\n", import.name, import.address, import.data);
            if (import.data)
                continue;
            shared += fmt::format("ARM_FUNC(imp_{});\n", import.name);
            mapping += fmt::format("ARM_WEAK_FUNC(imp_{0}) {{ ArmMissingImport(ctx, \"{0}\"); }}\n", import.name);
            table += fmt::format("    {{ 0x{:X}u, imp_{} }},\n", import.address, import.name);
        }

        std::string code;
        size_t files = 0, instructions = 0;
        auto flush = [&] {
            Put(folder / fmt::format("arm_recomp.{}.cpp", files++), "#include \"arm_recomp_shared.h\"\n\n" + code);
            code.clear();
        };
        for (const auto& [address, function] : translator.Functions())
        {
            const std::string name = Translator::Name(address);
            shared += fmt::format("ARM_FUNC({0}); ARM_FUNC(__imp__{0});\n", name);
            table += fmt::format("    {{ 0x{:X}u, {} }},\n", address, name);
            instructions += function.reached.size();
            code += translator.Translate(function);
            if (code.size() > FileSize)
                flush();
        }
        if (!code.empty())
            flush();
        for (size_t i = files; fs::remove(folder / fmt::format("arm_recomp.{}.cpp", i)); i++)
        {}
        Put(folder / "arm_recomp_shared.h", shared);
        mapping += "\n" + imports + "    { nullptr, 0, false },\n};\n\n" + table +
                   "    { 0, nullptr },\n};\n\nconst uint32_t g_armInitializers[] = {\n";
        for (const uint32_t initializer : image.initializers)
            mapping += fmt::format("    0x{:X}u,\n", initializer);
        mapping += "    0,\n};\n\nconst ArmExport g_armExports[] = {\n";
        std::string exports;
        for (const auto& [name, address] : image.exports)
        {
            exports += fmt::format("{:08X} {}\n", address, name);
            // The C functions, which the system finds by name; a C++ name starts with _Z.
            if (translator.Functions().contains(address) && !name.starts_with("_Z"))
                mapping += fmt::format("    {{ \"{}\", 0x{:X}u }},\n", name, address);
        }
        Put(folder / "arm_func_mapping.cpp", mapping + "    { nullptr, 0 },\n};\n");
        Put(folder / "exports.txt", exports);
        Put(folder / "image.bin", std::string(image.bytes.begin(), image.bytes.end()));

        fmt::print("{} functions, {} instructions, {} files, {} imports, {} calls that never return\n",
            translator.Functions().size(), instructions, files, image.imports.size(), translator.NoReturnCalls());
        for (const Problem& problem : translator.Problems())
            fmt::print(stderr, "error: {:08X}: {:08X}: {}\n", problem.address, problem.word, problem.what);
        return translator.Problems().empty() ? 0 : 1;
    }
}

int main(int argc, char** argv)
{
    if (argc < 3 || argc > 4)
    {
        fmt::print(stderr, "usage: ArkeyanArmRecomp <library.so> <folder> [base address, hexadecimal]\n");
        return 2;
    }
    try
    {
        return Run(argv[1], argv[2], argc == 4 ? uint32_t(strtoul(argv[3], nullptr, 16)) : DefaultBase);
    }
    catch (const std::exception& e)
    {
        fmt::print(stderr, "error: {}\n", e.what());
        return 1;
    }
}
