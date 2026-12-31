// Reads and links an executable built here: a switch, calls to a library, to its data and to a missing weak function, a
// hooked name and one it lacks, then damaged files.
#include "wiiu/loader/link.h"
#include <cstdio>
#define MINIZ_HEADER_FILE_ONLY
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.c> // NOLINT(bugprone-suspicious-include)

using namespace wiiu::loader;

namespace
{
    int checks = 0, failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    constexpr uint32_t Text = 0x02000020, Data = 0x10000000, Bss = 0x10000100;

    using Words = std::vector<uint32_t>;

    std::vector<uint8_t> Bytes(const Words& words)
    {
        std::vector<uint8_t> bytes(words.size() * 4);
        for (size_t i = 0; i < words.size(); i++)
            Write32(bytes.data() + i * 4, words[i]);
        return bytes;
    }

    struct Input
    {
        std::string name;
        uint32_t type, flags, address, link, info;
        std::vector<uint8_t> data;
        uint32_t size = 0; // of a zeroed section
        bool deflated = false;
    };

    std::string g_strings(1, '\0');
    uint32_t String(const std::string& text)
    {
        const uint32_t at = uint32_t(g_strings.size());
        g_strings += text + '\0';
        return at;
    }

    std::vector<uint8_t> MakeRpx(std::vector<Input> sections, uint32_t entry)
    {
        std::string names(1, '\0');
        std::vector<uint32_t> nameOffsets;
        for (const Input& section : sections)
        {
            nameOffsets.push_back(uint32_t(names.size()));
            names += section.name + '\0';
        }
        sections.back().data.assign(names.begin(), names.end()); // .shstrtab, the last
        const uint32_t count = uint32_t(sections.size());
        std::vector<uint8_t> file(52 + size_t(count) * 40);
        const uint8_t ident[] = { 0x7F, 'E', 'L', 'F', 1, 2, 1, 0xCA, 0xFE };
        std::copy(std::begin(ident), std::end(ident), file.begin());
        Write16(&file[16], 0xFE01);
        Write16(&file[18], 20);
        Write32(&file[24], entry);
        Write32(&file[32], 52);
        Write16(&file[46], 40);
        Write16(&file[48], uint16_t(count));
        Write16(&file[50], uint16_t(count - 1));
        for (uint32_t i = 0; i < count; i++)
        {
            Input& section = sections[i];
            std::vector<uint8_t> stored = section.data;
            if (section.deflated)
            {
                mz_ulong length = mz_compressBound(mz_ulong(section.data.size()));
                stored.resize(4 + length);
                Write32(stored.data(), uint32_t(section.data.size()));
                mz_compress(stored.data() + 4, &length, section.data.data(), mz_ulong(section.data.size()));
                stored.resize(4 + length);
            }
            uint8_t* header = &file[52 + size_t(i) * 40];
            const uint32_t fields[] = { nameOffsets[i], section.type,
                section.flags | (section.deflated ? 0x08000000u : 0u), section.address, uint32_t(file.size()),
                section.size != 0 ? section.size : uint32_t(stored.size()), section.link, section.info, 4, 0 };
            for (uint32_t j = 0; j < 10; j++)
                Write32(header + j * 4, fields[j]);
            file.insert(file.end(), stored.begin(), stored.end());
        }
        return file;
    }

    const std::string& File(const Translation& translation, const char* name)
    {
        static const std::string none;
        for (const auto& [fileName, text] : translation.files)
            if (fileName == name)
                return text;
        return none;
    }

    bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
} // namespace

int main()
{
    // main: a switch of three cases, the last one its code, then the calls.
    const Words code = {
        0x3D800000, // 00 lis r12, table@ha
        0x398C0000, // 04 addi r12, r12, table@l
        0x7D8903A6, // 08 mtctr r12
        0x4E800420, // 0C bctr
        0x48000008, // 10 table: b +8 (18)
        0x4800000C, // 14        b +C (20)
        0x48000001, // 18 bl OSReport
        0x3C600000, // 1C lis r3, __gh_FOPEN_MAX@ha
        0x48000001, // 20 bl missing (weak)
        0x4E800020, // 24 blr
        0x38600001, // 28 hooked: li r3, 1
        0x4E800020, // 2C blr
        0x60000000, // 30 helper1, a label: runs into the next one
        0x4E800020, // 34 helper2: blr
        0x3C600000, // 38 last: lis r3, main@h, relocated in the section's last halfword
    };
    const Words data = { 0, 0 }; // hooked, the library's data
    enum : uint16_t
    {
        SecText = 1,
        SecData,
        SecBss,
        SecFunctions,
        SecLibraryData,
        SecSymbols,
        SecStrings,
        SecRelaText,
        SecRelaData,
        SecInfo,
    };
    Words symbols(4);
    auto symbol = [&symbols](const char* name, uint32_t value, uint32_t size, uint32_t kind) {
        symbols.insert(symbols.end(), { String(name), value, size, kind });
    };
    symbol("main", Text, 0x28, 0x12000000u | SecText); // 1
    symbol("hooked", Text + 0x28, 8, 0x12000000u | SecText); // 2
    symbol("last", Text + 0x38, 4, 0x12000000u | SecText); // 3
    symbol("OSReport", 0xC0000008, 0, 0x12000000u | SecFunctions); // 4
    symbol("stdoutLike", 0xC0100008, 0, 0x11000000u | SecLibraryData); // 5
    symbol("missing", 0, 0, 0x22000000u); // 6
    symbol("OSUnused", 0xC0000010, 0, 0x12000000u | SecFunctions); // 7: never referred to
    symbol("helper1", Text + 0x30, 0, 0x10000000u | SecText); // 8
    symbol("helper2", Text + 0x34, 0, 0x10000000u | SecText); // 9
    Words relaText;
    auto relocate = [&relaText](uint32_t address, uint32_t index, uint32_t type, uint32_t addend) {
        relaText.insert(relaText.end(), { address, index << 8 | type, addend });
    };
    relocate(Text + 0x02, 1, 6, 0x10);
    relocate(Text + 0x06, 1, 4, 0x10);
    relocate(Text + 0x18, 4, 10, 0);
    relocate(Text + 0x1E, 5, 6, 0);
    relocate(Text + 0x20, 6, 10, 0);
    relocate(Text + 0x3A, 1, 5, 0);
    relocate(Text + 0x28, 2, 109, 0); // small data: already applied
    const Words relaData = { Data, 2 << 8 | 1, 0, Data + 4, 5 << 8 | 1, 4 };
    Words info(0x60 / 4);
    info[0x24 / 4] = 0x10008000;
    info[0x28 / 4] = 0x10010000;
    info[0x2C / 4] = 0x40000;
    const std::vector<Input> sections = {
        { "", 0, 0, 0, 0, 0, {} },
        { ".text", SectionProgbits, FlagAllocated | FlagCode, Text, 0, 0, Bytes(code), 0, true },
        { ".data", SectionProgbits, FlagAllocated | 1, Data, 0, 0, Bytes(data) },
        { ".bss", SectionZeroed, FlagAllocated | 1, Bss, 0, 0, {}, 0x20 },
        { ".fimport_coreinit", SectionImports, FlagAllocated | FlagCode, 0xC0000000, 0, 0, Bytes({ 1, 2 }) },
        { ".dimport_coreinit", SectionImports, FlagAllocated, 0xC0100000, 0, 0, Bytes({ 1, 2 }) },
        { ".symtab", SectionSymbols, 0, 0, SecStrings, 0, Bytes(symbols), 0, true },
        { ".strtab", SectionStrings, 0, 0, 0, 0, std::vector<uint8_t>(g_strings.begin(), g_strings.end()) },
        { ".rela.text", SectionRelocations, 0, 0, SecSymbols, SecText, Bytes(relaText) },
        { ".rela.data", SectionRelocations, 0, 0, SecSymbols, SecData, Bytes(relaData) },
        { ".rpl_fileinfo", SectionFileInfo, 0, 0, 0, 0, Bytes(info) },
        { ".shstrtab", SectionStrings, 0, 0, 0, 0, {} },
    };
    const std::vector<uint8_t> file = MakeRpx(sections, Text);

    Rpx rpx;
    std::string error;
    EXPECT(ReadRpx(file.data(), file.size(), rpx, error));
    EXPECT(
        rpx.entry == Text && rpx.stackSize == 0x40000 && rpx.smallData == 0x10008000 && rpx.smallData2 == 0x10010000);
    EXPECT(rpx.sections.size() == sections.size() && rpx.sections[SecText].data == Bytes(code));
    EXPECT(rpx.symbols.size() == 10 && rpx.Name(rpx.symbols[2]) == "hooked");
    EXPECT(rpx.relocations.size() == 9);

    Image image;
    EXPECT(Link(rpx, image, error));
    // Only what is referred to; the data on the page after the zeroed section.
    EXPECT(image.imports.size() == 2 && image.imports[0].name == "OSReport" && image.imports[0].library == "coreinit");
    EXPECT(image.imports[0].address == Thunks && !image.imports[0].data && image.spareThunks == Thunks + 4);
    EXPECT(image.imports[1].name == "stdoutLike" && image.imports[1].data && image.imports[1].address == 0x10001000);
    EXPECT(image.dataEnd == 0x10002000);
    auto word = [&image](uint32_t address) {
        for (const Segment& segment : image.segments)
            if (!segment.data.empty() && address >= segment.address && address < segment.address + segment.size)
                return Read32(segment.data.data() + (address - segment.address));
        return 0u;
    };
    EXPECT(word(Text) == 0x3D800200 && word(Text + 4) == 0x398C0030);
    EXPECT(word(Text + 0x18) == (0x48000001 | (Thunks - (Text + 0x18))));
    EXPECT(word(Text + 0x1C) == 0x3C601000);
    EXPECT(word(Text + 0x20) == 0x60000000);
    EXPECT(word(Text + 0x38) == 0x3C600200);
    EXPECT(word(Text + 0x28) == 0x38600001);
    EXPECT(word(Data) == Text + 0x28 && word(Data + 4) == 0x10001004);

    Translation translation;
    EXPECT(Translate(rpx, image, "# comment\nhooked\r\nabsent\n?gone\n?hooked\nbad-name\n", translation, error));
    EXPECT(translation.missing == std::vector<std::string>{ "absent" }); // not what only some versions have
    EXPECT(translation.elf.size() > CodeWindowSize && Read32(translation.elf.data() + 24) == Text);
    uint32_t helperSize = 0;
    for (size_t at = 0x100 + CodeWindowSize; at + 16 <= translation.elf.size(); at += 16)
        if (Read32(translation.elf.data() + at + 4) == Text + 0x30)
            helperSize = Read32(translation.elf.data() + at + 8);
    EXPECT(helperSize == 8);
    EXPECT(Has(File(translation, "switches.toml"),
        "base = 0x200002C\nr = 0\ntable = 0x2000030\nlabels = [0x2000038, 0x2000040, 0x2000038, ]"));
    const std::string& glue = File(translation, "ppc_wiiu_glue.cpp");
    EXPECT(Has(glue, "PPC_FUNC(sub_3E00000) { wiiu_export_OSReport(ctx, base); }"));
    EXPECT(Has(glue, "{ \"stdoutLike\", 0x10001000, nullptr }"));
    EXPECT(Has(glue, "PPC_FUNC(sub_2000048) { wiiu_hook_hooked(ctx, base); }"));
    EXPECT(Has(glue, "PPC_FUNC(wiiu_original_hooked) { __imp__sub_2000048(ctx, base); }"));
    EXPECT(Has(glue, "PPC_FUNC(wiiu_original_absent) {}") && !Has(glue, "\"absent\"") && !Has(glue, "bad-name"));
    EXPECT(!Has(glue, "OSUnused") && !Has(glue, "missing"));
    EXPECT(translation.messages.size() == 4);

    // An executable without its names: what its own section says, at places that exist; another executable's is not read.
    char ours[32];
    snprintf(ours, sizeof(ours), "[%016llX]\n", (unsigned long long)rpx.fingerprint);
    const std::string given =
        std::string("nameless\nplaced\nnowhere\n[1]\nnowhere 0x2000048\n") + ours +
        "nameless 0x2000048 # a function\nplaced 0x10000004\nnowhere 0x200004C\nsetjmp 0x2000058\n";
    EXPECT(Translate(rpx, image, given, translation, error));
    EXPECT(translation.missing == std::vector<std::string>{ "nowhere" });
    const std::string& placed = File(translation, "ppc_wiiu_glue.cpp");
    EXPECT(Has(placed, "PPC_FUNC(sub_2000048) { wiiu_hook_nameless(ctx, base); }"));
    EXPECT(Has(placed, "{ \"placed\", 0x10000004, nullptr }") && !Has(placed, "wiiu_hook_placed"));
    EXPECT(Has(File(translation, "recomp.toml"), "setjmp_address = 0x2000058\n"));

    const std::vector<FunctionName> names = FunctionNames(rpx);
    EXPECT(names.size() == 3 && names[1].name == "hooked" && names[1].address == Text + 0x28);

    // Another file, another fingerprint; damaged ones are refused, never read past their end.
    std::vector<uint8_t> other = file;
    other[17] ^= 1;
    Rpx changed;
    EXPECT(ReadRpx(other.data(), other.size(), changed, error) && changed.fingerprint != rpx.fingerprint);
    for (size_t size = 0; size < file.size(); size += 7)
    {
        const std::vector<uint8_t> cut(file.begin(), file.begin() + ptrdiff_t(size));
        EXPECT(!ReadRpx(cut.data(), cut.size(), changed, error));
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
