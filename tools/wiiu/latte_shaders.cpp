#include "latte_shaders.h"
#include "host/art/alchemy_archive.h"
#include "wiiu/latte/linked_hash.h"
#include "wiiu/loader/rpx.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>

namespace latte
{
    namespace
    {
        using Bytes = std::span<const uint8_t>;

        // The structures' whole sizes, and where they keep the program's size, its address and the count of their
        // table.
        struct Layout
        {
            Stage stage;
            uint32_t bytes, size, address, count, registers;
        };
        constexpr Layout Layouts[] = { { Stage::Vertex, 0x134, 0xD0, 0xD4, 0x40, VertexRegisterCount },
            { Stage::Pixel, 0xE8, 0xA4, 0xA8, 0x10, PixelRegisterCount } };

        // The stage a program is for: only a pixel shader exports colours or depth.
        Stage StageOf(Bytes program)
        {
            for (const ControlFlow& flow : Decode(program.data(), uint32_t(program.size())).flow)
                if (flow.op == Cf::Export || flow.op == Cf::ExportDone)
                    return flow.exportType == 0 ? Stage::Pixel : Stage::Vertex;
            return Stage::Vertex;
        }

        uint32_t Be32(Bytes bytes, size_t at)
        {
            return at + 4 <= bytes.size() ? wiiu::loader::Read32(bytes.data() + at) : 0;
        }

        std::vector<uint32_t> Registers(Bytes structure, uint32_t count)
        {
            std::vector<uint32_t> words(count);
            for (uint32_t i = 0; i < count; i++)
                words[i] = Be32(structure, size_t(i) * 4);
            return words;
        }

        std::vector<uint8_t> ReadFile(const std::filesystem::path& path)
        {
            std::ifstream file(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(file), {} };
        }

        // An executable's shaders that are neither in a GFX2 file: a structure whose program pointer is relocated.
        void FindStructures(const wiiu::loader::Rpx& rpx, std::vector<FoundShader>& out)
        {
            auto at = [&](uint32_t address, uint32_t size) -> Bytes {
                for (const wiiu::loader::Section& section : rpx.sections)
                    if ((section.flags & wiiu::loader::FlagAllocated) != 0 && address >= section.address &&
                        uint64_t(address) + size <= uint64_t(section.address) + section.data.size())
                        return Bytes(section.data).subspan(address - section.address, size);
                return {};
            };
            for (const wiiu::loader::Relocation& relocation : rpx.relocations)
            {
                constexpr uint8_t Address32 = 1; // R_PPC_ADDR32
                if (relocation.type != Address32 || relocation.symbol >= rpx.symbols.size())
                    continue;
                const wiiu::loader::Symbol& symbol = rpx.symbols[relocation.symbol];
                const uint32_t target = symbol.value + uint32_t(relocation.addend);
                if (target % 256 != 0) // where the GPU can run a program
                    continue;
                for (const Layout& layout : Layouts)
                {
                    const Bytes structure = at(relocation.address - layout.address, layout.bytes);
                    const uint32_t size = Be32(structure, layout.size);
                    if (structure.empty() || Be32(structure, layout.count) > 32 || size < 16 || size % 8 != 0 ||
                        size > 0x20000)
                        continue;
                    const Bytes program = at(target, size);
                    std::vector<uint32_t> registers = Registers(structure, layout.registers);
                    // Any pointer passes for one until its target decodes and translates.
                    if (program.empty() ||
                        !Translate(layout.stage, Decode(program.data(), size), registers).error.empty())
                        continue;
                    out.push_back({ layout.stage, std::move(registers), { program.begin(), program.end() },
                        std::string(rpx.Name(symbol)) });
                }
            }
        }

        void FindInArchive(const std::filesystem::path& path, uint64_t length, std::vector<FoundShader>& out,
            std::vector<std::string>& errors)
        {
            auto file = std::make_shared<std::ifstream>(path, std::ios::binary);
            const auto archive = art::alchemy::IgaArchive::Open(
                [file](uint64_t offset, size_t size, uint8_t* to) {
                    file->clear();
                    file->seekg(std::streamoff(offset));
                    file->read(reinterpret_cast<char*>(to), std::streamsize(size));
                    const size_t got = size_t(file->gcount());
                    std::memset(to + got, 0, size - got);
                    return got != 0;
                },
                length);
            if (!archive)
            {
                errors.push_back(path.filename().string() + ": not an archive of a known version");
                return;
            }
            for (size_t i = 0; i < archive->Count(); i++)
            {
                std::string name = archive->Name(i);
                std::replace(name.begin(), name.end(), '\\', '/');
                // SuperChargers has a file for each shader, in archives that hold every kind of file; Spyro's Adventure
                // has them all in one file of objects.
                if ((name.find("shaders/") == std::string::npos || !name.ends_with(".igz")) && name != "level.bld")
                    continue;
                const std::vector<uint8_t> igz = archive->Read(i);
                name = name.substr(name.rfind('/') + 1);
                if (igz.empty())
                    errors.push_back(name + ": cannot be unpacked");
                else
                    FindInIgz(igz, name, out, errors);
            }
        }

        void FindInFolder(
            const std::filesystem::path& folder, std::vector<FoundShader>& out, std::vector<std::string>& errors)
        {
            for (const auto& entry : std::filesystem::directory_iterator(folder))
            {
                std::filesystem::path path = entry.path();
                if (path.extension() != ".bin")
                    continue;
                const std::string name = path.stem().string();
                const Layout& layout = Layouts[name.starts_with("vs") ? 0 : 1];
                std::vector<uint8_t> program = ReadFile(path);
                const std::vector<uint8_t> structure = ReadFile(path.replace_extension(".reg"));
                if (structure.size() < size_t(layout.registers) * 4)
                    errors.push_back(name + ": no registers (.reg)");
                else
                    out.push_back({ layout.stage, Registers(structure, layout.registers), std::move(program), name });
            }
        }
    }

    // An IGZ file: a table of {?, offset, size, alignment} sections at 0x14; section 0 holds the records, whose TMHN
    // lists the memory blocks {kind << 24 | size, section - 1 << 27 | offset}. A shader's program is such a block of
    // its own kind, and its structure lies somewhere between the program before it and its own, known by the size it
    // repeats.
    void FindInIgz(std::span<const uint8_t> igz, const std::string& name, std::vector<FoundShader>& out,
        std::vector<std::string>& errors)
    {
        constexpr uint32_t ShaderProgram = 0x30;
        struct Section
        {
            uint32_t offset, size;
        };
        std::vector<Section> sections;
        for (size_t i = 0; i < 16 && Be32(igz, 0x1C + 16 * i) != 0; i++)
            sections.push_back({ Be32(igz, 0x18 + 16 * i), Be32(igz, 0x1C + 16 * i) });
        if (sections.empty())
        {
            errors.push_back(name + ": not an IGZ file");
            return;
        }
        const uint64_t end = std::min<uint64_t>(uint64_t(sections[0].offset) + sections[0].size, igz.size());
        for (uint64_t record = sections[0].offset; record + 16 <= end;)
        {
            const uint32_t count = Be32(igz, record + 4), length = Be32(igz, record + 8), data = Be32(igz, record + 12);
            if (length < 16)
                break;
            const bool blocks = std::memcmp(&igz[record], "NHMT", 4) == 0;
            uint64_t previous = sections[std::min<size_t>(sections.size() - 1, 4)].offset;
            for (uint32_t i = 0; blocks && i < count && data + uint64_t(i + 1) * 8 <= length; i++)
            {
                const uint32_t kind = Be32(igz, record + data + i * 8), place = Be32(igz, record + data + i * 8 + 4);
                const uint32_t size = kind & 0xFFFFFF, section = (place >> 27) + 1;
                if (kind >> 24 != ShaderProgram)
                    continue;
                const std::string label = name + ":" + std::to_string(i);
                const uint64_t program =
                    section < sections.size() ? uint64_t(sections[section].offset) + (place & 0x7FFFFFF) : igz.size();
                if (program + size > igz.size())
                {
                    errors.push_back(label + ": outside its file");
                    continue;
                }
                const Layout* found = nullptr;
                const Stage stage = StageOf(igz.subspan(program, size));
                // Before the first program: from the fifth section in SuperChargers, whose programs come after it, from
                // the last in Swap Force, which has four, from the program's own in Spyro's Adventure.
                uint64_t at = previous < program ? previous : sections[section].offset;
                for (; found == nullptr && at + 4 <= program; at += 4)
                    for (const Layout& layout : Layouts)
                        if (layout.stage == stage && at + layout.bytes <= program &&
                            Be32(igz, at + layout.size) == size && Be32(igz, at + layout.count) <= 32)
                        {
                            found = &layout;
                            out.push_back({ layout.stage, Registers(igz.subspan(at, layout.bytes), layout.registers),
                                { igz.begin() + ptrdiff_t(program), igz.begin() + ptrdiff_t(program + size) }, label });
                            break;
                        }
                if (found == nullptr)
                    errors.push_back(label + ": no structure before its program");
                previous = program + size;
            }
            record += length;
        }
    }

    // GFX2 files: blocks of {"BLK{", header size, version, version, type, data size, id, index}, a structure's before
    // its program's.
    void FindInGfx2(std::span<const uint8_t> data, const std::string& name, std::vector<FoundShader>& out)
    {
        constexpr uint8_t Magic[] = { 'G', 'f', 'x', '2', 0, 0, 0, 0x20 };
        constexpr uint32_t VertexStructure = 3, VertexProgram = 5, PixelStructure = 6, PixelProgram = 7;
        for (auto file = data.begin();
            (file = std::search(file, data.end(), std::begin(Magic), std::end(Magic))) != data.end(); ++file)
        {
            uint64_t block = uint64_t(file - data.begin()) + 0x20;
            const uint64_t start = block - 0x20;
            Bytes structure;
            uint32_t number = 0;
            while (block + 0x20 <= data.size() && std::memcmp(&data[block], "BLK{", 4) == 0)
            {
                const uint32_t type = Be32(data, block + 16), size = Be32(data, block + 20);
                if (block + 0x20 + size > data.size())
                    break;
                const Bytes content = data.subspan(block + 0x20, size);
                if (type == VertexStructure || type == PixelStructure)
                    structure = content;
                else if (type == VertexProgram || type == PixelProgram)
                {
                    const Layout& layout = Layouts[type == VertexProgram ? 0 : 1];
                    if (structure.size() >= layout.bytes && Be32(structure, layout.size) == size)
                        out.push_back(
                            { layout.stage, Registers(structure, layout.registers), { content.begin(), content.end() },
                                name + "+" + std::to_string(start) + ":" + std::to_string(number) });
                    number++;
                }
                block += 0x20 + size;
            }
        }
    }

    Translation Translate(const FoundShader& shader)
    {
        return Translate(
            shader.stage, Decode(shader.program.data(), uint32_t(shader.program.size())), shader.registers);
    }

    bool AddShader(std::map<uint64_t, FoundShader>& shaders, FoundShader&& shader)
    {
        const uint64_t hash = XXH3_64bits(shader.program.data(), shader.program.size());
        const auto same = shaders.find(hash);
        const bool linked = same != shaders.end() && same->second.registers != shader.registers &&
                            Translate(same->second).text != Translate(shader).text;
        return shaders.try_emplace(linked ? LinkedHash(hash, shader.registers) : hash, std::move(shader)).second;
    }

    void FindShaders(const std::filesystem::path& from, std::vector<FoundShader>& out, std::vector<std::string>& errors)
    {
        std::error_code error;
        if (std::filesystem::is_directory(from, error))
            return FindInFolder(from, out, errors);
        const uint64_t length = std::filesystem::file_size(from, error);
        char magic[4] = {};
        std::ifstream(from, std::ios::binary).read(magic, sizeof(magic));
        if (std::memcmp(magic,
                "\x7F"
                "ELF",
                4) != 0)
            return FindInArchive(from, error ? 0 : length, out, errors);
        const std::vector<uint8_t> file = ReadFile(from);
        wiiu::loader::Rpx rpx;
        std::string text;
        if (!wiiu::loader::ReadRpx(file.data(), file.size(), rpx, text))
        {
            errors.push_back(from.filename().string() + ": " + text);
            return;
        }
        for (const wiiu::loader::Section& section : rpx.sections)
            if ((section.flags & wiiu::loader::FlagAllocated) != 0)
                FindInGfx2(section.data, from.stem().string() + section.name, out);
        FindStructures(rpx, out);
    }
}
