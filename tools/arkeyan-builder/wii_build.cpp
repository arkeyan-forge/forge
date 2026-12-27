#include "wii_build.h"
#include "rso_link.h"
#include "sha256.h"
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <stdexcept>

namespace arkeyan_builder
{
    namespace
    {
        namespace fs = std::filesystem;

        std::string Read(const fs::path& path)
        {
            std::ifstream file(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        }

        void Write(const fs::path& path, const void* data, size_t size)
        {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file.write(static_cast<const char*>(data), std::streamsize(size));
            file.close();
            if (!file)
                throw std::runtime_error("cannot write Wii work file: " + path.filename().string());
        }

        std::string Inventory(const fs::path& disc)
        {
            std::string inventory;
            for (const char* name : { "source.elf", "module.rso", "main.elf", "ppc_module_link.h" })
            {
                if (!fs::is_regular_file(disc / name))
                    return {};
                inventory += std::string(name) + "=" + Sha256File(disc / name) + "\n";
            }
            return inventory;
        }
    }

    bool PrepareWiiDisc(const Game& game, const fs::path& work, const std::string& discStamp, const WiiFileReader& read)
    {
        const auto& recipe = game.wii;
        if (recipe.elf.empty() || recipe.rso.empty() || recipe.module == 0 || recipe.exports == 0 ||
            recipe.exportCount == 0)
            throw std::runtime_error("the Wii game has no complete module-link recipe in game.txt");
        const fs::path disc = work / "disc", stamp = disc / "stamp.txt";
        const std::string expected = discStamp + "wii_link=1\nelf=" + recipe.elf + "\nrso=" + recipe.rso +
                                     "\nmodule=" + std::to_string(recipe.module) +
                                     "\nexports=" + std::to_string(recipe.exports) +
                                     "\nexport_count=" + std::to_string(recipe.exportCount) + "\n";
        const std::string inventory = Inventory(disc);
        if (!inventory.empty() && Read(stamp) == expected + inventory)
            return false;
        fs::remove(stamp);
        fs::create_directories(disc);
        const auto elf = read(recipe.elf), rso = read(recipe.rso);
        if (elf.empty() || rso.empty())
            throw std::runtime_error("the Wii disc has no readable ELF or RSO from game.txt");
        const uint64_t bss = uint64_t(recipe.module) + ((uint64_t(rso.size()) + 31) & ~uint64_t(31));
        if (bss > std::numeric_limits<uint32_t>::max())
            throw std::runtime_error("the Wii module leaves no address space for BSS");
        const auto result = rso_link::Link(
            elf, rso, recipe.module, uint32_t(bss), rso_link::ExportTable{ recipe.exports, recipe.exportCount });
        if (!result.error.empty())
            throw std::runtime_error("Wii module link: " + result.error);
        Write(disc / "source.elf", elf.data(), elf.size());
        Write(disc / "module.rso", rso.data(), rso.size());
        Write(disc / "main.elf", result.elf.data(), result.elf.size());
        Write(disc / "ppc_module_link.h", result.hashHeader.data(), result.hashHeader.size());
        const std::string completed = expected + Inventory(disc);
        Write(stamp, completed.data(), completed.size());
        return true;
    }

    fs::path TranslationPath(const fs::path& root, const std::string& relative)
    {
        const fs::path path(relative);
        const fs::path normalized = (fs::path("config") / path).lexically_normal();
        // A rooted path ("/x") is not absolute on Windows, which has drives: refused too.
        if (relative.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory() ||
            normalized.empty() || *normalized.begin() == ".." || normalized == ".")
            throw std::runtime_error("the translation TOML needs paths inside its work folder");
        return root / normalized;
    }

    void StageWiiTranslation(
        const fs::path& work, const fs::path& root, const std::string& input, const std::string& output)
    {
        const fs::path target = TranslationPath(root, input);
        const fs::path generated = TranslationPath(root, output);
        if (generated != root / "ppc")
            throw std::runtime_error("the translation TOML must write to ../ppc");
        fs::create_directories(target.parent_path());
        fs::create_directories(generated);
        fs::copy_file(work / "disc" / "main.elf", target);
        fs::copy_file(work / "disc" / "ppc_module_link.h", generated / "ppc_module_link.h");
    }

    std::string WiiTranslationInventory(const fs::path& folder, const std::string& linked)
    {
        for (const std::string& header : { std::string("ppc_config.h"), std::string("ppc_context.h"), linked })
            if (!fs::is_regular_file(folder / header))
                return {};
        std::map<std::string, std::string> files;
        bool code = false;
        for (const auto& entry : fs::directory_iterator(folder))
            if (entry.is_regular_file() && entry.path().filename() != "stamp.txt" &&
                entry.path().filename() != "shader_cache.cpp") // the shader step's
            {
                files[entry.path().filename().string()] = Sha256File(entry.path());
                code = code || entry.path().extension() == ".cpp";
            }
        if (!code)
            return {};
        std::string inventory;
        for (const auto& [name, hash] : files)
            inventory.append(name).append("=").append(hash).append("\n");
        return inventory;
    }
}
