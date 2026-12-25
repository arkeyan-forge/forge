// A Wii U game's folders (disc/wiiu_title.h) and the reader over them (vfs.h) on invented titles: the base alone, with
// its update, a wrong update, the update alone. Synthetic files in a scratch folder only.
#include "disc/wiiu_title.h"
#include "vfs.h"
#include <cstdio>
#include <fstream>
#include <string>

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

    std::string Text(const DiscFileSystem& disc, const char* path)
    {
        const auto bytes = disc.ReadAll(path);
        return { bytes.begin(), bytes.end() };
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
    fs::create_directories(root / "Encrypted");
    Write(root / "Encrypted" / "title.tmd", "x");
    Title(root / "Broken", "xyz", "0001");
    Title(root / "Half", "0005000012345600", "0001");
    fs::remove_all(root / "Half" / "content");

    disc::WiiUTitle title;
    EXPECT(title.Open(base, {}) == WiiUProblem::None);
    EXPECT(title.TitleId() == 0x0005000012345600 && !title.HasUpdate() && title.Version() == 1);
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

    std::error_code ignored;
    fs::remove_all(root, ignored);
    printf("wiiu title test: %d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
