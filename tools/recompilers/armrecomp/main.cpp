// ArkeyanArmRecomp <library.so> <folder> [base [library.so...]]: Android ARMv7 libraries translated to one C++ program;
// ArkeyanArmRecomp --3ds <code.bin> <exheader.bin> <folder>: a 3DS program (docs/tools/toolchain/armrecomp.md). The
// folder's content comes from the game: never share or commit it.
#include "arm_translate.h"
#include "ctr_image.h"
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string_view>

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

    std::vector<uint8_t> Read(const fs::path& library)
    {
        std::ifstream file(library, std::ios::binary);
        if (!file)
            throw std::runtime_error("cannot read " + library.filename().string());
        return { std::istreambuf_iterator<char>(file), {} };
    }

    // Each library may use the ones before it.
    std::vector<Image> LoadLibraries(const std::vector<fs::path>& libraries, uint32_t base)
    {
        std::vector<Image> images;
        images.reserve(libraries.size());
        for (const fs::path& library : libraries)
            images.push_back(LoadElf(Read(library), images.empty() ? base : BaseAfter(images.back()), images));
        return images;
    }

    int Run(const std::vector<Image>& images, const std::vector<fs::path>& libraries, const fs::path& folder)
    {
        std::vector<Translator> translators(images.begin(), images.end());
        const Image &first = images.front(), &last = images.back();
        fs::create_directories(folder);

        std::string shared = "#pragma once\n\n#include \"arm_context.h\"\n\n";
        std::string mapping =
            fmt::format("#include \"arm_recomp_shared.h\"\n\nconst ArmLayout g_armLayout = {{ 0x{:X}u, "
                        "0x{:X}u, 0x{:X}u, 0x{:X}u, 0x{:X}u }};\n\n",
                first.base, last.base + last.bytes.size() - first.base, last.end, first.codeBase,
                last.codeEnd - first.codeBase);
        std::string imports = "const ArmImport g_armImports[] = {\n";
        std::string table = "const ArmFuncMapping g_armFunctions[] = {\n";
        size_t importCount = 0;
        std::set<uint32_t> placed; // an import several libraries share is written once
        for (const Image& image : images)
            for (const Import& import : image.imports)
            {
                if (!placed.insert(import.address).second)
                    continue;
                importCount++;
                imports += fmt::format("    {{ \"{}\", 0x{:X}u, {} }},\n", import.name, import.address, import.data);
                if (import.data)
                    continue;
                shared += fmt::format("ARM_FUNC(imp_{});\n", import.name);
                mapping += fmt::format("ARM_WEAK_FUNC(imp_{0}) {{ ArmMissingImport(ctx, \"{0}\"); }}\n", import.name);
                table += fmt::format("    {{ 0x{:X}u, imp_{} }},\n", import.address, import.name);
            }

        std::string code;
        size_t files = 0, functions = 0, instructions = 0, noReturnCalls = 0;
        auto flush = [&] {
            Put(folder / fmt::format("arm_recomp.{}.cpp", files++), "#include \"arm_recomp_shared.h\"\n\n" + code);
            code.clear();
        };
        for (Translator& translator : translators)
        {
            translator.Analyze();
            functions += translator.Functions().size();
            for (const auto& [address, function] : translator.Functions())
            {
                const std::string name = Translator::Name(address);
                shared += fmt::format("ARM_FUNC({0}); ARM_FUNC(__imp__{0});\n", name);
                table += fmt::format("    {{ 0x{:X}u, {} }},\n", address & ~1u, name);
                instructions += function.reached.size();
                code += translator.Translate(function);
                if (code.size() > FileSize)
                    flush();
            }
            noReturnCalls += translator.NoReturnCalls();
        }
        if (!code.empty())
            flush();
        for (size_t i = files; fs::remove(folder / fmt::format("arm_recomp.{}.cpp", i)); i++)
        {}
        Put(folder / "arm_recomp_shared.h", shared);
        mapping += "\n" + imports + "    { nullptr, 0, false },\n};\n\n" + table +
                   "    { 0, nullptr },\n};\n\nconst uint32_t g_armInitializers[] = {\n";
        for (const Image& image : images)
            for (const uint32_t initializer : image.initializers)
                mapping += fmt::format("    0x{:X}u,\n", initializer);
        mapping += "    0,\n};\n\nconst ArmExport g_armExports[] = {\n";
        std::string exports;
        for (size_t i = 0; i < images.size(); i++)
            for (const auto& [name, address] : images[i].exports)
            {
                exports += fmt::format("{:08X} {}\n", address, name);
                // The C symbols, functions or not, which the system finds by name; a C++ name starts with _Z.
                if (!name.starts_with("_Z"))
                    mapping += fmt::format(
                        "    {{ \"{}\", 0x{:X}u, \"{}\" }},\n", name, address, libraries[i].filename().string());
            }
        Put(folder / "arm_func_mapping.cpp", mapping + "    { nullptr, 0, nullptr },\n};\n");
        Put(folder / "exports.txt", exports);
        std::string bytes;
        for (const Image& image : images)
        {
            bytes.resize(image.base - first.base);
            bytes.append(image.bytes.begin(), image.bytes.end());
        }
        Put(folder / "image.bin", bytes);

        fmt::print("{} functions, {} instructions, {} files, {} imports, {} calls that never return\n", functions,
            instructions, files, importCount, noReturnCalls);
        bool whole = true;
        for (const Translator& translator : translators)
            for (const Problem& problem : translator.Problems())
            {
                fmt::print(stderr, "error: {:08X}: {:08X}: {}\n", problem.address, problem.word, problem.what);
                whole = false;
            }
        return whole ? 0 : 1;
    }
}

int main(int argc, char** argv)
{
    const bool ctr = argc == 5 && std::string_view(argv[1]) == "--3ds";
    if (argc < 3 || (!ctr && std::string_view(argv[1]) == "--3ds"))
    {
        fmt::print(stderr, "usage: ArkeyanArmRecomp <library.so> <folder> [base address, hexadecimal [library.so...]]\n"
                           "       ArkeyanArmRecomp --3ds <code.bin> <exheader.bin> <folder>\n");
        return 2;
    }
    try
    {
        if (ctr)
            return Run({ LoadCtr(Read(argv[2]), Read(argv[3])) }, { argv[2] }, argv[4]);
        std::vector<fs::path> libraries{ argv[1] };
        for (int i = 4; i < argc; i++)
            libraries.emplace_back(argv[i]);
        return Run(LoadLibraries(libraries, argc >= 4 ? uint32_t(strtoul(argv[3], nullptr, 16)) : DefaultBase),
            libraries, argv[2]);
    }
    catch (const std::exception& e)
    {
        fmt::print(stderr, "error: {}\n", e.what());
        return 1;
    }
}
