// The player's Android package, on archives built here (no game data): recognized, checked, unpacked, and refused when
// it is another version, damaged or not complete.
#include "android_package.h"
#include "game_folder.h"
#include "sha256.h"
#include "zip_fixture.h"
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
static void Write(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

// PrepareAndroidPackage's error, "" for none.
static std::string Prepare(const Game& game, const fs::path& input, const fs::path& out, bool* changed = nullptr)
{
    try
    {
        const bool result = PrepareAndroidPackage(game, input, out / "work", out / "files", "stamp=1\n", {});
        if (changed != nullptr)
            *changed = result;
        return {};
    }
    catch (const std::runtime_error& error)
    {
        return error.what();
    }
}

int main(int argc, char** argv)
{
    if (argc != 3)
        return 2;
    const fs::path source = argv[1], root = argv[2];
    fs::remove_all(root);
    fs::create_directories(root);

    for (const auto& [id, name] : { std::pair<std::string, std::string>{ "battlegrounds", "Skylanders Battlegrounds" },
             { "lostislands", "Skylanders Lost Islands" }, { "cloudpatrol", "Skylanders Cloud Patrol" } })
    {
        const auto real = ReadGame(id, ReadKeyValues(GameFolder(source, id) / "game.txt"));
        CHECK(real.platform == "android" && real.name == name && real.runtime == name);
        CHECK(real.android.apkSha256.size() == 1 && real.android.apkSha256[0].size() == 64);
        CHECK(real.android.obbSha256.size() == 64 && real.android.obb.ends_with(".obb"));
        CHECK(real.android.library.ends_with(".so") && real.android.icon.ends_with(".png"));
    }

    const std::string obb(100000, 'o');
    const std::string apk = MakeZip({ { "AndroidManifest.xml", "manifest" }, { "lib/armeabi/libgame.so", "code", true },
        { "lib/x86/libgame.so", "other code" }, { "res/icon.png", "picture" },
        { "assets/Data/a.xml", "asset", true } });
    const auto game = ReadGame(
        "synthetic", { { "platform", "android" }, { "name", "Synthetic" }, { "apk_sha256", "0123," + Sha256Text(apk) },
                         { "obb", "main.1.synthetic.obb" }, { "obb_sha256", Sha256Text(obb) },
                         { "apk_library", "lib/armeabi/libgame.so" }, { "apk_icon", "res/icon.png" } });
    const std::string bundle = MakeZip({ { "synthetic.apk", apk }, { "config.apk", "a split" },
        { "Android/obb/synthetic/main.1.synthetic.obb", obb }, { "manifest.json", "{}" } });

    CHECK(IsAndroidPackage("a/Game.XAPK") && IsAndroidPackage("game.apk"));
    CHECK(!IsAndroidPackage("game.iso") && !IsAndroidPackage("game.obb") && !IsAndroidPackage("apk"));

    Write(root / "game.xapk", bundle);
    Write(root / "pair/game.apk", apk);
    Write(root / "pair/main.1.synthetic.obb", obb);
    auto xbox = game;
    xbox.platform = "xbox360";
    const std::vector<Game> games{ xbox, game };
    const auto hashes = ApkHashes(root / "game.xapk", root / "scratch");
    CHECK(hashes.size() == 2 && !fs::exists(root / "scratch"));
    CHECK(FindGameByApk(games, hashes) == &games[1]);
    CHECK(FindGameByApk(games, ApkHashes(root / "pair/game.apk", root / "scratch")) == &games[1]);
    CHECK(FindGameByApk(games, { "other" }) == nullptr && FindGameByApk(games, {}) == nullptr);

    for (const char* input : { "game.xapk", "pair/game.apk" })
    {
        const fs::path out = root / "out" / fs::path(input).filename();
        bool changed = false;
        CHECK(Prepare(game, root / input, out, &changed).empty() && changed);
        CHECK(Read(out / "work/disc/game.so") == "code" && Read(out / "work/disc/icon.png") == "picture");
        CHECK(Read(out / "files/main.1.synthetic.obb") == obb && Read(out / "files/assets/Data/a.xml") == "asset");
        CHECK(!fs::exists(out / "work/disc/package") && !fs::exists(out / "work/disc/apk"));
        CHECK(Prepare(game, root / input, out, &changed).empty() && !changed);
        // A lost or cut file is put back.
        fs::resize_file(out / "files/main.1.synthetic.obb", 10);
        CHECK(Prepare(game, root / input, out, &changed).empty() && changed);
        CHECK(Read(out / "files/main.1.synthetic.obb") == obb);
        fs::remove(out / "files/assets/Data/a.xml");
        CHECK(Prepare(game, root / input, out, &changed).empty() && changed);
        CHECK(fs::exists(out / "files/assets/Data/a.xml"));
    }
    CHECK(Read(root / "pair/main.1.synthetic.obb") == obb); // the player's own file stays

    auto refused = [&](const std::string& name, const std::string& bytes, const std::string& word) {
        const fs::path out = root / "refused" / name;
        Write(out / name, bytes);
        const std::string error = Prepare(game, out / name, out);
        CHECK(error.find(word) != std::string::npos);
        CHECK(!fs::exists(out / "work/disc/stamp.txt"));
    };
    refused("modified.apk", apk + "x", "not the original");
    refused("alone.apk", apk, "beside the .apk");
    refused("noobb.xapk", MakeZip({ { "synthetic.apk", apk } }), "has no main.1");
    refused("damaged.xapk", MakeZip({ { "synthetic.apk", apk }, { "main.1.synthetic.obb", obb + "x" } }), "damaged");
    refused("cut.xapk", bundle.substr(0, bundle.size() / 2), "cannot read");
    refused("empty.xapk", MakeZip({ { "readme.txt", "no game" } }), "not the original");
    refused("outside.xapk", MakeZip({ { "../synthetic.apk", apk } }), "cannot read");
    // A game in several libraries: each beside the first, under its own name, and stamped.
    {
        const std::string unity =
            MakeZip({ { "lib/armeabi/libmain.so", "loader" }, { "lib/armeabi/libmono.so", "mono" },
                { "lib/armeabi/libengine.so", "engine", true }, { "assets/Managed/Game.dll", "csharp" } });
        auto several = game;
        several.android.apkSha256 = { Sha256Text(unity) };
        several.android.library = "lib/armeabi/libmain.so";
        several.android.libraries = { "lib/armeabi/libmono.so", "lib/armeabi/libengine.so" };
        several.android.monoAssemblies = "assets/Managed";
        const fs::path out = root / "several";
        Write(out / "pair/game.apk", unity);
        Write(out / "pair/main.1.synthetic.obb", obb);
        bool changed = false;
        CHECK(Prepare(several, out / "pair/game.apk", out, &changed).empty() && changed);
        CHECK(Read(out / "work/disc/game.so") == "loader" && Read(out / "work/disc/libmono.so") == "mono" &&
              Read(out / "work/disc/libengine.so") == "engine");
        CHECK(Read(out / "files/assets/Managed/Game.dll") == "csharp");
        CHECK(Read(out / "files/game.apk") == unity); // a Unity game reads its data in the package
        CHECK(!fs::exists(root / "out/game.apk/files/game.apk")); // another game does not
        CHECK(Prepare(several, out / "pair/game.apk", out, &changed).empty() && !changed);
        fs::remove(out / "files/game.apk");
        CHECK(Prepare(several, out / "pair/game.apk", out, &changed).empty() && changed);
        CHECK(Read(out / "files/game.apk") == unity);
        fs::remove(out / "work/disc/libengine.so");
        CHECK(Prepare(several, out / "pair/game.apk", out, &changed).empty() && changed);
        CHECK(Read(out / "work/disc/libengine.so") == "engine");
        several.android.libraries.push_back("lib/armeabi/libmissing.so");
        CHECK(Prepare(several, out / "pair/game.apk", out).find("libmissing.so") != std::string::npos);
    }
    auto incomplete = game;
    incomplete.android.library.clear();
    CHECK(Prepare(incomplete, root / "game.xapk", root / "incomplete").find("recipe") != std::string::npos);

    fs::remove_all(root);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures != 0;
}
