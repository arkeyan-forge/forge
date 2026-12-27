// Finds an invented shader in an invented GFX2 file and IGZ file, whole and cut short.
#include "latte_shaders.h"
#include "wiiu/latte/translate.h"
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

    // The structure, its first register telling it apart, and a program of bytes 0x5A.
    void PutStructure(Bytes& bytes, size_t at)
    {
        Put(bytes, at + StructureBytes - 4, 0);
        Put(bytes, at, 7);
        Put(bytes, at + 0x10, 1);
        Put(bytes, at + 0xA4, ProgramBytes);
    }

    bool Found(const std::vector<latte::FoundShader>& shaders)
    {
        return shaders.size() == 1 && shaders[0].stage == latte::Stage::Pixel &&
               shaders[0].program == Bytes(ProgramBytes, 0x5A) &&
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
            else
                bytes.insert(bytes.end(), size, 0x5A);
            block += 0x20 + size;
        }
        return bytes;
    }

    // Section 0 holds the list of blocks, section 1 the structure then the program, a block of kind 0x30.
    Bytes Igz()
    {
        constexpr uint32_t Records = 0x200, Data = 0x300, Program = 0x100;
        Bytes bytes;
        Put(bytes, 0x18, Records);
        Put(bytes, 0x1C, 24);
        Put(bytes, 0x28, Data);
        Put(bytes, 0x2C, Program + ProgramBytes);
        Put(bytes, Records, 0x4E484D54); // "TMHN", written backwards
        Put(bytes, Records + 4, 1);
        Put(bytes, Records + 8, 24);
        Put(bytes, Records + 12, 16);
        Put(bytes, Records + 16, 0x30u << 24 | ProgramBytes);
        Put(bytes, Records + 20, Program);
        PutStructure(bytes, Data);
        bytes.resize(Data + Program);
        bytes.insert(bytes.end(), ProgramBytes, 0x5A);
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
    for (size_t size = 0; size < igz.size(); size++) // copied: a sanitizer sees a read past the end
        latte::FindInIgz(Bytes(igz.begin(), igz.begin() + ptrdiff_t(size)), "cut", found, errors);
    check("an IGZ file cut short is reported", found.empty() && !errors.empty());
    for (size_t size = 0; size + 0x20 < gfx2.size(); size++) // the last block is empty
        latte::FindInGfx2(Bytes(gfx2.begin(), gfx2.begin() + ptrdiff_t(size)), "cut", found);
    check("a GFX2 file cut short", found.empty());
    if (failures == 0)
        printf("latte shaders: ok\n");
    return failures == 0 ? 0 : 1;
}
