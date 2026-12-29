// A Wii U game's folders (disc/wiiu_title.h) and the reader over them (vfs.h) on invented titles: the base alone, with
// its update, a wrong update, the update alone, and the same in .wua archives (disc/wua.h), damaged ones too. Synthetic
// files in a scratch folder only.
#include "disc/wiiu_title.h"
#include "disc/wua.h"
#include "vfs.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include <zstd.h>

namespace
{
    namespace fs = std::filesystem;
    int g_failures = 0;
#define EXPECT(cond)                                                                                                   \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            g_failures++;                                                                                              \
            printf("FAIL line %d: %s\n", __LINE__, #cond);                                                             \
        }                                                                                                              \
    } while (0)

    void Write(const fs::path& path, const std::string& text)
    {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    void Title(const fs::path& folder, const std::string& id, const std::string& version)
    {
        Write(folder / "code" / "app.xml", "\xEF\xBB\xBF<?xml version=\"1.0\"?>\r\n<app type=\"complex\">\r\n  "
                                           "<version type=\"unsignedInt\">15</version>\r\n"
                                           "  <title_id type=\"hexBinary\" length=\"8\">" +
                                               id + "</title_id>\r\n  <title_version type=\"hexBinary\" length=\"2\">" +
                                               version + "</title_version>\r\n</app>");
        Write(folder / "code" / "game.rpx", id);
        Write(folder / "content" / "archives" / "a.pak", "a of " + id);
    }

    std::string Bytes(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), {} };
    }

    std::string Be(uint64_t value, int count)
    {
        std::string bytes;
        while (count-- > 0)
            bytes += char(value >> (8 * count));
        return bytes;
    }

    // The .wua of these titles' folders, each under its own name: the folders breadth first, as the tree wants them.
    std::string Archive(const std::vector<std::pair<std::string, fs::path>>& titles)
    {
        struct Node
        {
            std::string name;
            std::vector<fs::path> from; // a folder: what it holds comes from there
            std::string file;
            bool directory;
        };
        std::vector<Node> nodes{ { "", {}, "", true } };
        for (const auto& [name, folder] : titles)
            nodes.push_back({ name, { folder }, "", true });
        std::string stream, names, tree;
        for (size_t i = 0; i < nodes.size(); i++)
        {
            const uint64_t name = i == 0 ? 0x7FFFFFFF : names.size();
            // The two forms of a name's length.
            if (i != 0)
                names += (i % 2 != 0 ? Be(nodes[i].name.size(), 1) : Be(0x80 | nodes[i].name.size(), 1) + Be(0, 1)) +
                         nodes[i].name;
            if (!nodes[i].directory)
            {
                tree += Be(0x80000000 | name, 4) + Be(stream.size(), 4) + Be(nodes[i].file.size(), 4) + Be(0, 4);
                stream += nodes[i].file;
                continue;
            }
            const size_t first = i == 0 ? 1 : nodes.size();
            if (i != 0)
                for (const auto& entry : fs::directory_iterator(fs::path(nodes[i].from[0])))
                    nodes.push_back({ entry.path().filename().string(), { entry.path() },
                        entry.is_directory() ? "" : Bytes(entry.path()), entry.is_directory() });
            const size_t count = i == 0 ? titles.size() : nodes.size() - first;
            tree += Be(name, 4) + Be(first, 4) + Be(count, 4) + Be(0, 4);
        }
        stream.resize((stream.size() + 0xFFFF) / 0x10000 * 0x10000);
        std::string data, records;
        for (size_t at = 0; at < stream.size(); at += 0x10000)
        {
            if (at / 0x10000 % 16 == 0)
                records += Be(data.size(), 8);
            std::string packed(ZSTD_compressBound(0x10000), 0);
            packed.resize(ZSTD_compress(packed.data(), packed.size(), &stream[at], 0x10000, 6));
            if (packed.size() >= 0x10000)
                packed = stream.substr(at, 0x10000);
            data += packed;
            records += Be(packed.size() - 1, 2);
        }
        records.resize((records.size() + 39) / 40 * 40);
        std::string file = data, footer;
        for (const std::string* section : { &data, &records, &names, &tree })
        {
            footer += Be(section == &data ? 0 : file.size(), 8) + Be(section->size(), 8);
            if (section != &data)
                file += *section;
        }
        footer += Be(file.size(), 8) + Be(0, 8) + Be(file.size(), 8) + Be(0, 8) + std::string(32, 0);
        return file + footer + Be(file.size() + 144, 8) + Be(0x61BF3A01, 4) + Be(0x169F52D6, 4);
    }

    std::string Text(const DiscFileSystem& disc, const char* path)
    {
        const auto bytes = disc.ReadAll(path);
        return { bytes.begin(), bytes.end() };
    }

    // Archives of the same titles, and what a damaged one does: refused or read, never a read outside its tables.
    void Archives(const fs::path& root, const fs::path& base, const fs::path& update, const fs::path& other)
    {
        using disc::WiiUProblem;
        // 40 blocks (three records), half of them stored as they are.
        std::string big;
        for (uint32_t i = 0, seed = 1; i < 0x280000; i++)
            big += char((i >> 16) % 2 == 0 ? i >> 8 : (seed = seed * 1103515245 + 12345) >> 16);
        Write(base / "content" / "big.bin", big);
        const fs::path game = root / "Game.wua", both = root / "both.WUA", patch = root / "patch.wua";
        const std::string whole = Archive({ { "0005000012345600_v1", base } });
        Write(game, whole);
        Write(both, Archive({ { "0005000012345600_v1", base }, { "0005000e12345600_v97", update } }));
        Write(patch, Archive({ { "0005000e12345600_v97", update } }));
        Write(root / "other.wua", Archive({ { "0005000e12345700_v16", other } }));

        disc::WiiUTitle title;
        std::string bytes;
        EXPECT(title.Open(game, {}) == WiiUProblem::None && title.Base() == game && !title.HasUpdate());
        EXPECT(title.TitleId() == 0x0005000012345600 && title.Version() == 1 && title.Product() == "BXYE");
        EXPECT(title.Read("content/BIG.bin", bytes) && bytes == big && title.Resolve("content/big.bin").empty());
        EXPECT(!title.Read("content/archives/update.pak", bytes) && !title.Read("content", bytes));
        for (const auto& [from, with] : std::map<fs::path, fs::path>{ { both, {} }, { game, patch }, { base, patch } })
        {
            EXPECT(title.Open(from, with) == WiiUProblem::None && title.HasUpdate() && title.Version() == 97);
            EXPECT(title.Read("code/game.rpx", bytes) && bytes == "0005000E12345600");
            EXPECT(title.Read("content/archives/only.pak", bytes) && bytes == "base only");
        }
        EXPECT(title.Open(game, update) == WiiUProblem::None &&
               title.Resolve("code/game.rpx") == update / "code" / "game.rpx");
        EXPECT(title.Open(patch, {}) == WiiUProblem::UpdateAlone && title.Open(game, game) == WiiUProblem::NotAnUpdate);
        EXPECT(title.Open(game, root / "other.wua") == WiiUProblem::OtherUpdate);
        EXPECT(disc::WiiUTitleFolder(game) == game);

        const std::u8string text = both.u8string(), gameText = game.u8string(), patchText = patch.u8string();
        DiscFileSystem disc;
        EXPECT(disc.Open(reinterpret_cast<const char*>(text.c_str())));
        EXPECT(
            Text(disc, "archives/a.pak") == "a of 0005000E12345600" && Text(disc, "archives/Only.pak") == "base only");
        EXPECT(Text(disc, "big.bin") == big && disc.List("archives").size() == 3 && disc.Find("code") == nullptr);
        char part[100];
        const DiscFileSystem::Entry* entry = disc.Find("big.bin");
        EXPECT(entry != nullptr && disc.Read(*entry, 0xFFF0, part, 100) == 100 &&
               big.compare(0xFFF0, 100, part, 100) == 0);
        EXPECT(entry != nullptr && disc.Read(*entry, big.size() - 10, part, 100) == 10);
        EXPECT(disc.OpenWiiU(
                   reinterpret_cast<const char*>(gameText.c_str()), reinterpret_cast<const char*>(patchText.c_str())) &&
               Text(disc, "archives/update.pak") == "new");

        const fs::path damaged = root / "damaged.wua";
        Write(damaged, whole.substr(0, whole.size() / 2));
        EXPECT(title.Open(damaged, {}) == WiiUProblem::Damaged && disc::WiiUTitleFolder(damaged) == damaged);
        EXPECT(title.Open(base, damaged) == WiiUProblem::Damaged);
        // Every byte of the tables and the footer, one at a time.
        const size_t tables = whole.size() - 144 - 8 * 16 - 200;
        for (size_t at = tables; at < whole.size(); at++)
        {
            std::string bad = whole;
            bad[at] = char(~bad[at]);
            Write(damaged, bad);
            disc::WuaArchive archive;
            if (archive.Open(damaged))
                for (const auto& [path, file] : archive.Files())
                {
                    std::string out(size_t(file.size), 0);
                    archive.Read(file.offset, out.data(), out.size());
                }
        }
    }
}

int main(int argc, char** argv)
{
    using disc::WiiUProblem;
    if (argc < 2)
        return 2;
    // An accent and a space: a player's folder names.
    const fs::path root = fs::path(argv[1]) / fs::path(u8"D\u00E9mo jeux");
    fs::remove_all(root);
    const fs::path base = root / "Game [Base]", update = root / "Game [Update]", other = root / "Other [Update]";
    Title(base, "0005000012345600", "0001");
    Title(update, "0005000E12345600", "0061");
    Title(other, "0005000E12345700", "0010");
    Write(base / "content" / "archives" / "Only.pak", "base only");
    Write(update / "content" / "archives" / "update.pak", "new");
    const auto meta = [](const std::string& code) {
        return "<?xml version=\"1.0\"?>\r\n<menu>\r\n  <product_code type=\"string\" length=\"32\">" + code +
               "</product_code>\r\n</menu>";
    };
    Write(base / "meta" / "meta.xml", meta("WUP-P-BXYE"));
    fs::create_directories(root / "Encrypted");
    Write(root / "Encrypted" / "title.tmd", "x");
    Title(root / "Broken", "xyz", "0001");
    Title(root / "Half", "0005000012345600", "0001");
    fs::remove_all(root / "Half" / "content");

    disc::WiiUTitle title;
    EXPECT(title.Open(base, {}) == WiiUProblem::None);
    EXPECT(title.TitleId() == 0x0005000012345600 && !title.HasUpdate() && title.Version() == 1);
    EXPECT(title.Product() == "BXYE" && disc::WiiURegion(title.Product()) == std::string("North America"));
    for (const char* bad : { "", "BXYE", "WUP-P-BX", "WUP-P-bxye", "WUP-P-ABXYE" })
    {
        Write(other / "meta" / "meta.xml", meta(bad));
        disc::WiiUFolder read;
        WiiUProblem problem;
        EXPECT(disc::ReadWiiUFolder(other, read, problem) && read.product.empty());
    }
    fs::remove_all(other / "meta");
    EXPECT(title.Resolve("code/game.rpx") == base / "code" / "game.rpx");
    EXPECT(title.Resolve("content/ARCHIVES/only.PAK").filename().string().size() == 8);
    EXPECT(title.Resolve("content/archives/update.pak").empty() && title.Resolve("../x").empty());

    EXPECT(title.Open(base, update) == WiiUProblem::None);
    EXPECT(title.Open(base / "content", update / "code") == WiiUProblem::None && title.Base() == base);
    EXPECT(title.HasUpdate() && title.Version() == 97 && title.TitleId() == 0x0005000012345600);
    EXPECT(title.Resolve("code/game.rpx") == update / "code" / "game.rpx");
    EXPECT(!title.Resolve("content/archives/only.pak").empty() && title.ContentFolders().size() == 2);

    EXPECT(title.Open(update, {}) == WiiUProblem::UpdateAlone && title.Resolve("code/game.rpx").empty());
    EXPECT(title.Open(base, other) == WiiUProblem::OtherUpdate);
    EXPECT(title.Open(base, base) == WiiUProblem::NotAnUpdate);
    EXPECT(title.Open(base, root / "Encrypted") == WiiUProblem::NotAnUpdate);
    EXPECT(title.Open(root / "Encrypted", {}) == WiiUProblem::NotAFolder);
    EXPECT(title.Open(root / "Broken", {}) == WiiUProblem::Damaged);
    EXPECT(title.Open(root / "Half", {}) == WiiUProblem::Damaged);
    EXPECT(title.Open({}, {}) == WiiUProblem::NotAFolder);
    EXPECT(!title.HasUpdate() && title.Base().empty()); // a refused title leaves nothing of the one before

    EXPECT(disc::WiiUTitleFolder(base) == base && disc::WiiUTitleFolder(base / "") == base);
    EXPECT(
        disc::WiiUTitleFolder(base / "content") == base && disc::WiiUTitleFolder(base / "code" / "game.rpx") == base);
    EXPECT(disc::WiiUTitleFolder(root).empty());
    EXPECT(disc::FindWiiUFolderBeside(base, disc::WiiUUpdateOf(0x0005000012345600)) == update);
    EXPECT(disc::FindWiiUFolderBeside(other, disc::WiiUGameOf(0x0005000E12345700)).empty());

    auto utf8 = [](const fs::path& path) {
        const std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    };
    DiscFileSystem disc;
    EXPECT(disc.Open(utf8(base).c_str()) && Text(disc, "/archives/a.pak") == "a of 0005000012345600");
    EXPECT(disc.Find("archives/update.pak") == nullptr);
    EXPECT(disc.OpenWiiU(utf8(base).c_str(), utf8(update).c_str()));
    EXPECT(Text(disc, "archives/A.pak") == "a of 0005000E12345600" && Text(disc, "archives/only.pak") == "base only");
    EXPECT(Text(disc, "archives/update.pak") == "new" && disc.List("archives").size() == 3);
    EXPECT(!disc.OpenWiiU(utf8(update).c_str(), nullptr) && !disc.OpenWiiU(utf8(base).c_str(), utf8(other).c_str()));
    EXPECT(!disc.Open(utf8(root / "Encrypted").c_str()));

    fs::remove_all(root / "Half");
    fs::remove_all(root / "Broken");
    Archives(root, base, update, other);

    std::error_code ignored;
    fs::remove_all(root, ignored);
    printf("wiiu title test: %d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
