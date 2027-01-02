#include "ctr_package.h"
#include "ctr_fixture.h"
#include "game_folder.h"
#include "sha256.h"
#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace arkeyan_builder;
static int failures;
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x);                                                            \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static std::string Read(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(in), {} };
}
int main(int argc, char** argv)
{
    if (argc == 4 && std::string(argv[1]) == "--disc")
    {
        std::vector<Game> games;
        for (const char* id : { "ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds" })
            games.push_back(ReadGame(id, ReadKeyValues(GameFolder(fs::path(argv[3]), id) / "game.txt")));
        printf("%s\n", IdentifyCtr(games, argv[2]).game->id.c_str());
        return 0;
    }
    if (argc != 3)
        return 2;
    const fs::path root = argv[2];
    fs::remove_all(root);
    fs::create_directories(root);
    auto dump = [&](const char* name, const std::string& image) {
        std::ofstream(root / name, std::ios::binary) << image;
        return root / name;
    };
    auto refusal = [](const std::vector<Game>& games, const fs::path& input) {
        try
        {
            IdentifyCtr(games, input);
        }
        catch (const std::runtime_error& error)
        {
            return std::string(error.what());
        }
        return std::string();
    };
    const auto input = dump("input.3ds", MakeCtrDump());
    Game game = ReadGame("synthetic", { { "platform", "3ds" }, { "ctr_products", "CTR-P-OTHER,CTR-P-TEST" },
                                          { "code_sha256", "other," + Sha256Text(MakeCtrCode()) } });
    CHECK(game.ctrProducts.size() == 2 && game.codeSha256.size() == 2);
    CHECK(IsCtrPackage("GAME.CCI") && IsCtrPackage("a.cxi") && IsCtrPackage("a.cia") && !IsCtrPackage("a.iso"));
    std::vector<Game> games{ ReadGame("other", { { "platform", "android" } }), game };
    CtrMatch match = IdentifyCtr(games, input);
    CHECK(match.game == &games[1] && match.tried && match.product == "CTR-P-TEST" &&
          match.codeSha256 == Sha256Text(MakeCtrCode()));
    // Another program of the game, whatever its region: accepted, never tried.
    games[1].codeSha256 = { "wrong" };
    match = IdentifyCtr(games, input);
    CHECK(match.game == &games[1] && !match.tried);
    match = IdentifyCtr(games, dump("america.3ds", MakeCtrDump("CTR-P-TESE")));
    CHECK(match.game == &games[1] && !match.tried && CtrRegion(match.product) == "North America");
    CHECK(CtrRegion("CTR-P-ASPP") == "Europe" && CtrRegion("CTR-P-ASPX").empty() && CtrRegion("").empty());
    CHECK(refusal(games, dump("game.3ds", MakeCtrDump("CTR-P-TOST"))).find("product code CTR-P-TOST") !=
          std::string::npos);
    CHECK(refusal(games, dump("none.3ds", MakeCtrDump(""))).find("not supported") != std::string::npos);
    CHECK(
        refusal(games, dump("locked.3ds", MakeCtrDump("CTR-P-TEST", true))).starts_with("this 3DS file is encrypted"));
    CHECK(refusal(games, dump("text.3ds", "text")).starts_with("cannot read the 3DS file"));

    CHECK(PrepareCtrPackage(input, root / "work"));
    CHECK(Read(root / "work/disc/code.bin") == MakeCtrCode());
    CHECK(Read(root / "work/disc/exheader.bin").size() == 0x400);
    CHECK(!PrepareCtrPackage(input, root / "work"));
    for (const char* name : { "code.bin", "exheader.bin" })
    {
        std::ofstream(root / "work/disc" / name).put('x');
        CHECK(PrepareCtrPackage(input, root / "work"));
        CHECK(!PrepareCtrPackage(input, root / "work"));
    }
    CHECK(Read(input) == MakeCtrDump());
    for (const char* id : { "ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds" })
    {
        const auto recipe = ReadGame(id, ReadKeyValues(GameFolder(fs::path(argv[1]), id) / "game.txt"));
        CHECK(recipe.platform == "3ds" && recipe.ctrProducts.size() == 1 && recipe.codeSha256.size() == 1);
    }
    fs::remove_all(root);
    return failures ? 1 : 0;
}
