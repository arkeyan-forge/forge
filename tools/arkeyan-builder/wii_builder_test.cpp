#include "wii_build.h"
#include "game_folder.h"
#include "rso_link_fixture.h"
#include "rso_link.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace arkeyan_builder;
static int g_checks = 0, g_failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

static std::string Read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
}

static void TestMetadata(const fs::path& source)
{
    const auto game = ReadGame("racing", ReadKeyValues(source / "games/racing/racing/game.txt"));
    CHECK(game.id == "racing" && game.name == "Skylanders SuperChargers Racing");
    CHECK(game.runtime == "Skylanders SuperChargers Racing");
    CHECK(game.platform == "wii" && game.toml == "Racing.toml");
    CHECK(game.shaders.empty() && game.xexSha256.empty());
    CHECK(game.wiiIds == std::vector<std::string>{ "SKNP52" });
    CHECK(game.wii.elf == "files/goliath.engine.wii.final.elf");
    CHECK(game.wii.rso == "files/Data/gamelogic.rso");
    CHECK(game.wii.module == 0x81800000 && game.wii.exports == 0x80510498 && game.wii.exportCount == 206);
    auto xbox = ReadGame("synthetic", { { "wii_ids", "SKNP52" }, { "xex_sha256", "synthetic" } });
    CHECK(xbox.platform == "xbox360" && xbox.wiiIds == game.wiiIds);
    std::vector<Game> games{ xbox, game };
    CHECK(FindGameByWiiId(games, "SKNP52") == &games[1]);
    CHECK(FindGameByWiiId(games, "SKNE52") == nullptr);
    CHECK(FindGameByWiiId(games, "") == nullptr);
    CHECK(FindGameByWiiId({}, "SKNP52") == nullptr);
    CHECK(FindGame(games, "synthetic") == &games[0]);
    games[1].xexSha256 = { "other" };
    CHECK(FindGame(games, "other") == nullptr);
    const auto list = ReadGame("synthetic", { { "platform", "wii" }, { "wii_ids", "SYN001,SYN002" } });
    games = { list };
    CHECK(games[0].wiiIds.size() == 2);
    CHECK(FindGameByWiiId(games, "SYN001") == &games[0]);
    CHECK(FindGameByWiiId(games, "SYN002") == &games[0]);
    CHECK(ReadGame("synthetic", { { "platform", "" } }).platform == "xbox360");
    for (const std::string id : { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" })
    {
        const auto existing = ReadGame(id, ReadKeyValues(GameFolder(source, id) / "game.txt"));
        CHECK(existing.platform == "xbox360" && existing.wiiIds.empty());
        CHECK(!existing.xexSha256.empty() && !existing.shaders.empty());
    }
}

static void TestDisc(const fs::path& work)
{
    fs::remove_all(work);
    auto game = ReadGame(
        "synthetic", { { "platform", "wii" }, { "wii_elf", "files/source.elf" }, { "wii_rso", "files/Data/module.rso" },
                         { "wii_module", "81800000" }, { "wii_exports", "80010100" }, { "wii_export_count", "1" } });
    auto fixture = rso_fixture::Synthetic();
    // The fixture's first relocation targets BSS, so its linked word proves the aligned address was used.
    rso_fixture::Put(fixture.rso, rso_fixture::Internal + 4, 3 << 8 | 1);
    size_t reads = 0;
    WiiFileReader read = [&](const std::string& path) {
        ++reads;
        CHECK(path == game.wii.elf || path == game.wii.rso);
        return path == game.wii.elf ? fixture.elf : fixture.rso;
    };
    const fs::path disc = work / "disc";
    CHECK(PrepareWiiDisc(game, work, "disc=synthetic\n", read));
    CHECK(reads == 2);
    const uint32_t bss = 0x81800000 + ((uint32_t(fixture.rso.size()) + 31) & ~31u);
    const auto expected = rso_link::Link(fixture.elf, fixture.rso, game.wii.module, bss,
        rso_link::ExportTable{ game.wii.exports, game.wii.exportCount });
    CHECK(expected.error.empty());
    CHECK(Read(disc / "source.elf") == std::string(fixture.elf.begin(), fixture.elf.end()));
    CHECK(Read(disc / "module.rso") == std::string(fixture.rso.begin(), fixture.rso.end()));
    CHECK(Read(disc / "main.elf") == std::string(expected.elf.begin(), expected.elf.end()));
    CHECK(Read(disc / "ppc_module_link.h") == expected.hashHeader);
    const auto stamp = Read(disc / "stamp.txt");
    const auto time = fs::last_write_time(disc / "main.elf");
    CHECK(!PrepareWiiDisc(game, work, "disc=synthetic\n", read));
    CHECK(reads == 2 && Read(disc / "stamp.txt") == stamp && fs::last_write_time(disc / "main.elf") == time);
    for (const char* name : { "source.elf", "module.rso", "main.elf", "ppc_module_link.h", "stamp.txt" })
    {
        fs::remove(disc / name);
        CHECK(PrepareWiiDisc(game, work, "disc=synthetic\n", read));
        CHECK(Read(disc / "stamp.txt") == stamp);
    }
    std::ofstream(disc / "main.elf", std::ios::app) << "partial";
    CHECK(PrepareWiiDisc(game, work, "disc=synthetic\n", read));
    CHECK(PrepareWiiDisc(game, work, "disc=changed\n", read));
    CHECK(!PrepareWiiDisc(game, work, "disc=changed\n", read));
    game.wii.exportCount = 0;
    bool refused = false;
    try
    {
        PrepareWiiDisc(game, work, "disc=changed\n", read);
    }
    catch (const std::runtime_error&)
    {
        refused = true;
    }
    CHECK(refused);
    game.wii.exportCount = 1;
    game.wii.module += 0x1000;
    CHECK(PrepareWiiDisc(game, work, "disc=changed\n", read));
    CHECK(Read(disc / "stamp.txt") != stamp);
    fixture.rso.clear();
    refused = false;
    try
    {
        PrepareWiiDisc(game, work, "disc=bad\n", read);
    }
    catch (const std::runtime_error&)
    {
        refused = true;
    }
    CHECK(refused && !fs::exists(disc / "stamp.txt"));
    fixture = rso_fixture::Synthetic();
    CHECK(PrepareWiiDisc(game, work, "disc=changed\n", read));
}

static void TestLayout(const fs::path& work)
{
    for (const std::string input : { "../private/main.elf", "../input/nested/main.elf" })
    {
        const fs::path root = work / "xenon";
        fs::remove_all(root);
        StageWiiTranslation(work, root, input, "../ppc");
        CHECK(Read(TranslationPath(root, input)) == Read(work / "disc/main.elf"));
        CHECK(Read(root / "ppc/ppc_module_link.h") == Read(work / "disc/ppc_module_link.h"));
        CHECK(!fs::exists(work / "shaders"));
        CHECK(WiiTranslationInventory(root / "ppc").empty());
        std::ofstream(root / "ppc/ppc_config.h") << "synthetic config\n";
        std::ofstream(root / "ppc/ppc_context.h") << "synthetic context\n";
        CHECK(WiiTranslationInventory(root / "ppc").empty());
        std::ofstream(root / "ppc/ppc_recomp.0.cpp") << "synthetic code\n";
        const auto inventory = WiiTranslationInventory(root / "ppc");
        CHECK(!inventory.empty());
        std::ofstream(root / "ppc/stamp.txt") << inventory;
        CHECK(WiiTranslationInventory(root / "ppc") == inventory);
        std::ofstream(root / "ppc/ppc_recomp.0.cpp") << "changed code\n";
        CHECK(WiiTranslationInventory(root / "ppc") != inventory);
        fs::remove(root / "ppc/ppc_recomp.0.cpp");
        CHECK(WiiTranslationInventory(root / "ppc").empty());
    }
    for (const std::string input : { "", "../../escaped.elf", "/escaped.elf", "../.." })
    {
        bool refused = false;
        try
        {
            TranslationPath(work / "xenon", input);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        CHECK(refused);
    }
    bool refused = false;
    try
    {
        StageWiiTranslation(work, work / "xenon", "../input/main.elf", "../other");
    }
    catch (const std::runtime_error&)
    {
        refused = true;
    }
    CHECK(refused);
}

int main(int argc, char** argv)
{
    if (argc != 3)
        return 2;
    try
    {
        const fs::path scratch = fs::absolute(argv[2]);
        TestMetadata(fs::absolute(argv[1]));
        TestDisc(scratch);
        TestLayout(scratch);
        fs::remove_all(scratch);
    }
    catch (const std::exception& error)
    {
        fprintf(stderr, "FAIL: %s\n", error.what());
        ++g_failures;
    }
    printf("Wii builder: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
