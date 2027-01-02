// The 3DS reader (disc/ctr.cpp) on synthetic files: one program content (NCCH) bare, in a cartridge (NCSD) and in an
// installable title (CIA); its extended header, its compressed .code, its RomFS; encrypted content refused; then
// damaged files, each refused or read without going out of bounds.
// ./ArkeyanCtrTest [scratch dir] [--disc <file> [--code <out>] [--exheader <out>]] (a real dump: what it holds).
#include "disc/ctr.h"
#include "host/art/ctr_disc.h"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(cond)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            g_failures++;                                                                                              \
            printf("FAIL line %d: %s\n", __LINE__, #cond);                                                             \
        }                                                                                                              \
    } while (0)

    using Bytes = std::vector<uint8_t>;

    void Put32(Bytes& b, size_t at, uint32_t v)
    {
        for (int i = 0; i < 4; i++)
            b[at + i] = uint8_t(v >> (8 * i));
    }
    void Put64(Bytes& b, size_t at, uint64_t v)
    {
        Put32(b, at, uint32_t(v));
        Put32(b, at + 4, uint32_t(v >> 32));
    }
    void PutBe16(Bytes& b, size_t at, uint32_t v)
    {
        b[at] = uint8_t(v >> 8);
        b[at + 1] = uint8_t(v);
    }
    void PutBe32(Bytes& b, size_t at, uint32_t v)
    {
        PutBe16(b, at, v >> 16);
        PutBe16(b, at + 2, v);
    }
    void PutText(Bytes& b, size_t at, const char* text) { memcpy(b.data() + at, text, strlen(text)); }
    size_t Align(size_t v, size_t to) { return (v + to - 1) / to * to; }

    // The backward LZ, greedy: the longest earlier match from the end down, as the decoder reads it.
    Bytes Compress(const Bytes& plain)
    {
        const size_t n = plain.size();
        Bytes backwards; // the stream from its top byte down
        size_t flagAt = 0;
        int tokens = 8;
        for (size_t p = n; p > 0;)
        {
            if (tokens == 8)
            {
                flagAt = backwards.size();
                backwards.push_back(0);
                tokens = 0;
            }
            size_t bestLength = 0, bestDistance = 0;
            for (size_t d = 3; d <= 0x1002 && p - 1 + d < n; d++)
            {
                size_t length = 0;
                while (length < 18 && length < p && plain[p - 1 - length] == plain[p - 1 - length + d])
                    length++;
                if (length > bestLength)
                {
                    bestLength = length;
                    bestDistance = d;
                }
            }
            if (bestLength >= 3)
            {
                const uint32_t code = uint32_t(bestLength - 3) << 12 | uint32_t(bestDistance - 3);
                backwards[flagAt] |= uint8_t(0x80 >> tokens);
                backwards.push_back(uint8_t(code >> 8));
                backwards.push_back(uint8_t(code));
                p -= bestLength;
            }
            else
                backwards.push_back(plain[--p]);
            tokens++;
        }
        Bytes out(backwards.rbegin(), backwards.rend());
        const uint32_t compressed = uint32_t(out.size() + 8);
        out.resize(out.size() + 8);
        Put32(out, out.size() - 8, compressed | 8u << 24);
        Put32(out, out.size() - 4, uint32_t(n - out.size()));
        return out;
    }

    Bytes Utf16(const char* name)
    {
        Bytes out;
        for (const char* c = name; *c; c++)
        {
            out.push_back(uint8_t(*c));
            out.push_back(0);
        }
        return out;
    }

    // A RomFS: root.txt; data/a.bin; snd/b.bin.
    struct RomFsFile
    {
        const char* name;
        Bytes data;
    };
    Bytes MakeRomFs(const RomFsFile files[3])
    {
        constexpr uint32_t None = 0xFFFFFFFF;
        Bytes dirs, metas, data;
        const auto dirEntry = [&](uint32_t parent, uint32_t sibling, uint32_t child, uint32_t file, const char* name) {
            const size_t at = dirs.size();
            const Bytes n = Utf16(name);
            dirs.resize(at + 0x18 + Align(n.size(), 4));
            Put32(dirs, at, parent);
            Put32(dirs, at + 4, sibling);
            Put32(dirs, at + 8, child);
            Put32(dirs, at + 0x0C, file);
            Put32(dirs, at + 0x10, None);
            Put32(dirs, at + 0x14, uint32_t(n.size()));
            memcpy(dirs.data() + at + 0x18, n.data(), n.size());
        };
        const auto fileEntry = [&](uint32_t parent, const RomFsFile& f) {
            const size_t at = metas.size();
            const Bytes n = Utf16(f.name);
            data.resize(Align(data.size(), 16));
            metas.resize(at + 0x20 + Align(n.size(), 4));
            Put32(metas, at, parent);
            Put32(metas, at + 4, None);
            Put64(metas, at + 8, data.size());
            Put64(metas, at + 0x10, f.data.size());
            Put32(metas, at + 0x18, None);
            Put32(metas, at + 0x1C, uint32_t(n.size()));
            memcpy(metas.data() + at + 0x20, n.data(), n.size());
            data.insert(data.end(), f.data.begin(), f.data.end());
        };
        // Directories: root 0x00, data 0x18, snd 0x38. Files: root.txt 0x00, a.bin 0x30, b.bin 0x5C.
        dirEntry(0, None, 0x18, 0x00, "");
        dirEntry(0, 0x38, None, 0x30, "data");
        dirEntry(0, None, None, 0x5C, "snd");
        fileEntry(0, files[0]);
        fileEntry(0x18, files[1]);
        fileEntry(0x38, files[2]);

        Bytes level(0x28);
        const auto table = [&](size_t slot, const Bytes& t) {
            Put32(level, slot, uint32_t(level.size()));
            Put32(level, slot + 4, uint32_t(t.size()));
            level.insert(level.end(), t.begin(), t.end());
        };
        Put32(level, 0, 0x28);
        table(0x04, Bytes(4, 0xFF)); // one bucket each, unused by the reader
        table(0x0C, dirs);
        table(0x14, Bytes(4, 0xFF));
        table(0x1C, metas);
        level.resize(Align(level.size(), 16));
        Put32(level, 0x24, uint32_t(level.size()));
        level.insert(level.end(), data.begin(), data.end());

        Bytes romFs(0x1000); // the IVFC header, a 0x20-byte master hash, level 3 on its 4 KiB block
        PutText(romFs, 0, "IVFC");
        Put32(romFs, 4, 0x10000);
        Put32(romFs, 8, 0x20);
        Put64(romFs, 0x3C, 0);
        Put64(romFs, 0x44, level.size());
        Put32(romFs, 0x4C, 12);
        romFs.insert(romFs.end(), level.begin(), level.end());
        romFs.resize(Align(romFs.size(), 0x200));
        return romFs;
    }

    struct Program
    {
        Bytes code; // text page, read-only page, data
        Bytes ncch;
    };

    Program MakeNcch(const RomFsFile files[3])
    {
        Program p;
        p.code.resize(0x2000 + 0x234);
        for (size_t i = 0; i < p.code.size(); i++)
            p.code[i] = uint8_t(i % 0x500 < 0x40 ? i : (i / 7) % 23); // runs to compress, some literals
        const Bytes stored = Compress(p.code);

        Bytes exeFs(0x200);
        PutText(exeFs, 0, ".code");
        Put32(exeFs, 12, uint32_t(stored.size()));
        exeFs.insert(exeFs.end(), stored.begin(), stored.end());
        exeFs.resize(Align(exeFs.size(), 0x200));
        PutText(exeFs, 16, "icon");
        Put32(exeFs, 16 + 8, uint32_t(exeFs.size() - 0x200));
        Put32(exeFs, 16 + 12, 4);
        exeFs.insert(exeFs.end(), { 'I', 'C', 'O', 'N' });
        exeFs.resize(Align(exeFs.size(), 0x200));

        const Bytes romFs = MakeRomFs(files);
        Bytes& n = p.ncch;
        n.resize(0xA00); // header, then the extended header and its access descriptor
        PutText(n, 0x100, "NCCH");
        Put64(n, 0x118, 0x0004000000123400);
        PutText(n, 0x150, "CTR-P-TEST");
        Put32(n, 0x180, 0x400);
        n[0x188 + 5] = 0x03; // data, executable
        n[0x188 + 7] = 0x04; // NoCrypto
        Put32(n, 0x1A0, 5);
        Put32(n, 0x1A4, uint32_t(exeFs.size() / 0x200));
        Put32(n, 0x1B0, uint32_t(5 + exeFs.size() / 0x200));
        Put32(n, 0x1B4, uint32_t(romFs.size() / 0x200));
        const size_t x = 0x200;
        PutText(n, x, "Test");
        n[x + 0x0D] = 1;
        const uint32_t segments[3][3] = { { 0x100000, 1, 0x1000 }, { 0x101000, 1, 0xF00 }, { 0x102000, 1, 0x234 } };
        for (int s = 0; s < 3; s++)
            for (int f = 0; f < 3; f++)
                Put32(n, x + 0x10 + s * 0x10 + f * 4, segments[s][f]);
        Put32(n, x + 0x1C, 0x4000);
        Put32(n, x + 0x3C, 0x800);
        Put64(n, x + 0x1C0, 0x20000);
        PutText(n, x + 0x250, "fs:USER");
        PutText(n, x + 0x258, "ir:USER");
        for (int i = 0; i < 28; i++)
            Put32(n, x + 0x370 + i * 4, 0xFFFFFFFF);
        Put32(n, x + 0x374, 0xFC00021D);
        n.insert(n.end(), exeFs.begin(), exeFs.end());
        n.insert(n.end(), romFs.begin(), romFs.end());
        Put32(n, 0x104, uint32_t(n.size() / 0x200));
        return p;
    }

    Bytes MakeNcsd(const Bytes& ncch)
    {
        Bytes f(0x4000);
        PutText(f, 0x100, "NCSD");
        Put32(f, 0x120, 0x20);
        Put32(f, 0x124, uint32_t(ncch.size() / 0x200));
        f.insert(f.end(), ncch.begin(), ncch.end());
        Put32(f, 0x104, uint32_t(f.size() / 0x200));
        return f;
    }

    Bytes MakeCia(const Bytes& ncch, uint16_t contentType)
    {
        const uint32_t tmdHeader = 0x140, tmdSize = tmdHeader + 0xC4 + 0x900 + 0x30;
        Bytes f(0x2020);
        Put32(f, 0, 0x2020);
        Put32(f, 0x08, 0x10); // certificates
        Put32(f, 0x0C, 0x10); // ticket
        Put32(f, 0x10, tmdSize);
        Put64(f, 0x18, ncch.size());
        f[0x20] = 0x80; // content 0 present
        f.resize(Align(f.size(), 64) + 0x40 + 0x40);
        const size_t tmd = f.size();
        f.resize(tmd + tmdSize);
        PutBe32(f, tmd, 0x10004);
        PutBe16(f, tmd + tmdHeader + 0x9E, 1);
        const size_t record = tmd + tmdHeader + 0xC4 + 0x900;
        PutBe16(f, record + 6, contentType);
        PutBe32(f, record + 8, 0);
        PutBe32(f, record + 12, uint32_t(ncch.size()));
        f.resize(Align(f.size(), 64));
        f.insert(f.end(), ncch.begin(), ncch.end());
        return f;
    }

    bool Write(const std::filesystem::path& path, const Bytes& data)
    {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        return bool(out);
    }

    std::string Path(const std::filesystem::path& p) { return reinterpret_cast<const char*>(p.u8string().c_str()); }
    std::filesystem::path FromUtf8(const char* s) { return std::u8string(reinterpret_cast<const char8_t*>(s)); }

    // Everything the reader gives, read back: nothing it lists may lie outside the file.
    void ReadAll(const disc::CtrTitle& title)
    {
        Bytes out;
        std::string error;
        (void)title.Code(out, error);
        (void)title.ExeFsFile("icon", out);
        for (const disc::CtrTitle::File& f : title.Files())
        {
            out.resize(size_t(std::min<uint64_t>(f.size, 1u << 20)));
            EXPECT(title.Read(f.offset, out.data(), out.size()));
        }
    }

    int CheckRealDump(const char* path, const char* codeOut, const char* exheaderOut)
    {
        disc::CtrTitle title;
        std::string error;
        if (!title.Open(path, error))
        {
            printf("refused: %s\n", error.c_str());
            return 1;
        }
        const disc::CtrTitle::Program& p = title.Info();
        printf("%s, program %016llx, \"%s\", kernel release 0x%X\n", title.ProductCode().c_str(),
            static_cast<unsigned long long>(title.ProgramId()), p.title.c_str(), p.kernelRelease);
        const disc::CtrTitle::Segment* segments[3] = { &p.text, &p.readOnly, &p.data };
        const char* names[3] = { "text", "read-only", "data" };
        for (int i = 0; i < 3; i++)
            printf("%-9s 0x%08X, %u pages, %u bytes\n", names[i], segments[i]->address, segments[i]->pages,
                segments[i]->size);
        printf("stack %u, bss %u, save data %llu, code %s\n", p.stackSize, p.bssSize,
            static_cast<unsigned long long>(p.saveDataSize), p.compressedCode ? "compressed" : "stored");
        printf("services (%zu):", p.services.size());
        for (const std::string& s : p.services)
            printf(" %s", s.c_str());
        printf("\n");
        uint64_t files = 0, dirs = 0, bytes = 0;
        for (const disc::CtrTitle::File& f : title.Files())
        {
            dirs += f.directory;
            files += !f.directory;
            bytes += f.size;
        }
        printf("RomFS: %llu files, %llu folders, %llu bytes\n", static_cast<unsigned long long>(files),
            static_cast<unsigned long long>(dirs), static_cast<unsigned long long>(bytes));
        Bytes code;
        if (!title.Code(code, error))
        {
            printf(".code: %s\n", error.c_str());
            return 1;
        }
        printf(".code: %zu bytes\n", code.size());
        if (codeOut && !Write(FromUtf8(codeOut), code))
            return 1;
        Bytes exheader;
        if (exheaderOut && !(title.ExtendedHeader(exheader) && Write(FromUtf8(exheaderOut), exheader)))
            return 1;
        return 0;
    }
}

int main(int argc, char** argv)
{
    std::filesystem::path scratch = std::filesystem::temp_directory_path();
    const char *realDump = nullptr, *codeOut = nullptr, *exheaderOut = nullptr;
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--disc") == 0 && i + 1 < argc)
            realDump = argv[++i];
        else if (strcmp(argv[i], "--code") == 0 && i + 1 < argc)
            codeOut = argv[++i];
        else if (strcmp(argv[i], "--exheader") == 0 && i + 1 < argc)
            exheaderOut = argv[++i];
        else
            scratch = argv[i];
    }
    if (realDump)
        return CheckRealDump(realDump, codeOut, exheaderOut);
    // Named per run: two checkouts' runs at once must not share it.
    const std::filesystem::path root =
        scratch / ("arkeyan-ctr-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code removeError;
    std::filesystem::create_directories(root);

    // The compression on its own: a round trip, then damaged footers.
    {
        Bytes plain(5000);
        for (size_t i = 0; i < plain.size(); i++)
            plain[i] = uint8_t(i % 97 < 50 ? i % 7 : i * 13);
        const Bytes stored = Compress(plain);
        EXPECT(stored.size() < plain.size());
        Bytes out;
        EXPECT(disc::CtrDecompressCode(stored.data(), stored.size(), out) && out == plain);
        Bytes bad = stored;
        Put32(bad, bad.size() - 8, uint32_t(bad.size() + 1) | 8u << 24); // larger than the buffer
        EXPECT(!disc::CtrDecompressCode(bad.data(), bad.size(), out));
        bad = stored;
        Put32(bad, bad.size() - 8, uint32_t(bad.size()) | 4u << 24); // a footer shorter than itself
        EXPECT(!disc::CtrDecompressCode(bad.data(), bad.size(), out));
        EXPECT(!disc::CtrDecompressCode(stored.data(), 7, out));
        // Any byte changed: refused or decoded, never out of bounds (the sanitizers' builds check the second).
        for (size_t i = 0; i + 8 < stored.size(); i += 3)
        {
            bad = stored;
            bad[i] ^= 0xA5;
            (void)disc::CtrDecompressCode(bad.data(), bad.size(), out);
        }
        // A buffer stored as is below the compressed part.
        Bytes prefixed = { 1, 2, 3, 4 };
        prefixed.insert(prefixed.end(), stored.begin(), stored.end());
        Bytes expected = { 1, 2, 3, 4 };
        expected.insert(expected.end(), plain.begin(), plain.end());
        EXPECT(disc::CtrDecompressCode(prefixed.data(), prefixed.size(), out) && out == expected);
    }

    const RomFsFile files[3] = { { "root.txt", { 'h', 'i' } }, { "a.bin", Bytes(0x345, 0x5A) },
        { "b.bin", Bytes(17, 0x33) } };
    const Program program = MakeNcch(files);
    const Bytes ncsd = MakeNcsd(program.ncch), cia = MakeCia(program.ncch, 0);
    EXPECT(Write(root / "game.cxi", program.ncch));
    EXPECT(Write(root / "game.3ds", ncsd));
    EXPECT(Write(root / "game.cia", cia));

    for (const char* name : { "game.cxi", "game.3ds", "game.cia" })
    {
        disc::CtrTitle title;
        std::string error;
        EXPECT(title.Open(Path(root / name).c_str(), error));
        printf("%s: %s\n", name, error.empty() ? "ok" : error.c_str());
        EXPECT(title.ProductCode() == "CTR-P-TEST" && title.ProgramId() == 0x0004000000123400);
        const disc::CtrTitle::Program& p = title.Info();
        EXPECT(p.title == "Test" && p.compressedCode);
        EXPECT(p.text.address == 0x100000 && p.text.pages == 1 && p.text.size == 0x1000);
        EXPECT(p.readOnly.address == 0x101000 && p.readOnly.size == 0xF00);
        EXPECT(p.data.address == 0x102000 && p.data.size == 0x234);
        EXPECT(p.stackSize == 0x4000 && p.bssSize == 0x800 && p.saveDataSize == 0x20000);
        EXPECT(p.kernelRelease == 0x21D);
        EXPECT((p.services == std::vector<std::string>{ "fs:USER", "ir:USER" }));
        Bytes code, icon, exheader;
        EXPECT(title.Code(code, error) && code == program.code);
        EXPECT(title.ExeFsFile("icon", icon) && icon == Bytes({ 'I', 'C', 'O', 'N' }));
        EXPECT(!title.ExeFsFile("banner", icon));
        EXPECT(title.ExtendedHeader(exheader) && exheader.size() == 0x400 && memcmp(exheader.data(), "Test", 4) == 0);

        // The picture readers' view (host/art/ctr_disc.h): the RomFS from its root, any case, and the icon.
        const art::Disc view = art::ReadFrom(title);
        uint8_t two[2]{}, four[4]{};
        EXPECT(view.size("data/a.bin") == 0x345 && view.size("SND/B.bin") == files[2].data.size());
        EXPECT(view.size("data") == 0 && view.size("romfs/root.txt") == 0);
        EXPECT(view.read("root.txt", 0, 2, two) && two[0] == 'h' && two[1] == 'i' && !view.read("root.txt", 1, 2, two));
        EXPECT(view.size("exefs/icon") == 4 && view.read("exefs/icon", 0, 4, four) && memcmp(four, "ICON", 4) == 0);
        EXPECT((view.files() == std::vector<std::string>{ "root.txt", "data/a.bin", "snd/b.bin", "exefs/icon" }));

        const std::vector<disc::CtrTitle::File>& list = title.Files();
        EXPECT(list.size() == 5);
        const char* paths[5] = { "romfs/root.txt", "romfs/data", "romfs/data/a.bin", "romfs/snd", "romfs/snd/b.bin" };
        const Bytes* contents[5] = { &files[0].data, nullptr, &files[1].data, nullptr, &files[2].data };
        for (size_t i = 0; i < list.size() && i < 5; i++)
        {
            EXPECT(list[i].path == paths[i]);
            EXPECT(list[i].directory == (contents[i] == nullptr));
            if (!contents[i])
                continue;
            Bytes back(list[i].size);
            EXPECT(list[i].size == contents[i]->size() && title.Read(list[i].offset, back.data(), back.size()) &&
                   back == *contents[i]);
        }
        uint8_t level[4] = {};
        EXPECT(title.RomFsSize() > 0x28 && title.Read(title.RomFsOffset(), level, 4) && level[0] == 0x28 &&
               list.size() == 5 && list[0].offset > title.RomFsOffset());
    }

    // Encrypted content: refused with a message that says so.
    {
        Bytes encrypted = program.ncch;
        encrypted[0x188 + 7] = 0;
        EXPECT(Write(root / "encrypted.cxi", encrypted));
        EXPECT(Write(root / "encrypted.cia", MakeCia(program.ncch, 1)));
        for (const char* name : { "encrypted.cxi", "encrypted.cia" })
        {
            disc::CtrTitle title;
            std::string error;
            EXPECT(!title.Open(Path(root / name).c_str(), error) && error.find("encrypted") == 0);
        }
        disc::CtrTitle title;
        std::string error;
        EXPECT(!title.Open(Path(root / "missing.3ds").c_str(), error));
        EXPECT(Write(root / "other.bin", Bytes(0x400, 0x11)));
        EXPECT(!title.Open(Path(root / "other.bin").c_str(), error) && error.find("not a 3DS file") == 0);
    }

    // Damaged files: cut short, then one byte changed at a time across every header and table. Each is refused or
    // read, never out of bounds; the RomFS's link loop ends.
    {
        uint32_t seed = 12345;
        const auto next = [&] {
            seed = seed * 1103515245 + 12345;
            return seed >> 8;
        };
        int opened = 0, tried = 0;
        const auto attempt = [&](const Bytes& bytes) {
            EXPECT(Write(root / "damaged.3ds", bytes));
            disc::CtrTitle title;
            std::string error;
            tried++;
            if (title.Open(Path(root / "damaged.3ds").c_str(), error))
            {
                opened++;
                ReadAll(title);
            }
        };
        for (size_t cut = 0; cut < ncsd.size(); cut += ncsd.size() / 61 + 1)
            attempt(Bytes(ncsd.begin(), ncsd.begin() + ptrdiff_t(cut)));
        const size_t romFs = 0x4000 + 0xA00 + 0x4000; // generous: the exefs, then the RomFS's header and tables
        for (int i = 0; i < 1500; i++)
        {
            Bytes bad = ncsd;
            const size_t at = i < 1000 ? 0x4000 + next() % std::min(ncsd.size() - 0x4000, romFs) : next() % 0x200;
            bad[at] = uint8_t(next());
            attempt(bad);
        }
        // Links that loop: data/'s next sibling is itself, then root.txt's next file is itself.
        const size_t ncch = 0x4000,
                     level = ncch + size_t(ncsd[ncch + 0x1B0] | ncsd[ncch + 0x1B1] << 8) * 0x200 + 0x1000;
        const size_t dirs = level + (ncsd[level + 0x0C] | ncsd[level + 0x0D] << 8);
        const size_t metas = level + (ncsd[level + 0x1C] | ncsd[level + 0x1D] << 8);
        Bytes loop = ncsd;
        Put32(loop, dirs + 0x18 + 4, 0x18);
        EXPECT(Write(root / "loop.3ds", loop));
        loop = ncsd;
        Put32(loop, metas + 4, 0);
        EXPECT(Write(root / "loop2.3ds", loop));
        for (const char* name : { "loop.3ds", "loop2.3ds" })
        {
            disc::CtrTitle title;
            std::string error;
            EXPECT(!title.Open(Path(root / name).c_str(), error) && error.find("damaged RomFS") == 0);
        }
        printf("damaged: %d of %d opened\n", opened, tried);
        EXPECT(opened > 0 && opened < tried);
    }

    std::filesystem::remove_all(root, removeError);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
