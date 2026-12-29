#include "ctr_package.h"
#include "ctr_fixture.h"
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
            games.push_back(ReadGame(id, ReadKeyValues(fs::path(argv[3]) / "games" / id / "game.txt")));
        printf("%s\n", IdentifyCtr(games, argv[2])->id.c_str());
        return 0;
    }
    if (argc != 3)
        return 2;
    const fs::path root = argv[2];
    fs::remove_all(root);
    fs::create_directories(root);
    const std::string image = MakeCtrDump();
    const auto input = root / "input.3ds";
    std::ofstream out(input, std::ios::binary);
    out.write(reinterpret_cast<const char*>(image.data()), std::streamsize(image.size()));
    out.close();
    Game game = ReadGame("synthetic", { { "platform", "3ds" }, { "ctr_products", "CTR-P-OTHER,CTR-P-TEST" },
                                          { "code_sha256", "other," + Sha256Text(MakeCtrCode()) } });
    CHECK(game.ctrProducts.size() == 2 && game.codeSha256.size() == 2);
    CHECK(IsCtrPackage("GAME.CCI") && IsCtrPackage("a.cxi") && IsCtrPackage("a.cia") && !IsCtrPackage("a.iso"));
    std::vector<Game> games{ ReadGame("other", { { "platform", "android" } }), game };
    CHECK(IdentifyCtr(games, input) == &games[1]);
    for (bool product : { true, false })
    {
        Game wrong = game;
        (product ? wrong.ctrProducts : wrong.codeSha256) = { "wrong" };
        bool refused = false;
        try
        {
            IdentifyCtr({ wrong }, input);
        }
        catch (const std::runtime_error&)
        {
            refused = true;
        }
        CHECK(refused);
    }
    CHECK(PrepareCtrPackage(game, input, root / "work", root / "files", "stamp\n"));
    CHECK(Read(root / "work/disc/code.bin") == MakeCtrCode());
    CHECK(Read(root / "work/disc/exheader.bin").size() == 0x400);
    CHECK(Sha256File(input) == Sha256File(root / "files/game.3ds"));
    CHECK(!PrepareCtrPackage(game, input, root / "work", root / "files", "stamp\n"));
    std::ofstream(root / "work/disc/code.bin").put('x');
    CHECK(PrepareCtrPackage(game, input, root / "work", root / "files", "stamp\n"));
    std::ofstream(root / "files/game.3ds").put('x');
    CHECK(PrepareCtrPackage(game, input, root / "work", root / "files", "stamp\n"));
    for (const char* id : { "ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds" })
    {
        const auto recipe = ReadGame(id, ReadKeyValues(fs::path(argv[1]) / "games" / id / "game.txt"));
        CHECK(recipe.platform == "3ds" && recipe.ctrProducts.size() == 1 && recipe.codeSha256.size() == 1);
    }
    fs::remove_all(root);
    return failures ? 1 : 0;
}
