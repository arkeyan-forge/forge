// Finds an invented shader in an invented GFX2 file and IGZ file, whole and cut short.
#include "latte_shaders.h"
#include "wiiu/latte/linked_hash.h"
#include <cstdio>

namespace
{
    using Bytes = std::vector<uint8_t>;

    void Put(Bytes& bytes, size_t at, uint32_t value)
    {
        if (bytes.size() < at + 4)
            bytes.resize(at + 4);
        for (int i = 0; i < 4; i++)
            bytes[at + i] = uint8_t(value >> (24 - 8 * i));
    }

    constexpr uint32_t ProgramBytes = 32, StructureBytes = 0xE8; // a pixel shader's

    // A program whose first export is a colour's (a pixel shader's) or a position's (a vertex shader's), then bytes 0x5A.
    Bytes Program(bool pixel = true)
    {
        Bytes bytes;
        for (const uint32_t word : { pixel ? 0u : 0x203Cu, 0x94200688u }) // EXPORT_DONE of register 0, end of program
            for (int i = 0; i < 4; i++)
                bytes.push_back(uint8_t(word >> 8 * i));
        bytes.resize(ProgramBytes, 0x5A);
        return bytes;
    }

    // The structure, its first register telling it apart.
    void PutStructure(Bytes& bytes, size_t at)
    {
        Put(bytes, at + StructureBytes - 4, 0);
        Put(bytes, at, 7);
        Put(bytes, at + 0x10, 1);
        Put(bytes, at + 0xA4, ProgramBytes);
    }

    bool Found(const std::vector<latte::FoundShader>& shaders)
    {
        return shaders.size() == 1 && shaders[0].stage == latte::Stage::Pixel && shaders[0].program == Program() &&
               shaders[0].registers.size() == latte::PixelRegisterCount && shaders[0].registers[0] == 7;
    }

    Bytes Gfx2()
    {
        Bytes bytes(12, 0xEE); // anywhere in the data
        const size_t file = bytes.size();
        Put(bytes, file, 0x47667832); // "Gfx2"
        Put(bytes, file + 4, 0x20);
        size_t block = file + 0x20;
        for (const uint32_t type : { 6u, 7u, 1u })
        {
            const uint32_t size = type == 6 ? StructureBytes : type == 7 ? ProgramBytes : 0;
            Put(bytes, block, 0x424C4B7B); // "BLK{"
            Put(bytes, block + 16, type);
            Put(bytes, block + 20, size);
            Put(bytes, block + 28, 0);
            if (type == 6)
                PutStructure(bytes, block + 0x20);
            else if (type == 7)
            {
                const Bytes program = Program();
                bytes.insert(bytes.end(), program.begin(), program.end());
            }
            block += 0x20 + size;
        }
        return bytes;
    }

    // A pixel shader that gives its input as its colour; `semantic`: the vertex output the input is linked to.
    latte::FoundShader Linked(uint32_t semantic)
    {
        latte::FoundShader shader;
        shader.registers.resize(latte::PixelRegisterCount);
        shader.registers[0] = 1; // registers
        shader.registers[4] = 1; // inputs
        shader.registers[5] = semantic;
        for (const uint32_t word : { 0u, 0x94200688u }) // EXPORT_DONE of register 0, end of program
            for (int i = 0; i < 4; i++)
                shader.program.push_back(uint8_t(word >> 8 * i));
        return shader;
    }

    // Section 0 holds the list of blocks, section 1 the structure then the program, a block of kind 0x30; with `more`,
    // other sections follow them.
    Bytes Igz(bool more = false, bool pixel = true)
    {
        constexpr uint32_t Records = 0x200, Data = 0x300, Offset = 0x100;
        Bytes bytes;
        Put(bytes, 0x100 + 0xA4, ProgramBytes); // the size at a structure's place, outside its section
        Put(bytes, 0x18, Records);
        Put(bytes, 0x1C, 24);
        Put(bytes, 0x28, Data);
        Put(bytes, 0x2C, Offset + ProgramBytes);
        Put(bytes, Records, 0x4E484D54); // "TMHN", written backwards
        Put(bytes, Records + 4, 1);
        Put(bytes, Records + 8, 24);
        Put(bytes, Records + 12, 16);
        Put(bytes, Records + 16, 0x30u << 24 | ProgramBytes);
        Put(bytes, Records + 20, Offset);
        PutStructure(bytes, Data);
        bytes.resize(Data + Offset);
        const Bytes program = Program(pixel);
        bytes.insert(bytes.end(), program.begin(), program.end());
        for (uint32_t section = 2; more && section < 6; section++)
        {
            Put(bytes, 0x18 + 16 * section, uint32_t(bytes.size()));
            Put(bytes, 0x1C + 16 * section, 4);
            Put(bytes, bytes.size(), 0);
        }
        return bytes;
    }
}

int main()
{
    int failures = 0;
    auto check = [&](const char* what, bool ok) {
        if (!ok)
        {
            fprintf(stderr, "%s\n", what);
            failures++;
        }
    };
    std::vector<std::string> errors;
    std::vector<latte::FoundShader> found;
    const Bytes gfx2 = Gfx2(), igz = Igz();
    latte::FindInGfx2(gfx2, "test", found);
    check("a GFX2 file's shader", Found(found));
    found.clear();
    latte::FindInIgz(igz, "test", found, errors);
    check("an IGZ file's shader", Found(found) && errors.empty());
    found.clear();
    latte::FindInIgz(Igz(true), "test", found, errors);
    check("an IGZ file's shader before its fifth section", Found(found) && errors.empty());

    found.clear();
    latte::FindInIgz(Igz(false, false), "test", found, errors);
    check("a vertex program never takes a pixel shader's structure", found.empty() && !errors.empty());
    errors.clear();

    found.clear();
    for (size_t size = 0; size < igz.size(); size++) // copied: a sanitizer sees a read past the end
        latte::FindInIgz(Bytes(igz.begin(), igz.begin() + ptrdiff_t(size)), "cut", found, errors);
    check("an IGZ file cut short is reported", found.empty() && !errors.empty());
    for (size_t size = 0; size + 0x20 < gfx2.size(); size++) // the last block is empty
        latte::FindInGfx2(Bytes(gfx2.begin(), gfx2.begin() + ptrdiff_t(size)), "cut", found);
    check("a GFX2 file cut short", found.empty());

    std::map<uint64_t, latte::FoundShader> shaders;
    const latte::FoundShader first = Linked(0x80), second = Linked(0x81);
    check("the invented pixel shader is translated", latte::Translate(first).error.empty());
    const uint64_t program = XXH3_64bits(first.program.data(), first.program.size());
    check("a new shader", latte::AddShader(shaders, latte::FoundShader(first)));
    check("the same shader again", !latte::AddShader(shaders, latte::FoundShader(first)));
    check("its program linked to another output", latte::AddShader(shaders, latte::FoundShader(second)));
    check("the two shaders are found under their keys",
        shaders.size() == 2 && shaders.contains(program) &&
            shaders.contains(latte::LinkedHash(program, second.registers)));
    if (failures == 0)
        printf("latte shaders: ok\n");
    return failures == 0 ? 0 : 1;
}
