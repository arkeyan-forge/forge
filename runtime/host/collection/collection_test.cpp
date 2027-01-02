// Unit test of the collection library: JSON, the catalogue (SSA's toys exactly as the old built-in table), the
// collection folder (create, stats, metadata, rename, locks, backups, migration) and the icons. It works in a scratch
// folder of its own, with dumps it makes itself; never the player's folders.
//   ArkeyanCollectionTest [--icons <folder>]   (--icons also writes a contact sheet of the generated icons)
// Exit code 0 = pass.
#include "host/collection/catalogue.h"
#include "host/collection/catalogue_ids.h"
#include "host/collection/collection.h"
#include "host/collection/icons.h"
#include "host/collection/json.h"
#include "host/collection/search.h"
#include "host/collection/seat_slots.h"
#include "host/collection/upgrades.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include "host/collection/write_faults.h"
#include "host/figures/figure_catalog.h"
#include <SDL3/SDL.h>
#include <iterator>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <cstring>
#include <set>
#include <string>
#include "host/env.h"
#ifdef _WIN32
#include <thread>
#else
#include <unistd.h>
#endif

namespace
{
    int g_checks;
    int g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    std::string g_scratch; // the test's own folder

    // What Giants makes of a figure's variant id [V] (its script "Save - Get Tag Subtype Properties" and the toy
    // definitions of character/Init_Setup.bld, dumped by tools/toy_tables.py; docs/runtime/host/figures.md): bit 11
    // repose (Series 2) for the toys it knows a repose of, bit 10 an alternate deco when the toy has one with the low
    // byte's deco id, bit 9 LightCore for its LightCore toys. The high nibble is not read.
    struct GiantsSubtype
    {
        bool series2 = false, alternate = false, lightcore = false;
    };
    const std::set<uint16_t> GiantsSeries2 = { 0, 1, 3, 4, 5, 7, 9, 10, 11, 12, 14, 15, 16, 18, 19, 20, 21, 23, 25, 26,
        27, 29, 30, 32 };
    const std::set<uint16_t> GiantsLightCore = { 7, 9, 20, 29, 100, 106, 108, 113 };
    const std::set<std::pair<uint16_t, uint8_t>> GiantsDecos = { { 0, 2 }, { 10, 3 }, { 15, 3 }, { 18, 2 }, { 26, 3 },
        { 100, 3 }, { 102, 2 }, { 103, 2 }, { 105, 2 }, { 106, 3 }, { 108, 2 }, { 109, 2 }, { 110, 3 }, { 112, 2 },
        { 208, 2 } };

    GiantsSubtype GiantsReads(uint16_t type, uint16_t variant)
    {
        GiantsSubtype out;
        out.series2 = (variant & 0x800) && GiantsSeries2.contains(type);
        out.alternate = (variant & 0x400) && GiantsDecos.contains({ type, uint8_t(variant & 0xFF) });
        out.lightcore = (variant & 0x200) && GiantsLightCore.contains(type);
        return out;
    }

    // A listed variant Giants knows: its kind is what the game reads from its id. Series 2 and LightCore show as such;
    // an alternate deco (Polar, Granite, Golden Dragonfire...) never lights up as a LightCore, except Legendary Chill,
    // whose only picture on the disc is the LightCore one ("icevalkyrielegendarylightcore").
    bool GiantsKnows(const collection::Toy& toy, const collection::Variant& variant)
    {
        using collection::VariantKind;
        GiantsSubtype reads = GiantsReads(toy.type, variant.id);
        if (variant.sameTag)
            return false;
        if (variant.kind == VariantKind::Series)
            return reads.series2 && !reads.alternate && variant.id >> 12 == 1;
        if (variant.kind == VariantKind::LightCore)
            return reads.lightcore && !reads.alternate;
        return reads.alternate && (!reads.lightcore || (toy.type == 106 && variant.kind == VariantKind::Legendary));
    }

    // A live process that is not the test: launchd or init; on Windows the System process.
#ifdef _WIN32
    const std::string LivePid = "4";
#else
    const std::string LivePid = "1";
#endif

    void SetVariable(const char* name, const std::string& value)
    {
#ifdef _WIN32
        _putenv_s(name, value.c_str());
#else
        setenv(name, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    void UnsetVariable(const char* name)
    {
#ifdef _WIN32
        _putenv_s(name, "");
#else
        unsetenv(name); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    void RemoveTree(const std::string& path)
    {
        SDL_EnumerateDirectory(
            path.c_str(),
            [](void* parent, const char*, const char* name) {
                std::string child = std::string(static_cast<const char*>(parent)) + "/" + name;
                SDL_PathInfo info;
                if (SDL_GetPathInfo(child.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY)
                    RemoveTree(child);
                else
                    SDL_RemovePath(child.c_str());
                return SDL_ENUM_CONTINUE;
            },
            const_cast<char*>(path.c_str()));
        SDL_RemovePath(path.c_str());
    }

    std::string ReadText(const std::string& path)
    {
        size_t size = 0;
        char* data = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
        std::string text = data != nullptr ? std::string(data, size) : std::string();
        SDL_free(data);
        return text;
    }

    void TestJson()
    {
        using collection::Json;
        Json json;
        std::string error;
        CHECK(Json::Parse(R"({"a": [1, 2.5, "xé\n"], "b": {"c": true, "d": null}, "id": "0x1801"})", json, error));
        CHECK(json["a"].Items().size() == 3 && json["a"].Items()[1].AsNumber() == 2.5);
        CHECK(json["a"].Items()[2].AsString() == "x\xC3\xA9\n");
        CHECK(json["b"]["c"].AsBool() && json["b"]["d"].IsNull() && json["missing"]["deeper"].IsNull());
        CHECK(json["id"].AsInt() == 0x1801 && Json("6145").AsInt() == 6145 && Json("abc").AsInt(-1) == -1);
        Json again;
        CHECK(Json::Parse(json.Dump(), again, error) && again.Dump() == json.Dump());
        CHECK(!Json::Parse("{\"a\": 1,}", json, error) && error.find("line 1") == 0);
        CHECK(!Json::Parse("[1, 2]\n x", json, error) && error.find("line 2") == 0);
        CHECK(!Json::Parse("\"open", json, error));
        // Saved again, these would write "inf" or "nan", which no JSON reader takes back.
        CHECK(!Json::Parse("[1e400]", json, error) && !Json::Parse("[-inf]", json, error));
        CHECK(!Json::Parse("[-nan]", json, error));
        Json object = Json::Object();
        object.Set("k", 1);
        object.Set("k", "two");
        object.Set("z", Json::Array());
        CHECK(object.Members().size() == 2 && object["k"].AsString() == "two");
        object.Erase("k");
        CHECK(!object.Has("k") && object.Has("z"));
    }

    // Spyro's Adventure's toys before the catalogue became data (figure_catalog.cpp of 2026-10-23): type, name, the
    // title's internal name, element, kind. The data-driven table must give exactly this, in this order.
    struct OldToy
    {
        uint16_t type;
        const char* name;
        const char* portrait;
        figures::Element element;
        figures::ToyKind kind;
    };

    void TestSsaCatalog()
    {
        using enum figures::Element;
        using enum figures::ToyKind;
        static const OldToy Old[] = {
            { 0, "Whirlwind", "AirDragon", Air, Character },
            { 1, "Sonic Boom", "Griffin", Air, Character },
            { 2, "Warnado", "SkyTurtle", Air, Character },
            { 3, "Lightning Rod", "StormGiant", Air, Character },
            { 4, "Bash", "RockDragon", Earth, Character },
            { 5, "Terrafin", "LandShark", Earth, Character },
            { 6, "Dino-Rang", "DinoRang", Earth, Character },
            { 7, "Prism Break", "GemGolem", Earth, Character },
            { 8, "Sunburn", "PhoenixDragon", Fire, Character },
            { 9, "Eruptor", "Eruptor", Fire, Character },
            { 10, "Ignitor", "FlameKnight", Fire, Character },
            { 11, "Flameslinger", "FireElf", Fire, Character },
            { 12, "Zap", "WaterDragon", Water, Character },
            { 13, "Wham-Shell", "CrustBuckler", Water, Character },
            { 14, "Gill Grunt", "GillGrunt", Water, Character },
            { 15, "Slam Bam", "Yeti", Water, Character },
            { 16, "Spyro", "SpyroJr", Magic, Character },
            { 17, "Voodood", "SkullOrc", Magic, Character },
            { 18, "Double Trouble", "TikiWizard", Magic, Character },
            { 19, "Trigger Happy", "GoldenCheat", Tech, Character },
            { 20, "Drobot", "MetalDragon", Tech, Character },
            { 21, "Drill Sergeant", "DrillBot", Tech, Character },
            { 22, "Boomer", "BombTroll", Tech, Character },
            { 23, "Wrecking Ball", "ForceFieldGrub", Magic, Character },
            { 24, "Camo", "PlantDragon", Life, Character },
            { 25, "Zook", "Bambazooker", Life, Character },
            { 26, "Stealth Elf", "StealthElf", Life, Character },
            { 27, "Stump Smash", "StumpSmashEnt", Life, Character },
            { 28, "Dark Spyro", "DarkSpyro", Magic, Character },
            { 29, "Hex", "ShadowMaid", Undead, Character },
            { 30, "Chop Chop", "PandoranGuard", Undead, Character },
            { 31, "Ghost Roaster", "GhostEater", Undead, Character },
            { 32, "Cynder", "Cynder", Undead, Character },
            { 404, "Legendary Bash", "LegendaryRockDragon", Earth, Legendary },
            { 416, "Legendary Spyro", "LegendarySpyro", Magic, Legendary },
            { 419, "Legendary Trigger Happy", "LegendaryGoldenCheat", Tech, Legendary },
            { 430, "Legendary Chop Chop", "LegendaryPandoranGuard", Undead, Legendary },
            { 505, "Terrabite", "LandShark", Earth, Sidekick },
            { 514, "Gill Runt", "GillGrunt", Water, Sidekick },
            { 519, "Trigger Snappy", "GoldenCheat", Tech, Sidekick },
            { 526, "Whisper Elf", "StealthElf", Life, Sidekick },
            { 200, "Anvil Rain", nullptr, None, MagicItem },
            { 201, "Hidden Treasure", nullptr, None, MagicItem },
            { 202, "Healing Elixir", nullptr, None, MagicItem },
            { 203, "Ghost Pirate Swords", nullptr, None, MagicItem },
            { 204, "Time Twister", nullptr, None, MagicItem },
            { 205, "Sky-Iron Shield", nullptr, None, MagicItem },
            { 206, "Winged Boots", nullptr, None, MagicItem },
            { 207, "Sparx Dragonfly", nullptr, None, MagicItem },
            { 300, "Dragon's Peak", nullptr, None, Adventure },
            { 301, "Empire of Ice", nullptr, None, Adventure },
            { 302, "Pirate Seas", nullptr, None, Adventure },
            { 303, "Darklight Crypt", nullptr, None, Adventure },
            { 304, "Volcanic Vault", nullptr, None, Adventure },
        };
        auto catalog = figures::Catalog();
        CHECK(catalog.size() == std::size(Old));
        for (size_t i = 0; i < std::min(catalog.size(), std::size(Old)); i++)
        {
            const figures::ToyInfo& toy = catalog[i];
            bool same = toy.toyType == Old[i].type && strcmp(toy.name, Old[i].name) == 0 &&
                        toy.element == Old[i].element && toy.kind == Old[i].kind &&
                        (toy.portrait == nullptr) == (Old[i].portrait == nullptr) &&
                        (toy.portrait == nullptr || strcmp(toy.portrait, Old[i].portrait) == 0);
            CHECK(same);
            if (!same)
                fprintf(stderr, "  entry %zu: %u %s\n", i, toy.toyType, toy.name);
        }
        CHECK(figures::FindToy(33) == nullptr && figures::FindToy(100) == nullptr);
        // The disc pictures found for four of the items.
        CHECK(figures::PortraitImageName(*figures::FindToy(202)) == "potion");
        CHECK(figures::PortraitImageName(*figures::FindToy(200)).empty());
        CHECK(figures::PortraitImageName(*figures::FindToy(514)) == "toy_gillgrunt_hud");
    }

    void TestCatalogue()
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        // Require exact entries: Describe's fallback can name an id that is absent from the catalogue.
        // The checklist preserves the existing baseline; comparing the private tables is a separate audit.
        for (uint16_t type : test::RequiredToyIds)
        {
            if (catalogue.Find(type) == nullptr)
                fprintf(stderr, "missing catalogue toy: %u\n", unsigned(type));
            CHECK(catalogue.Find(type) != nullptr);
        }
        for (const test::RequiredVariant& required : test::RequiredVariantIds)
        {
            const Toy* toy = catalogue.Find(required.type);
            bool found = toy != nullptr &&
                         std::any_of(toy->variants.begin(), toy->variants.end(),
                             [&](const Variant& variant) { return !variant.sameTag && variant.id == required.id; });
            if (!found)
                fprintf(
                    stderr, "missing catalogue variant: %u:0x%04X\n", unsigned(required.type), unsigned(required.id));
            CHECK(found);
        }
        std::set<uint16_t> types;
        int perGame[6] = {};
        const char* games[] = { "ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators" };
        for (const Toy& toy : catalogue.Toys())
        {
            CHECK(types.insert(toy.type).second);
            CHECK(catalogue.FindGame(toy.game) != nullptr);
            for (int i = 0; i < 6; i++)
                perGame[i] += toy.game == games[i];
            std::set<uint16_t> ids;
            for (const Variant& variant : toy.variants)
                CHECK(variant.sameTag || ids.insert(variant.id).second);
        }
        printf("catalogue: %zu toys (", catalogue.Toys().size());
        for (int i = 0; i < 6; i++)
            printf("%s%s %d", i ? ", " : "", games[i], perGame[i]);
        printf(")\n");
        for (int count : perGame)
            CHECK(count > 0);
        CHECK(catalogue.Games().size() == 20);

        // The 3DS games take their console game's figures on the one place of their portal.
        for (const char* id : { "ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds" })
            CHECK(catalogue.FindGame(id) != nullptr && catalogue.FindGame(id)->seats.size() == 1);
        CHECK(catalogue.Accepts("giants_3ds", 0) && catalogue.Accepts("giants_3ds", 100) &&
              !catalogue.Accepts("giants_3ds", 2015));
        CHECK(catalogue.Accepted("ssa_3ds").size() == catalogue.Accepted("ssa").size());

        // The Wii U edition of SuperChargers: the same toys and pictures, and Nintendo's own four, which only it takes.
        const Game* wiiu = catalogue.FindGame("superchargers_wiiu");
        const Game* xbox = catalogue.FindGame("superchargers");
        CHECK(wiiu != nullptr && xbox != nullptr && wiiu->portraits == xbox->portraits && wiiu->year == xbox->year &&
              wiiu->seats.size() == xbox->seats.size() && wiiu->name != xbox->name);
        for (uint16_t type : { 3233, 3240, 3423, 3424 })
            CHECK(catalogue.Accepts("superchargers_wiiu", type) && !catalogue.Accepts("superchargers", type));
        CHECK(catalogue.Accepts("superchargers_wiiu", 3412) && !catalogue.Accepts("superchargers_wiiu", 601));
        // Spyro's Adventure's: the same toys.
        CHECK(catalogue.Accepted("ssa_wiiu") == catalogue.Accepted("ssa") && !catalogue.Accepts("ssa_wiiu", 100));
        CHECK(catalogue.Accepted("trapteam_wiiu") == catalogue.Accepted("trapteam"));
        // Swap Force's: the same toys, no Trap Team one.
        CHECK(catalogue.Accepted("swapforce_wiiu") == catalogue.Accepted("swapforce") &&
              catalogue.Accepts("swapforce_wiiu", 2015) && !catalogue.Accepts("swapforce_wiiu", 462));
        // Imaginators on Wii U knows Nintendo's two characters and their vehicles; the Xbox 360's refuses them.
        for (uint16_t type : { 3233, 3240, 3423, 3424 })
            CHECK(catalogue.Accepts("imaginators_wiiu", type) && !catalogue.Accepts("imaginators", type));
        CHECK(catalogue.Accepts("imaginators_wiiu", 601) && catalogue.Accepts("imaginators_wiiu", 680));

        // Battlegrounds knows the characters up to Swap Force's and one magic item, for one player's two Skylanders.
        for (uint16_t type : { 0, 28, 430, 115, 1015, 2015, 3015, 201 })
            CHECK(catalogue.Accepts("battlegrounds", type));
        for (uint16_t type : { 200, 300, 505, 540, 3200, 450 })
            CHECK(!catalogue.Accepts("battlegrounds", type));
        CHECK(catalogue.Accepted("battlegrounds").size() == 102);
        if (const Game* battlegrounds = catalogue.FindGame("battlegrounds"))
        {
            CHECK(battlegrounds->seats.size() == 3 && SeatSlot(*battlegrounds, 1) == 2 &&
                  SeatSlot(*battlegrounds, 2) == 4);
            CHECK(SeatName(battlegrounds->seats[1], false) == "2nd Skylander" &&
                  SeatTag(battlegrounds->seats[1], true) == "2e");
        }

        // Lost Islands goes on to Trap Team's and the sidekicks, takes no item, and shows one figure at a time.
        for (uint16_t type : { 0, 28, 430, 115, 1015, 2015, 3015, 450, 485, 510, 543 })
            CHECK(catalogue.Accepts("lostislands", type));
        for (uint16_t type : { 200, 201, 300, 3200, 3400 })
            CHECK(!catalogue.Accepts("lostislands", type));
        CHECK(catalogue.Accepted("lostislands").size() == 153);

        // Cloud Patrol knows the first two games' Skylanders, four Legendaries and the first magic items.
        for (uint16_t type : { 0, 32, 100, 115, 200, 207, 404, 430 })
            CHECK(catalogue.Accepts("cloudpatrol", type));
        for (uint16_t type : { 33, 208, 450, 1000, 3000 })
            CHECK(!catalogue.Accepts("cloudpatrol", type));
        CHECK(catalogue.Accepted("cloudpatrol").size() == 61);

        // Backward compatibility: later games take the older toys, SSA only its own set.
        CHECK(catalogue.Accepts("ssa", 14) && !catalogue.Accepts("ssa", 100) && catalogue.Accepts("ssa", 514));
        CHECK(
            catalogue.Accepts("giants", 14) && catalogue.Accepts("giants", 100) && !catalogue.Accepts("giants", 3000));
        CHECK(catalogue.Accepts("imaginators", 14) && catalogue.Accepts("imaginators", 601) &&
              !catalogue.Accepts("nope", 14));
        CHECK(catalogue.Accepted("ssa").size() == figures::Catalog().size());
        CHECK(catalogue.Accepted("giants").size() == figures::Catalog("giants").size());

        // Giants: SSA's toys and its own (figures, items, sidekicks, adventure packs), level cap 15, one seat for an
        // item or an adventure pack (together they are "too many toys" in the title [V]).
        for (uint16_t type : { 0, 32, 100, 101, 115, 200, 208, 209, 300, 303, 404, 430, 505, 526 })
            CHECK(catalogue.Accepts("giants", type));
        CHECK(!catalogue.Accepts("giants", 600) && !catalogue.Accepts("giants", 1000));
        CHECK(catalogue.Find(101)->category == Category::Giant && catalogue.Find(208)->category == Category::MagicItem);
        CHECK(catalogue.Describe(catalogue.Find(100), 0x1206).kind == VariantKind::LightCore);
        // From SuperChargers' and Imaginators' own toy tables (tools/catalogue_tables.py): Trap Team's Dark Wildfire, a
        // racing villain and its vehicle, which only the two games that define them take.
        CHECK(catalogue.Describe(catalogue.Find(458), 0x3402).kind == VariantKind::Dark);
        for (uint16_t type : { 458, 462, 476 })
        {
            const Toy* toy = catalogue.Find(type);
            CHECK(toy != nullptr && toy->game == "trapteam");
            const VariantInfo dark = catalogue.Describe(toy, 0x3402);
            CHECK(toy != nullptr && dark.known && dark.kind == VariantKind::Dark && dark.name == "Dark " + toy->name);
        }
        // Sensei elements follow Imaginators, independently of their earlier villain appearances.
        const Toy* pitBoss = catalogue.Find(605);
        const Toy* hoodSickle = catalogue.Find(611);
        const Toy* graveClobber = catalogue.Find(623);
        CHECK(pitBoss != nullptr && pitBoss->element == Element::Undead);
        CHECK(hoodSickle != nullptr && hoodSickle->element == Element::Dark);
        CHECK(graveClobber != nullptr && graveClobber->element == Element::Water);
        // Trap Team's Nitro Magna Charge image has a misnumbered filename; key it by the figure's actual id.
        const Game* trapteam = catalogue.FindGame("trapteam");
        CHECK(trapteam != nullptr && trapteam->portraits.contains((uint32_t(2010) << 16) | 0x2402));
        CHECK(trapteam != nullptr && !trapteam->portraits.contains((uint32_t(2010) << 16) | 0x23A8));
        CHECK(catalogue.Find(3440) != nullptr && catalogue.Find(3440)->category == Category::Villain &&
              catalogue.Find(3470) != nullptr && catalogue.Find(3470)->category == Category::Vehicle);
        CHECK(catalogue.Accepts("superchargers", 3470) && catalogue.Accepts("imaginators", 3440) &&
              !catalogue.Accepts("trapteam", 3470));
        auto seatIds = [&](const char* id) {
            std::string ids;
            for (const Seat& seat : catalogue.FindGame(id)->seats)
                ids += seat.id + ",";
            return ids;
        };
        CHECK(seatIds("giants") == "p1,p2,item," && seatIds("ssa") == "p1,p2,item,adventure,");
        const Seat& giantsItem = catalogue.FindGame("giants")->seats[2];
        CHECK(std::find(giantsItem.accepts.begin(), giantsItem.accepts.end(), Category::Adventure) !=
              giantsItem.accepts.end());
        // In the first three games a mini is a sidekick: it goes on the item seat, never a player's.
        for (const char* id : { "ssa", "giants", "swapforce" })
        {
            const std::vector<Seat>& seats = catalogue.FindGame(id)->seats;
            Toy mini;
            mini.category = Category::Mini;
            CHECK(!seats[0].Takes(mini) && !seats[1].Takes(mini) && seats[2].Takes(mini));
        }

        // What each game reads of a figure (Catalogue::Read, VersionsFor): backward compatible variants play as the game sees them.
        {
            const Toy* eruptor = catalogue.Find(9);
            auto read = [&](const char* game, const Toy* toy, uint16_t variant) {
                return catalogue.Read(game, toy, variant);
            };
            // Spyro's Adventure reads the toy type only: every variant plays as the plain toy.
            Catalogue::Reading r = read("ssa", eruptor, 0x1801);
            CHECK(r.works && !r.exact && r.seen == nullptr && r.kind == VariantKind::Base);
            CHECK(!read("ssa", catalogue.Find(100), 0).works && !read("giants", catalogue.Find(3000), 0).works);
            CHECK(catalogue.VersionsFor("ssa", *eruptor).empty());
            // Giants: Series 2 and LightCore of Eruptor as themselves; a later repose as Series 2; the rest plain.
            r = read("giants", eruptor, 0x1801);
            CHECK(r.exact && r.kind == VariantKind::Series);
            r = read("giants", eruptor, 0x1206);
            CHECK(r.exact && r.kind == VariantKind::LightCore);
            r = read("giants", eruptor, 0x2805);
            CHECK(!r.exact && r.kind == VariantKind::Series && r.seen != nullptr && r.seen->id == 0x1801);
            r = read(
                "giants", eruptor, 0x2C02); // Volcanic: Giants has no deco for it, its repose bit makes it Series 2
            CHECK(!r.exact && r.kind == VariantKind::Series);
            r = read(
                "giants", eruptor, 0x3810); // Eon's Elite carries the repose bit too: Giants shows the Series 2 pose
            CHECK(!r.exact && r.kind == VariantKind::Series && r.seen != nullptr && r.seen->id == 0x1801);
            r = read("giants", eruptor, 0x1814); // a chase figure: only the repose bit counts
            CHECK(!r.exact && r.kind == VariantKind::Series);
            r = read("giants", catalogue.Find(2), 0x1812); // Warnado has no repose: plain
            CHECK(!r.exact && r.kind == VariantKind::Base && r.seen == nullptr);
            r = read("giants", catalogue.Find(2), 0x2206); // Warnado is not a LightCore toy for Giants
            CHECK(r.works && !r.exact && r.kind == VariantKind::Base);
            std::string giantsVersions;
            for (const Variant* v : catalogue.VersionsFor("giants", *eruptor))
                giantsVersions += v->name + ";";
            CHECK(giantsVersions == "Series 2 Eruptor;LightCore Eruptor;");
            // Swap Force tells the 2013 decorations apart, Trap Team Eon's Elite too.
            CHECK(read("swapforce", eruptor, 0x2C02).exact &&
                  read("swapforce", eruptor, 0x2C02).kind == VariantKind::AltDeco);
            CHECK(!read("swapforce", eruptor, 0x3810).exact && read("trapteam", eruptor, 0x3810).exact);
            // Trap Team's re-release of a sidekick (0x3000) is a version only in the games that tell it apart.
            const Toy* terrabite = catalogue.Find(505);
            CHECK(terrabite != nullptr && catalogue.VersionsFor("giants", *terrabite).empty() &&
                  catalogue.VersionsFor("swapforce", *terrabite).empty());
            CHECK(catalogue.VersionsFor("trapteam", *terrabite).size() == 1);
            // No version list repeats a toy's own name, shows a base entry or lists a variant its game plays as the plain toy.
            for (const Game& game : catalogue.Games())
                for (const Toy& toy : catalogue.Toys())
                    for (const Variant* v : catalogue.VersionsFor(game.id, toy))
                        CHECK(v->kind != VariantKind::Base && v->name != toy.name &&
                              (v->sameTag || catalogue.Read(game.id, &toy, v->id).exact));
            // Figures as the game names them.
            Figure seen;
            seen.toy = eruptor;
            seen.type = 9;
            seen.variant = 0x3810;
            seen.variantInfo = catalogue.Describe(eruptor, seen.variant);
            CHECK(NameIn(seen, "giants") == "Series 2 Eruptor" && NameIn(seen, "trapteam") == "Eon's Elite Eruptor" &&
                  KindIn(seen, "giants") == VariantKind::Series && KindIn(seen, "trapteam") == VariantKind::EonsElite &&
                  seen.DisplayName() == "Eon's Elite Eruptor");
        }

        // Variants: listed, worked out from the bits, unknown toys.
        const Toy* gill = catalogue.Find(14);
        CHECK(gill != nullptr && gill->category == Category::Core && gill->element == Element::Water);
        VariantInfo info = catalogue.Describe(gill, 0);
        CHECK(info.name == "Gill Grunt" && info.kind == VariantKind::Base && info.known);
        info = catalogue.Describe(gill, 0x3810);
        CHECK(info.name == "Eon's Elite Gill Grunt" && info.kind == VariantKind::EonsElite && info.known);
        info = catalogue.Describe(gill, 0x1801);
        CHECK(info.name == "Series 2 Gill Grunt" && info.kind == VariantKind::Series && info.known);
        info = catalogue.Describe(gill, 0x2801); // another year, the same deco and flags: Giants reads it as Series 2
        CHECK(info.name == "Series 2 Gill Grunt" && info.kind == VariantKind::Series && !info.known);
        info = catalogue.Describe(catalogue.Find(4), 0x1206);
        CHECK(info.name == "LightCore Bash" && info.kind == VariantKind::LightCore);
        info = catalogue.Describe(gill, 0x7777);
        CHECK(info.name == "Gill Grunt (variant 7777)" && info.kind == VariantKind::Other);
        CHECK(catalogue.Describe(nullptr, 0).name == "Unknown toy" && !catalogue.Describe(nullptr, 0).known);
        CHECK(
            catalogue.Find(28)->edition == VariantKind::Dark && catalogue.Find(404)->edition == VariantKind::Legendary);
        // Swap Force [V] (its disc's toy data and real figures): bottoms (legs) are 1000-1015, tops (bodies) 2000-2015,
        // its figures carry 0x2000 as sold, and its variants are listed with the ids its data gives.
        CHECK(catalogue.Find(1000)->category == Category::SwapBottom &&
              catalogue.Find(2000)->category == Category::SwapTop);
        CHECK(catalogue.Find(2015)->name == "Wash Buckler (top)" &&
              catalogue.Find(1015)->name == "Wash Buckler (bottom)");
        info = catalogue.Describe(catalogue.Find(2015), 0x2402);
        CHECK(info.name == "Dark Wash Buckler (top)" && info.kind == VariantKind::Dark && info.known);
        info = catalogue.Describe(catalogue.Find(3000), 0x2000);
        CHECK(info.name == "Scratch" && info.kind == VariantKind::Base && info.known);
        CHECK(catalogue.Describe(catalogue.Find(3005), 0x2206).kind == VariantKind::LightCore);
        CHECK(catalogue.Describe(catalogue.Find(3013), 0x2603).name == "Legendary Grim Creeper");
        CHECK(catalogue.Accepts("swapforce", 14) && catalogue.Accepts("swapforce", 2000) &&
              !catalogue.Accepts("swapforce", 450));
        CHECK(catalogue.Find(210)->category == Category::Trap && catalogue.Find(3220)->category == Category::Vehicle);

        // Every variant Giants knows is listed, with an id Giants reads as that variant [V] (the disc's own tables), and
        // none of the listed Giants-era ids reads as something else (Punch Pop Fizz must not light up as a LightCore).
        int giantsKnown = 0;
        for (const Toy& toy : catalogue.Toys())
        {
            if (toy.game != "ssa" && toy.game != "giants")
                continue;
            bool series2 = false, lightcore = false;
            std::set<uint8_t> decos;
            for (const Variant& variant : toy.variants)
                if (GiantsKnows(toy, variant))
                {
                    giantsKnown++;
                    series2 |= variant.kind == VariantKind::Series;
                    lightcore |= variant.kind == VariantKind::LightCore;
                    if (variant.kind != VariantKind::Series && variant.kind != VariantKind::LightCore)
                        decos.insert(uint8_t(variant.id & 0xFF));
                }
            CHECK(series2 == GiantsSeries2.contains(toy.type) && lightcore == GiantsLightCore.contains(toy.type));
            for (const auto& [type, deco] : GiantsDecos)
                if (type == toy.type)
                    CHECK(decos.contains(deco));
        }
        printf("catalogue: %d variants of SSA and Giants toys read by Giants as listed\n", giantsKnown);
        CHECK(
            giantsKnown ==
            49); // 47 the disc defines, and the public Rare LightCore Prism Break and Love Potion Pop Fizz (read as Punch)
        // Giants' pictures name listed variants only; every toy and variant it has a picture of is mapped.
        const Game* giants = catalogue.FindGame("giants");
        for (const auto* pictures : { &giants->portraits, &giants->artworks })
            for (const auto& [key, name] : *pictures)
            {
                const Toy* toy = catalogue.Find(uint16_t(key >> 16));
                uint16_t variant = uint16_t(key & 0xFFFF);
                CHECK(toy != nullptr && (variant == 0 || catalogue.Describe(toy, variant).known));
            }
        CHECK(giants->portraits.size() == 133 && giants->artworks.size() == 109);

        // A toy's "base" entry is its standard figure, not a second version (the Toy Box and the launcher list "Standard" and then
        // the others): a versions list never repeats the toy's own name, a "Standard" is made with the id the toy is sold with,
        // and the 85 toys with a base entry (the 22 Giants ones among them) all have one with an id.
        int withBase = 0;
        for (const Toy& toy : catalogue.Toys())
        {
            std::string own = toy.name;
            for (const char* half : { " (top)", " (bottom)" })
                if (own.size() > strlen(half) && own.compare(own.size() - strlen(half), strlen(half), half) == 0)
                    own.erase(own.size() - strlen(half));
            size_t listed = 0;
            for (const Variant& variant : toy.variants)
            {
                if (variant.kind == VariantKind::Base)
                    continue;
                listed++;
                CHECK(variant.name != toy.name && variant.name != own);
            }
            CHECK(VersionCount(toy) == listed);
            bool hasBase = StandardVariant(toy) != 0;
            withBase += hasBase ? 1 : 0;
            if (hasBase)
                CHECK(toy.variants[0].kind == VariantKind::Base ||
                      catalogue.Describe(&toy, StandardVariant(toy)).kind == VariantKind::Base);
        }
        CHECK(withBase == 85 && StandardVariant(*catalogue.Find(103)) == 0x1000 &&
              StandardVariant(*catalogue.Find(3000)) == 0x2000 && StandardVariant(*catalogue.Find(404)) == 0x0403 &&
              StandardVariant(*catalogue.Find(9)) == 0 && VersionCount(*catalogue.Find(103)) == 2 &&
              VersionCount(*catalogue.Find(404)) == 0 && VersionCount(*catalogue.Find(3000)) == 0 &&
              VersionCount(*catalogue.Find(9)) == 7);
        int giantsBase = 0; // the Giants toys: Jet-Vac 0x1000, the LightCore ones 0x1206
        for (const Toy& toy : catalogue.Toys())
            giantsBase += toy.game == "giants" && StandardVariant(toy) != 0 ? 1 : 0;
        CHECK(giantsBase == 22 && StandardVariant(*catalogue.Find(101)) == 0x1206);

        // A collection's additions: same type replaces, new types add, bad files change nothing.
        Catalogue copy = catalogue;
        std::string error;
        const char* additions = R"json({"format": 1, "toys": [
            {"type": 14, "name": "Gill Grunt (edited)", "element": "water", "category": "core", "game": "ssa"},
            {"type": 9999, "name": "Homemade", "category": "magic_item", "game": "ssa",
             "variants": [{"name": "Crystal Homemade", "kind": "crystal", "same_tag": true}]}]})json";
        CHECK(copy.Load(additions, error));
        CHECK(copy.Find(14)->name == "Gill Grunt (edited)" && copy.Find(9999) != nullptr &&
              copy.Toys().size() == catalogue.Toys().size() + 1);
        CHECK(copy.Find(9999)->variants.size() == 1 && copy.Find(9999)->variants[0].sameTag);
        size_t before = copy.Toys().size();
        CHECK(!copy.Load(R"({"format": 1, "toys": [{"type": 15, "name": "X", "category": "nonsense"}]})", error));
        CHECK(!copy.Load(R"({"format": 2})", error) && !copy.Load("{", error));
        CHECK(copy.Toys().size() == before && copy.Find(15)->name == "Slam Bam");
    }

    // Trap Team [TrapTeam]: a trap, a Trap Master, a mini and an Eon's Elite through the collection; only the trap has no level.
    void TestTrapTeam()
    {
        using namespace collection;
        std::string trap = Create(210, 0x3014), master = Create(450), mini = Create(502), elite = Create(9, 0x3810);
        Figure figure;
        CHECK(Read(trap, figure) && figure.type == 210 && figure.Kind() == VariantKind::Shape && !HasProgress(figure) &&
              LevelText(figure, "trapteam").empty());
        CHECK(Read(master, figure) && HasProgress(figure) && LevelText(figure, "trapteam") == "New");
        CHECK(Read(mini, figure) && HasProgress(figure) && Read(elite, figure) &&
              figure.Kind() == VariantKind::EonsElite && HasProgress(figure));
        figures::FigureStats stats;
        figures::SetTotalExperience(stats, figures::LevelExperience[19]);
        CHECK(WriteStats(master, stats) && Read(master, figure) && figure.level == 20 &&
              LevelText(figure, "trapteam") == "Trap Master · Level 20" &&
              LevelText(figure, "giants") == "Trap Master · Level 15 (20)" &&
              LevelText(figure, "trapteam", true) == "Maître du Piège · Niveau 20");
        // The gold line under it: a Skylander's, a new one's none, a trap's none.
        stats.gold = 1200;
        CHECK(WriteStats(master, stats) && Read(master, figure) && GoldText(figure) == "1,200 gold" &&
              GoldText(figure, true) == "1 200 or");
        CHECK(Thousands(0) == "0" && Thousands(999) == "999" && Thousands(65000) == "65,000" &&
              Thousands(1234567) == "1,234,567" && Thousands(-1234) == "-1,234" && Thousands(1234, true) == "1 234");
        CHECK(Read(mini, figure) && GoldText(figure).empty() && Read(trap, figure) && GoldText(figure).empty());
        // A Giant at level 15 gets its title; a core figure stays plain.
        std::string giant = Create(102);
        CHECK(WriteStats(giant, stats) && Read(giant, figure) && figure.toy->category == Category::Giant &&
              LevelText(figure, "giants") == "Giant · Level 15 (20)" &&
              LevelText(figure, "trapteam", true) == "Géant · Niveau 20");
        // A trap's villain and evolved switch: the choice is stored, another can follow, a busy dump is refused.
        std::string error;
        CHECK(SetTrapVillain(trap, 9, true) && Read(trap, figure) && figure.state == figures::AreaState::Valid &&
              figure.stats.villain == 9 && figure.stats.villainEvolved);
        CHECK(SetTrapVillain(trap, 12, false) && Read(trap, figure) && figure.stats.villain == 12 &&
              !figure.stats.villainEvolved);
        CHECK(SetTrapVillain(trap, 9, false) && Read(trap, figure) && figure.stats.villain == 9);
        CHECK(!SetTrapVillain(trap, 99, false, &error) && error == "no such villain");
        // 0 empties it: every villain, the hidden ones too, behind a backup; the toy stays and takes a villain again.
        CHECK(HoldsHiddenVillains(trap));
        const uint16_t trapType = figure.type, trapShape = figure.variant;
        CHECK(SetTrapVillain(trap, 0, false) && Read(trap, figure) && figure.state == figures::AreaState::Blank &&
              figure.stats.villain == 0 && figure.type == trapType && figure.variant == trapShape &&
              !HoldsHiddenVillains(trap));
        CHECK(!Backups(trap).empty() && Restore(trap, Backups(trap).front()) && Read(trap, figure) &&
              figure.stats.villain == 9 && HoldsHiddenVillains(trap));
        CHECK(SetTrapVillain(trap, 0, false) && SetTrapVillain(trap, 12, false) && Read(trap, figure) &&
              figure.stats.villain == 12 && !figure.stats.villainEvolved && !HoldsHiddenVillains(trap));
        figures::FigureStats kept;
        CHECK(Read(master, figure) && (kept = figure.stats, !SetTrapVillain(master, 0, false, &error)) &&
              error == "not a readable trap" && Read(master, figure) && figure.level == 20 &&
              figure.stats.gold == kept.gold && !HoldsHiddenVillains(master));
        CHECK(!SetTrapVillain(master, 9, false, &error) && Read(master, figure) && figure.stats.villain == 0);
        const std::string busy = R"({"game": "launcher", "pid": )" + LivePid + R"(, "since": "2026-10-24T10:00:00Z"})";
        SDL_SaveFile((trap + ".lock").c_str(), busy.data(), busy.size());
        CHECK(GetLock(trap).Busy() && !SetTrapVillain(trap, 12, false, &error) && error == "in use by launcher");
        SDL_RemovePath((trap + ".lock").c_str());
        for (const std::string& path : { trap, master, mini, elite })
            CHECK(Delete(path));
    }

    // The ring round a toy's picture: its game of origin's colour (Origin), whatever the toy.
    void TestBaseColor()
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        auto first = [&](const char* game, Category category) -> const Toy* {
            for (const Toy& toy : catalogue.Toys())
                if (toy.game == game && toy.category == category)
                    return &toy;
            return nullptr;
        };
        const Toy* spyro = first("ssa", Category::Core);
        const Toy* top = first("swapforce", Category::SwapTop);
        const Toy* mini = first("trapteam", Category::Mini);
        const Toy* driver = first("superchargers", Category::SuperCharger);
        const Toy* sensei = first("imaginators", Category::Sensei);
        const Toy* item = first("ssa", Category::MagicItem);
        const Toy* trap = first("trapteam", Category::Trap);
        CHECK(spyro && top && mini && driver && sensei && item && trap);
        if (!(spyro && top && mini && driver && sensei && item && trap))
            return;
        CHECK(catalogue.BaseColor(*spyro, 0) == 0x3DBE5A);
        CHECK(catalogue.BaseColor(*spyro, 0x1801) == 0xF08A24); // a Series 2 repose came with Giants
        CHECK(catalogue.BaseColor(*top, 0) == 0x2F8FE8 && catalogue.BaseColor(*mini, 0) == 0xE0383E);
        CHECK(catalogue.BaseColor(*driver, 0) == 0x9AA3AE && catalogue.BaseColor(*sensei, 0) == 0xE8B923);
        CHECK(catalogue.BaseColor(*item, 0) == 0x3DBE5A && catalogue.BaseColor(*trap, 0) == 0xE0383E);
        const Toy* terrabite = catalogue.Find(505);
        const Toy* barkley = catalogue.Find(540);
        CHECK(terrabite && catalogue.BaseColor(*terrabite, 0) == 0x3DBE5A &&
              catalogue.BaseColor(*terrabite, 0x3000) == 0xE0383E); // the Trap Team mini
        CHECK(barkley && catalogue.BaseColor(*barkley, 0) == 0xF08A24);
        for (const Toy& toy : catalogue.Toys())
            CHECK(catalogue.BaseColor(toy, 0) != 0); // vehicles, crystals, adventure pieces, trophies too
    }

    // Every game's seats sit where the launcher puts them and an online session reads them: two slots for a player
    // seat (top, bottom) wherever the seats take swappers, one for every other seat.
    void TestSeatSlots()
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        const Game* ssa = catalogue.FindGame("ssa");
        const Game* swapforce = catalogue.FindGame("swapforce");
        const Game* superchargers = catalogue.FindGame("superchargers");
        CHECK(ssa != nullptr && swapforce != nullptr && superchargers != nullptr);
        if (ssa == nullptr || swapforce == nullptr || superchargers == nullptr)
            return;
        for (const Game* game : { ssa, swapforce }) // p1, p2, item, adventure
        {
            CHECK(SeatSlot(*game, 0) == 0 && SeatSlot(*game, 0, 1) == 1 && SeatSlot(*game, 1) == 2 &&
                  SeatSlot(*game, 1, 1) == 3 && SeatSlot(*game, 2) == 4 && SeatSlot(*game, 3) == 5);
            CHECK(SeatSlot(*game, 2, 1) == -1 && SeatSlot(*game, 4) == -1);
            CHECK(SlotSeat(*game, 1) == 0 && SlotSeat(*game, 2) == 1 && SlotSeat(*game, 3) == 1 &&
                  SlotSeat(*game, 4) == 2 && SlotSeat(*game, 5) == 3 && SlotSeat(*game, 6) == -1 &&
                  SlotSeat(*game, -1) == -1);
        }
        // p1, vehicle1, p2, vehicle2, item, trap: a vehicle seat is a player's but takes one slot.
        CHECK(SeatSlot(*superchargers, 1) == 2 && SeatSlot(*superchargers, 1, 1) == -1 &&
              SeatSlot(*superchargers, 2) == 3 && SeatSlot(*superchargers, 3) == 5 && SeatSlot(*superchargers, 5) == 7);
        for (const Game& game : catalogue.Games())
            for (size_t seat = 0; seat < game.seats.size(); ++seat)
                for (int half = 0; half < SeatSlotCount(game, seat); ++half)
                    CHECK(SlotSeat(game, SeatSlot(game, seat, half)) == int(seat));
        Game plain; // no swappers: one slot per seat
        plain.seats = { Seat{ "p1", 1, { Category::Core } }, Seat{ "p2", 2, { Category::Core } } };
        CHECK(SeatSlot(plain, 0) == 0 && SeatSlot(plain, 0, 1) == -1 && SeatSlot(plain, 1) == 1 &&
              SlotSeat(plain, 1) == 1);
    }

    // SuperChargers' and Imaginators' toys: a plain figure's year-and-flag id reads as the toy, a crystal's shape as its
    // name, a crystal shows its battle class.
    void TestLaterGames()
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        const Toy* fiesta = catalogue.Find(3400);
        const Toy* vehicle = catalogue.Find(3227);
        const Toy* crystal = catalogue.Find(682);
        CHECK(fiesta != nullptr && vehicle != nullptr && vehicle->category == Category::Vehicle && crystal != nullptr &&
              crystal->category == Category::CreationCrystal && crystal->element == Element::Air);
        VariantInfo plain = catalogue.Describe(fiesta, 0x4100);
        CHECK(plain.name == "Fiesta" && plain.kind == VariantKind::Base && plain.known);
        CHECK(catalogue.Describe(vehicle, 0x4000).name == "Crypt Crusher");
        CHECK(catalogue.Describe(catalogue.Find(601), 0x5000).name == "King Pen");
        CHECK(catalogue.Describe(fiesta, 0x4515).name == "Frightful Fiesta");
        CHECK(catalogue.Describe(catalogue.Find(3500), 0x4000).name == "Sky Trophy");
        Catalogue::Reading seen = catalogue.Read("superchargers", fiesta, 0x4100);
        CHECK(seen.works && seen.kind == VariantKind::Base);
        VariantInfo shape = catalogue.Describe(crystal, 0x5202);
        CHECK(shape.name == "Air Angel Crystal" && shape.kind == VariantKind::Shape);
        CHECK(catalogue.Describe(crystal, 0x5299).kind == VariantKind::Shape); // an unlisted shape stays a shape
        seen = catalogue.Read("imaginators", crystal, 0x5207);
        CHECK(seen.works && seen.exact && seen.seen != nullptr && seen.seen->name == "Air Lantern Crystal");
        CHECK(!catalogue.Read("superchargers", crystal, 0x5207).works); // SuperChargers does not read crystals

        std::string made = Create(682, 0x5202);
        Figure figure;
        CHECK(Read(made, figure) && figure.DisplayName() == "Air Angel Crystal" && !HasProgress(figure) &&
              figure.state == figures::AreaState::Blank && LevelText(figure, "imaginators") == "Ready to create" &&
              LevelText(figure, "imaginators", true) == "À créer");
        CHECK(CreationName(figure).empty() && CardName({ &figure, nullptr }) == "Air Angel Crystal");
        CHECK(BattleClassText(4) == "Ninja" && BattleClassText(1, true) == "Chevalier" && BattleClassText(11).empty());
        // Its first creation, then an edit: the class and the level show on the card.
        figures::CrystalStats creation;
        creation.name = "ZAPPER";
        creation.battleClass = 7;
        creation.experience = 6000; // level 5
        std::string why;
        CHECK(WriteCrystal(made, creation, &why) && Read(made, figure) && figure.state == figures::AreaState::Valid &&
              figure.level == 5 && LevelText(figure, "imaginators") == "Sorcerer · Level 5" &&
              figures::NicknameUtf8(figure.stats) == "ZAPPER");
        // Its creation's name first, so crystals of one element do not all read and sort alike.
        CHECK(CreationName(figure) == "ZAPPER (Air Angel Crystal)" &&
              CardName({ &figure, nullptr }) == "ZAPPER (Air Angel Crystal)");
        // The game's portrait of the creation, kept by the serial; a remade one replaces it.
        CHECK(figure.serial.size() == 8 && CreationPicturePath(figure).empty());
        Image portrait{ 2, 2, { 0xFF0000FF, 0xFF00FF00, 0xFFFF0000, 0xFFFFFFFF } };
        CHECK(SaveCreationPicture(figure, portrait));
        std::string first = CreationPicturePath(figure);
        CHECK(!first.empty() && LoadPng(first).rgba == portrait.rgba);
        portrait.rgba[0] = 0xFF000000;
        CHECK(SaveCreationPicture(figure, portrait));
        std::string second = CreationPicturePath(figure);
        CHECK(!second.empty() && second != first && !std::filesystem::exists(first) &&
              LoadPng(second).rgba == portrait.rgba);
        Figure notCrystal = figure;
        notCrystal.toy = vehicle;
        CHECK(!SaveCreationPicture(notCrystal, portrait) && CreationPicturePath(notCrystal).empty());
        figure.label = "Mine";
        CHECK(CreationName(figure).empty() && CardName({ &figure, nullptr }) == "Mine");
        figure.label.clear();
        figures::CrystalStats back;
        CHECK(ReadCrystal(made, back) == figures::AreaState::Valid && back.hasRecipe && back.battleClass == 7);
        back.experience = figures::CrystalLevelExperience(42);
        CHECK(WriteCrystal(made, back) && Read(made, figure) && figure.level == 42 &&
              LevelText(figure, "imaginators", true) == "Sorcier · Niveau 42");
        CHECK(Read(made, figure) && figure.missingSignature); // made here: no factory signature
        CHECK(SignatureText(figure) == "Signature: none (a real game would refuse it)" &&
              SignatureText(figure, true) == "Signature : aucune (un vrai jeu le refuserait)");
        Figure signedCrystal = figure;
        signedCrystal.missingSignature = false;
        CHECK(SignatureText(signedCrystal) == "Signature: factory" &&
              SignatureText(signedCrystal, true) == "Signature : d'usine");
        FigureData other3 = figures::CreateCrystal(683, 0x5209, back);
        CHECK(ReplaceDump(made, other3) && Read(made, figure) && figure.type == 683 && figure.level == 42);
        // Reset to new: a signed crystal goes back to blank (the game's creator opens), its factory signature kept.
        FigureData signedTag = figures::CreateCrystal(683, 0x5209, back);
        for (size_t block : { 2, 4, 34, 62 })
            signedTag[block * FigureBlockSize] = 0x5A;
        CHECK(ReplaceDump(made, signedTag) && ResetToNew(made) && Read(made, figure) &&
              figure.state == figures::AreaState::Blank && !figure.missingSignature);
        std::string reset = ReadText(made);
        for (size_t block : { 2, 4, 34, 62 })
            CHECK(reset.size() == 1024 && reset[block * FigureBlockSize] == 0x5A);
        std::string other = Create(3227);
        Figure notImaginators;
        CHECK(Read(other, notImaginators) && SignatureText(notImaginators).empty());
        CHECK(!WriteCrystal(other, back, &why) && why == "not a creation crystal" && Delete(other));
        // The launcher's and the Toy Box's plain crystal: no base variant in the catalogue, so variant 0; it still gets
        // the 2016 sector-0 trailer (access FF 07 80 69, key byte 0x51), or the game calls it corrupted.
        const Toy* undead = catalogue.Find(683);
        std::string plainCrystal = Create(683, StandardVariant(*undead));
        std::string plainTag = ReadText(plainCrystal);
        CHECK(StandardVariant(*undead) == 0 && plainTag.size() == 1024 && plainTag[0x1C] == 0 && plainTag[0x1D] == 0 &&
              uint8_t(plainTag[0x36]) == 0xFF && uint8_t(plainTag[0x37]) == 0x07 && uint8_t(plainTag[0x38]) == 0x80 &&
              uint8_t(plainTag[0x3F]) == 0x51 && Delete(plainCrystal));
        CHECK(Delete(made));

        // A vehicle's gearbits: only once the game used it (its first use writes the fields beside them).
        std::string car = Create(3227), fiestaDump = Create(3400), error;
        CHECK(!SetGearbits(car, 500, &error) && error == "never used by the game");
        CHECK(!SetGearbits(fiestaDump, 500, &error) && error == "not a vehicle");
        // Its Edit fields (shield, weapon, gearbits) only once driven; never another toy.
        CHECK(Read(car, figure) && !EditsVehicle(figure) && Read(fiestaDump, figure) && !EditsVehicle(figure));
        figures::FigureStats used;
        used.platforms = 2;
        used.giantsExperience = 9;
        CHECK(WriteStats(car, used) && SetGearbits(car, 500) && Read(car, figure) &&
              figures::Gearbits(figure.stats) == 500 && figure.stats.giantsExperience == 9 && !HasProgress(figure) &&
              EditsVehicle(figure));
        // Its garage upgrades on the card: bits 0-4 the shield's, 5-9 the weapon's (0x0023 = shield 2, weapon 1).
        CHECK(LevelText(figure, "superchargers") == "Shield 0 · Weapon 0");
        used.upgrades = 0x0023;
        CHECK(WriteStats(car, used) && Read(car, figure) &&
              LevelText(figure, "superchargers") == "Shield 2 · Weapon 1" &&
              LevelText(figure, "superchargers", true) == "Bouclier 2 · Arme 1");

        // A racing trophy's captured villains (bit i, its i-th racing villain): written, read back, another write
        // replaces them; the Kaos Trophy and other toys are refused. The racing villains and their vehicles come with a
        // trophy, never as toys: a dump of one is never listed (issue #165).
        const Toy* sky = catalogue.Find(3500);
        CHECK(sky != nullptr && sky->racingVillains == std::vector<uint16_t>({ 3440, 3441, 3442, 3443 }) &&
              catalogue.Find(3503) != nullptr && catalogue.Find(3503)->racingVillains.empty());
        CHECK(catalogue.Find(3440)->FromTrophy() && catalogue.Find(3467)->FromTrophy() &&
              catalogue.Find(3470)->FromTrophy() && catalogue.Find(3497)->FromTrophy() && !sky->FromTrophy() &&
              !vehicle->FromTrophy() && !fiesta->FromTrophy());
        std::string trophy = Create(3500), kaos = Create(3503), pepper = Create(3440), toaster = Create(3470);
        CHECK(Read(trophy, figure) && figures::TrophyVillains(figure.stats) == 0);
        CHECK(SetTrophyVillains(trophy, 0x09) && Read(trophy, figure) && figure.state == figures::AreaState::Valid &&
              figures::TrophyVillains(figure.stats) == 0x09);
        CHECK(SetTrophyVillains(trophy, 0x06) && Read(trophy, figure) && figures::TrophyVillains(figure.stats) == 0x06);
        CHECK(!SetTrophyVillains(kaos, 1, &error) && error == "not a racing trophy");
        CHECK(!SetTrophyVillains(fiestaDump, 1, &error) && error == "not a racing trophy");
        std::vector<Figure> listed = List();
        auto listedHas = [&listed](const std::string& path) {
            return std::any_of(listed.begin(), listed.end(), [&path](const Figure& f) { return f.path == path; });
        };
        CHECK(listedHas(trophy) && listedHas(kaos) && !listedHas(pepper) && !listedHas(toaster));
        for (const std::string& path : { trophy, kaos, pepper, toaster })
            CHECK(Delete(path));
        CHECK(Delete(car) && Delete(fiestaDump));
    }

    // A blank LightCore toy: the Giants toy with its own variant, as the Toy Box creates it. Last, so that the counts
    // the other tests make are not changed.
    void TestGiants()
    {
        using namespace collection;
        std::string lightcore = Create(100, 0x1206);
        Figure figure;
        CHECK(Read(lightcore, figure) && figure.type == 100 && figure.variant == 0x1206 &&
              figure.Kind() == VariantKind::LightCore);
        CHECK(figure.DisplayName() == "LightCore Jet-Vac" && figure.state == figures::AreaState::Blank &&
              figure.level == 1);
        figures::FigureStats stats;
        figures::SetTotalExperience(stats, 42700);
        CHECK(
            WriteStats(lightcore, stats) && Read(lightcore, figure) && figure.level == 11 && figure.variant == 0x1206);
        CHECK(Duplicate(lightcore) != "" && Read(lightcore, figure) && figure.level == 11);

        // Every variant Giants knows, created as the Toy Box and Arkeyan Launcher create it: the tag carries the toy type
        // and the variant id the catalogue gives, the collection names it, and Giants reads the subtype it shows
        // (Spyro's Adventure reads the toy type only: the same character, docs/runtime/host/figures.md).
        int made = 0;
        for (const Toy& toy : Catalogue::Get().Toys())
            for (const Variant& variant : toy.variants)
            {
                if ((toy.game != "ssa" && toy.game != "giants") || !GiantsKnows(toy, variant))
                    continue;
                std::string path = Create(toy.type, variant.id);
                bool ok = Read(path, figure) && figure.type == toy.type && figure.variant == variant.id &&
                          figure.DisplayName() == variant.name && figure.Kind() == variant.kind;
                CHECK(ok);
                if (!ok)
                    fprintf(stderr, "  created %s (%u:%04X) is not that figure\n", variant.name.c_str(), toy.type,
                        variant.id);
                made += ok;
                CHECK(Delete(path, "test"));
            }
        CHECK(made == 49);
    }

    // collection::Upgrades on a scratch data folder: the plain list without a file, then a file as art::Extract writes
    // it (a made-up one: game text never goes into a test), its languages, a Legendary sharing its base toy's list.
    // "On the wheel": added to the wheel of every player seat that reads the figure, removed for good.
    void TestWheel()
    {
        using namespace collection;
        auto fileOf = [](const std::string& path) { return path.substr(path.rfind('/') + 1); };
        auto count = [](const char* game, const char* seat, const std::string& file) {
            std::vector<WheelPlace> wheel = GetWheel(game, seat);
            return std::count_if(
                wheel.begin(), wheel.end(), [&](const WheelPlace& p) { return p.file == file && p.pinned; });
        };
        std::string file = fileOf(Create(14)); // Gill Grunt
        CHECK(!OnWheel("ssa", file) && SetOnWheel("ssa", file, true) && OnWheel("ssa", file));
        CHECK(count("ssa", "p1", file) == 1 && count("ssa", "p2", file) == 1);
        CHECK(SetOnWheel("ssa", file, true) && count("ssa", "p1", file) == 1);
        CHECK(SetOnWheel("ssa", file, false) && !OnWheel("ssa", file) && count("ssa", "p1", file) == 0);
        std::vector<std::string> skipped = GetWheelSkipped("ssa", "p1");
        CHECK(std::find(skipped.begin(), skipped.end(), file) != skipped.end());
        CHECK(SetOnWheel("ssa", file, true));
        skipped = GetWheelSkipped("ssa", "p1");
        CHECK(std::find(skipped.begin(), skipped.end(), file) == skipped.end());
        // Giants does not read a Swap Force toy; with all eight places pinned a ninth figure is refused.
        CHECK(!SetOnWheel("giants", fileOf(Create(3000)), true));
        // SuperChargers' wheel: a real vehicle goes on it, a racing villain's (Toaster Bomber) does not.
        CHECK(SetOnWheel("superchargers", fileOf(Create(3225)), true));
        CHECK(!SetOnWheel("superchargers", fileOf(Create(3470)), true));
        std::vector<WheelPlace> full(8);
        for (size_t i = 0; i < full.size(); i++)
            full[i] = { "x" + std::to_string(i) + ".sky", true };
        // Three pages: a full first page sends the figure to page 2; with every page pinned it is refused.
        CHECK(SetWheel("giants", "p1", full) && SetWheel("giants", "p2", full) && SetOnWheel("giants", file, true) &&
              OnWheel("giants", file) && GetWheel("giants", "p1", 1)[0].file == file &&
              GetWheel("giants", "p1")[0].file == "x0.sky");
        CHECK(SetOnWheel("giants", file, false) && GetWheel("giants", "p1", 1)[0].file.empty() &&
              GetWheel("giants", "p2", 1)[0].file.empty());
        for (int page = 1; page < WheelPages; page++)
            CHECK(SetWheel("giants", "p1", full, page) && SetWheel("giants", "p2", full, page));
        CHECK(!SetOnWheel("giants", file, true) && !OnWheel("giants", file));
        // A place the recents filled on page 1 is replaced only once pages 2 and 3 are full.
        std::vector<WheelPlace> recents(8);
        for (size_t i = 0; i < recents.size(); i++)
            recents[i] = { "r" + std::to_string(i) + ".sky", false };
        CHECK(SetWheel("swapforce", "p1", recents) && SetWheel("swapforce", "p2", recents) &&
              SetOnWheel("swapforce", file, true) && GetWheel("swapforce", "p1", 1)[0].file == file &&
              GetWheel("swapforce", "p1")[0].file == "r0.sky");
        CHECK(SetOnWheel("swapforce", file, false));
        for (int page = 1; page < WheelPages; page++)
            CHECK(SetWheel("swapforce", "p1", full, page) && SetWheel("swapforce", "p2", full, page));
        CHECK(SetOnWheel("swapforce", file, true) && GetWheel("swapforce", "p1")[0].file == file &&
              GetWheel("swapforce", "p1")[0].pinned);
        // The page each seat's wheel was left on; pages 2 and 3 keep their own key, page 1 stays "wheel".
        CHECK(GetWheelPage("ssa", "p1") == 0 && SetWheelPage("ssa", "p1", 2) && GetWheelPage("ssa", "p1") == 2 &&
              GetWheelPage("ssa", "p2") == 0);
    }

    void TestUpgrades()
    {
        using namespace collection;
        SetVariable("ARKEYAN_DATA", g_scratch + "/data");
        const Toy* spyro = Catalogue::Get().Find(16);
        UpgradeTable plain = Upgrades(*spyro, "giants", "en");
        CHECK(!plain.fromDisc && plain.upgrades.size() == 11 && plain.upgrades[0].bit == 2 &&
              plain.upgrades[0].name == "Upgrade 1");
        CHECK(plain.upgrades[4].bit == 6 && plain.upgrades[4].path == UpgradePath::First &&
              plain.upgrades[7].bit == 6 && plain.upgrades[7].path == UpgradePath::Second &&
              plain.upgrades[10].bit == UpgradeSoulGemBit && plain.upgrades[10].price == 4000);
        CHECK(Upgrades(*spyro, "giants", "fr").upgrades[0].name == "Amélioration 1" && plain.pathNames[1] == "Path 2");

        // The Edit rules: basic ones toggle; a path upgrade chooses its path; the other path is greyed and switching to it
        // keeps the bought count; All / None.
        const Upgrade& basic = plain.upgrades[0];
        const Upgrade& first = plain.upgrades[4];
        const Upgrade& second = plain.upgrades[7];
        uint16_t bits = ToggleUpgrade(plain, 0, basic);
        CHECK(bits == 0x0004 && UpgradeBought(plain, bits, basic) && ToggleUpgrade(plain, bits, basic) == 0);
        bits = ToggleUpgrade(plain, bits, first);
        CHECK(bits == 0x0045 && UpgradeBought(plain, bits, first) && !UpgradeBought(plain, bits, second) &&
              UpgradeGreyed(plain, bits, second) && !UpgradeGreyed(plain, bits, first));
        bits = ToggleUpgrade(plain, bits, plain.upgrades[5]);
        CHECK(bits == 0x00C5 && BoughtCount(plain, bits) == 3);
        // Switching to the second path: the two bought path upgrades move, this one stays bought.
        bits = ToggleUpgrade(plain, bits, second);
        CHECK(bits == 0x00C7 && UpgradeBought(plain, bits, second) && UpgradeBought(plain, bits, plain.upgrades[8]) &&
              UpgradeGreyed(plain, bits, first));
        CHECK(AllUpgrades(plain, 0) == 0x03FD && AllUpgrades(plain, bits) == 0x03FF &&
              NoUpgrades(plain, 0x7FFF) == 0x4000);
        CHECK(BoughtCount(plain, AllUpgrades(plain, 0)) == 8);
        // The sheet: both paths before one is chosen, then only that one.
        CHECK(UpgradeShown(plain, 0x0004, first) && UpgradeShown(plain, 0x0004, second) &&
              !UpgradeShown(plain, 0x00C7, first) && UpgradeShown(plain, 0x00C7, second) &&
              UpgradeShown(plain, 0x00C7, basic));
        std::vector<UpgradePath> groups = UpgradeGroups(plain);
        CHECK(groups.size() == 4 && groups[0] == UpgradePath::Basic && groups[3] == UpgradePath::SoulGem);

        // The editors' bits: the field's 0-9, then the extra area's Wow Pow (bit 10) and the other path's three (11-13);
        // the field's own bits 10-15 (Giants' collection count) kept.
        figures::FigureStats figure;
        figure.upgrades = 0x0C7F;
        CHECK(EditorBits(plain, figure) == 0x007F);
        figure.wowPow = 1;
        figure.otherPathUpgrades = 5;
        CHECK(EditorBits(plain, figure) == (0x007F | 1 << 10 | 5 << 11));
        StoreEditorBits(plain, 0x03FF | 2 << 11, figure);
        CHECK(figure.upgrades == 0x0FFF && figure.wowPow == 0 && figure.otherPathUpgrades == 2);
        StoreEditorBits(plain, NoUpgrades(plain, EditorBits(plain, figure)), figure);
        CHECK(figure.upgrades == 0x0C00 && figure.wowPow == 0 && figure.otherPathUpgrades == 0);

        // A game that keeps both paths (SuperChargers, Imaginators): the other path's upgrades are bits 11-13, never
        // greyed; choosing the other path swaps the two.
        UpgradeTable both = plain;
        both.keepsOtherPath = true;
        bits = ToggleUpgrade(both, 0, first); // the first path, its first upgrade
        CHECK(bits == 0x0041 && UpgradeBought(both, bits, first) && !UpgradeGreyed(both, bits, second));
        bits = ToggleUpgrade(both, bits, second); // switches: the first path's upgrade goes to bit 11
        CHECK(bits == 0x0843 && UpgradeBought(both, bits, second) && UpgradeBought(both, bits, first) &&
              !UpgradeBought(both, bits, plain.upgrades[5]));
        CHECK(AllUpgrades(both, 0) == (0x03FD | 7 << 11) && BoughtCount(both, AllUpgrades(both, 0)) == 11);
        bits = ToggleUpgrade(both, bits, first); // back: the second path's goes to bit 11, the first's comes back
        CHECK((bits & 3) == 1 && (bits >> 6 & 7) == 1 && (bits >> 11 & 7) == 1);

        // A swapper half kept both ways: its two path upgrades are bits 5-6 on the chosen path, 11-12 on the other.
        UpgradeTable half;
        half.keepsOtherPath = true;
        for (int bit : { 2, 3, 4 })
            half.upgrades.push_back({ bit, UpgradePath::Basic, 0, "b", {} });
        for (UpgradePath path : { UpgradePath::First, UpgradePath::Second })
            for (int bit : { 5, 6 })
                half.upgrades.push_back({ bit, path, 0, "p", {} });
        half.upgrades.push_back({ 7, UpgradePath::SoulGem, 0, "s", {} });
        uint16_t halfBits = ToggleUpgrade(half, 0, half.upgrades[3]);
        CHECK(halfBits == 0x0021);
        halfBits = ToggleUpgrade(half, halfBits, half.upgrades[5]);
        CHECK(halfBits == 0x0823 && UpgradeBought(half, halfBits, half.upgrades[3]) &&
              UpgradeBought(half, halfBits, half.upgrades[5]) && !UpgradeBought(half, halfBits, half.upgrades[6]));
        CHECK(AllUpgrades(half, 0) == 0x18FD && BoughtCount(half, 0x18FD) == 8);

        // A vehicle (SuperChargers' garage): the shield's and the weapon's five levels, bought in order.
        UpgradeTable vehicle = Upgrades(*Catalogue::Get().Find(3227), "superchargers", "en");
        CHECK(vehicle.vehicle && vehicle.upgrades.size() == 10 && vehicle.upgrades[5].path == UpgradePath::Weapon &&
              vehicle.upgrades[5].bit == 5);
        uint16_t gauges = ToggleUpgrade(vehicle, 0, vehicle.upgrades[2]); // shield level 3: levels 1-3
        CHECK(gauges == 0x0007);
        gauges = ToggleUpgrade(vehicle, gauges, vehicle.upgrades[6]); // weapon level 2: levels 1-2
        CHECK(gauges == 0x0067);
        gauges = ToggleUpgrade(vehicle, gauges, vehicle.upgrades[1]); // giving shield level 2 back gives back 3
        CHECK(gauges == 0x0061 && NoUpgrades(vehicle, 0xFC61) == 0xFC00);
        figures::FigureStats car;
        car.upgrades = 0x0023;
        car.wowPow = 1; // a vehicle's extra +0x06 is not a Wow Pow: never touched
        CHECK(EditorBits(vehicle, car) == 0x0023);
        StoreEditorBits(vehicle, 0x0003, car);
        CHECK(car.upgrades == 0x0003 && car.wowPow == 1);

        // The game's marks become words, the description is its first sentence.
        CHECK(UpgradeLabel("Press &ICON(0,ICON_ENTER) to fly.\nFaster", "en") == "Press the button to fly. Faster");
        CHECK(UpgradeLine("Press { to fly. Faster", "fr") == "Press le bouton to fly" &&
              UpgradeLine("Big hit!  Really.", "en") == "Big hit!");

        std::filesystem::path file = UpgradeFile("giants");
        CHECK(file == std::filesystem::path(g_scratch) / "data" / "Giants" / "upgrades.json");
        std::filesystem::create_directories(file.parent_path());
        const char* made = R"json({"format": 1, "game": "giants", "toys": {"16": {
            "paths": [{"name": {"en": "Path A", "fr": "Voie A"}, "description": {"en": "First"}}, {"name": {"en": "Path B"}}],
            "groups": {"0": {"fr": "Améliorations de base", "nl": "Basisupgrades"}, "2": {"en": "BasicUpgrades"}, "3": {"en": "Soul Gem"}},
            "upgrades": [{"bit": 2, "path": 0, "price": 500, "name": {"en": "Upgrade A", "fr": "Amélioration A", "de": "Verbesserung A"}, "description": {"en": "Does A"}},
                         {"bit": 3, "path": 0, "price": 700, "name": {"fr": "Seulement B", "nl": "Alleen B"}, "description": {}},
                         {"bit": 10, "path": 4, "price": 5000, "name": {"en": "Wow"}, "description": {}, "year": 1},
                         {"bit": 10, "path": 4, "price": 5000, "name": {"en": "Wow 2013"}, "description": {}, "year": 2}]}}})json";
        SDL_SaveFile(datadir::Text(file).c_str(), made, strlen(made));
        UpgradeTable read = Upgrades(*spyro, "giants", "fr");
        CHECK(read.fromDisc && read.upgrades.size() == 4 && read.upgrades[0].name == "Amélioration A" &&
              read.upgrades[0].description == "Does A" && !read.keepsOtherPath);
        CHECK(read.upgrades[2].bit == UpgradeWowPowBit && read.upgrades[2].path == UpgradePath::WowPow &&
              read.upgrades[2].price == 5000 && read.upgrades[2].year == 1);
        CHECK(read.pathNames[0] == "Voie A" && read.pathNames[1] == "Path B" && read.pathDescriptions[0] == "First");
        CHECK(read.groupNames[0] == "Améliorations de base" && read.groupNames[3] == "Soul Gem" &&
              read.groupNames[4].empty());
        // Swap Force's swapper halves name their basic group like an object: the words are split, real words kept.
        CHECK(read.groupNames[2] == "Basic Upgrades" &&
              Upgrades(*spyro, "giants", "nl").groupNames[0] == "Basisupgrades");
        // Any language the disc has; else English; else the disc's first.
        UpgradeTable german = Upgrades(*spyro, "giants", "de");
        CHECK(german.upgrades[0].name == "Verbesserung A" && german.upgrades[1].name == "Seulement B" &&
              german.groupNames[0] == "Améliorations de base");
        CHECK(Upgrades(*spyro, "giants", "nl").upgrades[1].name == "Alleen B");
        // An edition whose own texts are not read shows the original's, once that game is installed.
        CHECK(!Upgrades(*spyro, "ssa_wiiu", "en").fromDisc);
        std::filesystem::path original = UpgradeFile("ssa");
        std::filesystem::create_directories(original.parent_path());
        SDL_SaveFile(datadir::Text(original).c_str(), made, strlen(made));
        CHECK(Upgrades(*spyro, "ssa_wiiu", "en").upgrades[0].name == "Upgrade A");
        std::filesystem::remove(original);
        // The figure's Wow Pow: the one of its year, none for a figure that is not a repose.
        UpgradeTable series2 = Upgrades(*spyro, "giants", "en", 0x1801),
                     series3 = Upgrades(*spyro, "giants", "en", 0x2805),
                     series1 = Upgrades(*spyro, "giants", "en", 0x0000);
        CHECK(series2.upgrades.size() == 3 && series2.upgrades[2].name == "Wow");
        CHECK(series3.upgrades.size() == 3 && series3.upgrades[2].name == "Wow 2013");
        CHECK(series1.upgrades.size() == 2);
        CHECK(Upgrades(*Catalogue::Get().Find(416), "giants", "en").upgrades[0].name ==
              "Upgrade A"); // Legendary Spyro: Spyro's
        CHECK(Upgrades(*Catalogue::Get().Find(28), "giants", "en").fromDisc); // Dark Spyro too
        CHECK(!Upgrades(*Catalogue::Get().Find(14), "giants", "en").fromDisc); // not in the file
        CHECK(!Upgrades(*spyro, "ssa", "en").fromDisc); // the other game's file
        std::filesystem::remove(file);
        CHECK(!Upgrades(*spyro, "giants", "en").fromDisc);
        std::filesystem::path later = UpgradeFile("superchargers");
        std::filesystem::create_directories(later.parent_path());
        const char* keeps = R"json({"format": 1, "game": "superchargers", "keeps_other_path": true, "toys": {"16": {
            "paths": [], "upgrades": [{"bit": 6, "path": 1, "price": 1700, "name": {"fr": "A"}, "description": {},
            "icon": "Zook_AbilityUpgrades.Zook_Up5a"}, {"bit": 7, "path": 1, "price": 2200, "name": {}, "description": {}}]}}})json";
        SDL_SaveFile(datadir::Text(later).c_str(), keeps, strlen(keeps));
        UpgradeTable laterTable = Upgrades(*spyro, "superchargers", "en");
        CHECK(laterTable.keepsOtherPath && laterTable.upgrades.size() == 2);
        // An upgrade's picture, in <portraits>/upgrades/ under its icon in lower case; none for one without.
        const std::string oldPortraits = arkeyanenv::Get("ARKEYAN_PORTRAITS");
        const std::filesystem::path portraits = std::filesystem::path(g_scratch) / "upgrade-portraits";
        SetVariable("ARKEYAN_PORTRAITS", datadir::Text(portraits));
        ForgetPictureFolders();
        const std::string icon = laterTable.upgrades[0].icon;
        CHECK(icon == "Zook_AbilityUpgrades.Zook_Up5a" && laterTable.upgrades[1].icon.empty());
        CHECK(UpgradeIconPath("superchargers", icon).empty()); // not read from the disc yet
        std::filesystem::create_directories(portraits / "upgrades");
        std::ofstream(portraits / "upgrades" / "zook_abilityupgrades.zook_up5a.png") << "png";
        ForgetPictureFolders();
        CHECK(std::filesystem::path(UpgradeIconPath("superchargers", icon)).filename() ==
              "zook_abilityupgrades.zook_up5a.png");
        CHECK(UpgradeIconPath("superchargers", laterTable.upgrades[1].icon).empty());
        CHECK(UpgradeIconPath("nogame", icon).empty());
        // The picture rule: Spyro's own games (SSA, Giants) have none here, so the same place's in SuperChargers is taken
        // for the plain list another game's texts give.
        const UpgradeTable plainSpyro = Upgrades(*spyro, "giants", "en");
        const std::vector<std::string> pictures = UpgradePicturePaths(*spyro, 0, plainSpyro);
        CHECK(pictures.size() == plainSpyro.upgrades.size());
        for (size_t i = 0; i < pictures.size(); i++)
        {
            const Upgrade& upgrade = plainSpyro.upgrades[i];
            const bool same = upgrade.path == UpgradePath::First && upgrade.bit == 6;
            CHECK(same ? std::filesystem::path(pictures[i]).filename() == "zook_abilityupgrades.zook_up5a.png"
                       : pictures[i].empty());
        }
        // A creation crystal's: the elemental attack's by element, the others by class.
        std::filesystem::path crystals = UpgradeFile("imaginators");
        std::filesystem::create_directories(crystals.parent_path());
        const char* crystalFile = R"json({"format": 1, "game": "imaginators", "toys": {},
            "crystal_classes": {"3": ["", "", "", "", "P.Primary0", "P.Primary1", "C.S0", "C.S1", "C.S2", "C.S3", "", "G.Gem"]},
            "crystal_elements": {"fire": ["E.Fire_00", "E.Fire_01", "E.Fire_02", "E.Fire_03"]}})json";
        SDL_SaveFile(datadir::Text(crystals).c_str(), crystalFile, strlen(crystalFile));
        CHECK(CrystalUpgradeIcon(3, Element::Fire, 2) == "E.Fire_02" &&
              CrystalUpgradeIcon(3, Element::Fire, 4) == "P.Primary0");
        CHECK(CrystalUpgradeIcon(3, Element::Water, 0).empty() && CrystalUpgradeIcon(3, Element::Water, 11) == "G.Gem");
        CHECK(CrystalUpgradeIcon(3, Element::Fire, 10).empty() && CrystalUpgradeIcon(4, Element::Fire, 6).empty() &&
              CrystalUpgradeIcon(3, Element::Fire, 12).empty());
        std::filesystem::remove(crystals);
        std::filesystem::remove_all(portraits);
        if (oldPortraits.empty())
            UnsetVariable("ARKEYAN_PORTRAITS");
        else
            SetVariable("ARKEYAN_PORTRAITS", oldPortraits);
        ForgetPictureFolders();
        std::filesystem::remove(later);
    }

    void TestCollection()
    {
        using namespace collection;
        CHECK(Folder() == g_scratch + "/Collection");
        CHECK(List().empty());

        // Create: names from the catalogue, never over an existing file.
        std::string gill = Create(14);
        CHECK(gill == PathOf("014 Gill Grunt.sky"));
        CHECK(Create(14) == PathOf("014 Gill Grunt (2).sky"));
        std::string series = Create(14, 0x1801);
        CHECK(series == PathOf("014 Series 2 Gill Grunt.sky"));
        std::string elite = Create(14, 0x3810);
        std::string item = Create(202);
        std::string giant = Create(102);
        CHECK(Create(5, 0, "a/b:c.sky") == PathOf("a_b_c.sky"));
        CHECK(CreateMissing({ 14, 15, 202 }) == 1); // only Slam Bam was missing

        Figure figure;
        CHECK(Read(gill, figure) && figure.type == 14 && figure.variant == 0 && figure.toy != nullptr);
        CHECK(figure.state == figures::AreaState::Blank && figure.level == 1 && !figure.lock.locked);
        CHECK(Read(series, figure) && figure.Kind() == VariantKind::Series &&
              figure.DisplayName() == "Series 2 Gill Grunt");

        // Stats go into the dump itself.
        figures::FigureStats stats;
        stats.experience = 9000;
        stats.gold = 3000;
        CHECK(WriteStats(gill, stats));
        CHECK(SetNickname(gill, "Ace"));
        CHECK(Read(gill, figure) && figure.state == figures::AreaState::Valid && figure.level == 6 &&
              figure.stats.gold == 3000);
        CHECK(figures::NicknameUtf8(figure.stats) == "Ace");

        // Giants through the collection: level 15 with a hat in a Giants toy (a LightCore: TestGiants).
        figures::FigureStats high;
        figures::SetTotalExperience(high, 96500);
        high.giantsHat = 5;
        CHECK(WriteStats(giant, high) && Read(giant, figure) && figure.level == 15 && figure.stats.giantsHat == 5);
        CHECK(figures::TotalExperience(figure.stats) == 96500 && figure.stats.experience == 33000);
        CHECK(ResetToNew(giant) && Read(giant, figure) && figure.level == 1 && figure.stats.giantsExperience == 0 &&
              figure.state == figures::AreaState::Blank);

        // Metadata in collection.json.
        CHECK(SetLabel(item, "My elixir") && SetFavourite(item, true));
        CHECK(SetEdition(gill, "Crystal Clear Gill Grunt", VariantKind::Crystal));
        Touch(gill, "ssa");
        CHECK(Read(item, figure) && figure.label == "My elixir" && figure.favourite &&
              figure.DisplayName() == "My elixir");
        CHECK(Read(gill, figure) && figure.Kind() == VariantKind::Crystal && figure.lastGame == "ssa" &&
              figure.lastUsed.size() == 20);
        CHECK(SetFavourite(item, false) && Read(item, figure) && !figure.favourite);
#ifndef _WIN32
        {
            // A link left where a temporary could be is never followed.
            const std::filesystem::path index = datadir::FromText(Folder() + "/collection.json"),
                                        sentinel = index.parent_path() / "sentinel.txt";
            std::ofstream(sentinel) << "keep";
            std::error_code linked;
            std::filesystem::create_symlink(sentinel, std::filesystem::path(index) += ".tmp", linked);
            CHECK(!linked && SetFavourite(item, true));
            std::ifstream in(sentinel);
            CHECK(std::string(std::istreambuf_iterator<char>(in), {}) == "keep");
            std::filesystem::remove(std::filesystem::path(index) += ".tmp");
            std::filesystem::remove(sentinel);
            CHECK(SetFavourite(item, false));
        }
#endif

        // Listing and filters.
        CHECK(List().size() == 8);
        Filter filter;
        filter.game = "ssa";
        CHECK(List(filter).size() == 7); // Crusher is a Giant: not an SSA toy
        filter = {};
        filter.category = int(Category::Giant);
        CHECK(List(filter).size() == 1 && List(filter)[0].type == 102);
        filter = {};
        filter.kind = int(VariantKind::EonsElite);
        CHECK(List(filter).size() == 1 && List(filter)[0].path == elite);
        filter = {};
        filter.text = "ace";
        CHECK(List(filter).size() == 1);
        filter = {};
        filter.element = int(Element::Water);
        CHECK(List(filter).size() == 5);
        std::vector<Figure> all = List();
        CHECK(all.front().type == 5 && all.back().type == 202); // core first, items last

        // Rename keeps the metadata.
        std::string error;
        CHECK(Rename(item, "Elixir"));
        std::string renamed = PathOf("Elixir.sky");
        CHECK(Read(renamed, figure) && figure.label == "My elixir");
        CHECK(!Rename(renamed, "014 Gill Grunt.sky", &error) && error.find("exists") != std::string::npos);

        // Locks: ours, another live process's, a dead one's.
        CHECK(Lock(gill, "ssa") && GetLock(gill).mine && !GetLock(gill).Busy());
        CHECK(WriteStats(gill, stats));
        Unlock(gill);
        CHECK(!GetLock(gill).locked);
        std::string other = R"({"game": "launcher", "pid": )" + LivePid + R"(, "since": "2026-10-24T10:00:00Z"})";
        SDL_SaveFile((gill + ".lock").c_str(), other.data(), other.size());
        CHECK(GetLock(gill).Busy() && GetLock(gill).game == "launcher");
        CHECK(!WriteStats(gill, stats, &error) && error == "in use by launcher");
        CHECK(!Lock(gill, "ssa") && !Rename(gill, "x"));
        BreakLock(gill);
        std::string dead = R"({"game": "ssa", "pid": 2147483000, "since": "2026-10-24T10:00:00Z"})";
        SDL_SaveFile((series + ".lock").c_str(), dead.data(), dead.size());
        CHECK(GetLock(series).stale && !GetLock(series).Busy());
        CHECK(ClearStaleLocks() == 1 && !GetLock(series).locked);

        // Backups and restore.
        size_t before = Backups(gill).size(); // WriteStats backs up first
        std::string backup = Backup(gill);
        CHECK(!backup.empty() && Backups(gill).size() == before + 1);
        stats.experience = 33000;
        CHECK(WriteStats(gill, stats) && Read(gill, figure) && figure.level == 10);
        CHECK(Restore(gill, backup) && Read(gill, figure) && figure.level == 6);
        CHECK(Backups(gill).size() == before + 3); // the write and the restore backed up first
        CHECK(Rename(gill, "Gill.sky") && Backups(PathOf("Gill.sky")).size() == before + 3);
    }

    void TestMigration()
    {
        using namespace collection;
        std::string legacy = g_scratch + "/legacy figures";
        SDL_CreateDirectory(legacy.c_str());
        // One dump already in the collection byte for byte, one new, one with a taken name, one not a dump.
        std::string existing = ReadText(PathOf("Gill.sky"));
        SDL_SaveFile((legacy + "/old gill.sky").c_str(), existing.data(), existing.size());
        FigureData spyro = figures::CreateFigure(16);
        SDL_SaveFile((legacy + "/016 Spyro.sky").c_str(), spyro.data(), spyro.size());
        FigureData other = figures::CreateFigure(14);
        SDL_SaveFile((legacy + "/014 Gill Grunt (2).sky").c_str(), other.data(), other.size());
        SDL_SaveFile((legacy + "/short.bin").c_str(), "abc", 3);
        std::string before = ReadText(legacy + "/016 Spyro.sky");

        CHECK(LegacyFolder().empty()); // ARKEYAN_COLLECTION is set and ARKEYAN_MIGRATE_FROM is not
        Migration result = Migrate(legacy);
        CHECK(result.copied == 2 && result.matched == 1 && result.failed == 1);
        CHECK(ReadText(PathOf("016 Spyro.sky")) == before && ReadText(legacy + "/016 Spyro.sky") == before);
        CHECK(SDL_GetPathInfo(PathOf("014 Gill Grunt (2) (2).sky").c_str(), nullptr));
        CHECK(MigratedPath(legacy + "/016 Spyro.sky") == PathOf("016 Spyro.sky"));
        CHECK(MigratedPath(legacy + "/old gill.sky") == PathOf("Gill.sky"));
        CHECK(MigratedPath("/elsewhere/x.sky") == "/elsewhere/x.sky");
        // A second run copies nothing; originals are all still there.
        result = Migrate(legacy);
        CHECK(result.copied == 0 && result.matched == 0 && result.failed == 1);
        CHECK(SDL_GetPathInfo((legacy + "/old gill.sky").c_str(), nullptr) &&
              SDL_GetPathInfo((legacy + "/short.bin").c_str(), nullptr));
    }

    void TestIcons(const char* sheetFolder)
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        std::vector<const Toy*> samples;
        for (int category = 0; category < int(Category::Count); category++)
        {
            for (const Toy& toy : catalogue.Toys())
            {
                if (int(toy.category) == category)
                {
                    samples.push_back(&toy);
                    break;
                }
            }
        }
        samples.push_back(nullptr); // an unknown toy
        for (const Toy* toy : samples)
        {
            Image icon = GeneratedIcon(toy, 96);
            CHECK(icon.width == 96 && icon.rgba.size() == 96 * 96);
            CHECK((icon.rgba[0] >> 24) == 0); // transparent corner
            uint32_t opaque = 0;
            for (uint32_t pixel : icon.rgba)
                opaque += (pixel >> 24) == 255;
            CHECK(opaque > 96 * 96 / 25);
            CHECK((GeneratedIcon(toy, 96, true).rgba[96 * 48] >> 24) == 255); // the tile fills the square
        }
        // The family marks both apps draw: a potion, a compass, a paw; inside at their centre, outside at the corners.
        CHECK(HasKindGlyph(Category::MagicItem) && HasKindGlyph(Category::Adventure) && HasKindGlyph(Category::Mini));
        CHECK(!HasKindGlyph(Category::Core) && KindGlyph(Category::Core, 0, 0) == 1);
        CHECK(KindGlyph(Category::MagicItem, 0, 0.28f) < 0 && KindGlyph(Category::Adventure, 0, 0) < 0 &&
              KindGlyph(Category::Mini, 0, 0.4f) < 0);
        CHECK(KindGlyph(Category::MagicItem, 0.95f, 0.95f) > 0 && KindGlyph(Category::Adventure, 0.95f, 0.95f) > 0 &&
              KindGlyph(Category::Mini, -0.95f, 0.95f) > 0);
        CHECK(KindGlyph(Category::Adventure, 0.78f, 0) < 0 &&
              KindGlyph(Category::Adventure, 0.46f, 0.46f) > 0); // the ring, then the gap
        Image potion = GeneratedIcon(catalogue.Find(200), 64), compass = GeneratedIcon(catalogue.Find(300), 64);
        CHECK(potion.rgba != compass.rgba);
        Image plain = GeneratedIcon(catalogue.Find(14), 64), badged = plain;
        AddBadge(badged, VariantKind::Base);
        CHECK(badged.rgba == plain.rgba);
        AddBadge(badged, VariantKind::Legendary);
        CHECK(badged.rgba[64 * 52 + 52] != plain.rgba[64 * 52 + 52]);
        Image half = Resize(plain, 32, 32), twice = Resize(plain, 128, 128);
        CHECK(half.width == 32 && twice.rgba.size() == 128 * 128);
        // No disc pictures in the scratch folder: the icon is drawn.
        bool fromDisc = true;
        Image icon = Icon(catalogue.Find(14), VariantKind::Dark, 80, &fromDisc);
        CHECK(!fromDisc && icon.width == 80);

        if (sheetFolder == nullptr)
            return;
        // Every category, then the badges, on the menus' element disc and on a tile.
        const int cell = 112, columns = 8;
        std::vector<std::pair<const Toy*, VariantKind>> cells;
        cells.reserve(samples.size() + size_t(VariantKind::Count));
        for (const Toy* toy : samples)
            cells.push_back({ toy, VariantKind::Base });
        for (int kind = 1; kind < int(VariantKind::Count); kind++)
            cells.push_back({ catalogue.Find(14), VariantKind(kind) });
        int rows = int(cells.size() + columns - 1) / columns;
        Image sheet{ cell * columns, cell * rows * 2,
            std::vector<uint32_t>(size_t(cell * columns) * cell * rows * 2, 0xFF402020) };
        for (size_t i = 0; i < cells.size(); i++)
        {
            for (int tile = 0; tile < 2; tile++)
            {
                Image image = GeneratedIcon(cells[i].first, cell - 8, tile == 1);
                AddBadge(image, cells[i].second);
                int x0 = int(i % columns) * cell + 4, y0 = (int(i / columns) + tile * rows) * cell + 4;
                for (int y = 0; y < image.height; y++)
                {
                    for (int x = 0; x < image.width; x++)
                    {
                        uint32_t p = image.rgba[size_t(y) * image.width + x], a = p >> 24;
                        uint32_t& d = sheet.rgba[size_t(y0 + y) * sheet.width + x0 + x];
                        // On the element disc in the first half, as the Toy Box draws it.
                        float dx = x - image.width / 2.0f, dy = y - image.height / 2.0f;
                        if (tile == 0 && dx * dx + dy * dy < image.width * image.width / 4.0f)
                        {
                            uint32_t rgb =
                                ElementRgb(cells[i].first != nullptr ? cells[i].first->element : Element::None);
                            d = 0xFF000000 | (rgb & 0xFF) << 16 | (rgb & 0xFF00) | (rgb >> 16 & 0xFF);
                        }
                        auto mix = [&](int shift) {
                            return ((p >> shift & 0xFF) * a + (d >> shift & 0xFF) * (255 - a)) / 255 << shift;
                        };
                        d = 0xFF000000 | mix(0) | mix(8) | mix(16);
                    }
                }
            }
        }
        std::string path = std::string(sheetFolder) + "/collection_icons.png";
        CHECK(SavePng(sheet, path));
        printf("icons: %s\n", path.c_str());
    }

    void TestAccessorySeats()
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        Catalogue exclusions;
        std::string error;
        CHECK(exclusions.Load(R"({"format":1,"toys":[
            {"type":1,"name":"Allowed","category":"vehicle","game":"test"},
            {"type":2,"name":"Excluded","category":"vehicle","game":"test"}],
            "games":[{"id":"test","accepts":[1,2],"accepts_games":["test"],"rejects":[2]}]})",
            error));
        CHECK(exclusions.Accepts("test", 1) && !exclusions.Accepts("test", 2));
        CHECK(exclusions.Accepted("test").size() == 1);
        CHECK(!exclusions.Read("test", exclusions.Find(2), 0).works);
        for (const char* id : { "superchargers", "imaginators" })
        {
            const Game* game = catalogue.FindGame(id);
            CHECK(game != nullptr);
            if (game == nullptr)
                continue;
            const auto accepted = catalogue.Accepted(id);
            for (uint16_t type : { uint16_t(3423), uint16_t(3424) })
            {
                const Toy* toy = catalogue.Find(type);
                CHECK(toy != nullptr);
                if (toy == nullptr)
                    continue;
                CHECK(!catalogue.Accepts(id, type));
                CHECK(!catalogue.Read(id, toy, StandardVariant(*toy)).works);
                CHECK(std::find(accepted.begin(), accepted.end(), toy) == accepted.end());
            }
            std::vector<Figure> accessories;
            std::vector<Figure> excluded;
            for (const Toy& toy : catalogue.Toys())
            {
                if (toy.category != Category::Trap && toy.category != Category::Vehicle)
                    continue;
                if (toy.name == "Clown Cruiser" || toy.name == "Barrel Blaster")
                {
                    CHECK(!catalogue.Accepts(id, toy.type));
                    CHECK(!catalogue.Read(id, &toy, StandardVariant(toy)).works);
                    CHECK(std::find(accepted.begin(), accepted.end(), &toy) == accepted.end());
                    Figure figure;
                    figure.type = toy.type;
                    figure.toy = &toy;
                    excluded.push_back(figure);
                    continue;
                }
                CHECK(catalogue.Accepts(id, toy.type));
                CHECK(catalogue.Read(id, &toy, StandardVariant(toy)).works);
                CHECK(std::count(accepted.begin(), accepted.end(), &toy) == 1);
                std::vector<std::string> seats;
                for (const Seat& seat : game->seats)
                {
                    if (std::find(seat.accepts.begin(), seat.accepts.end(), toy.category) == seat.accepts.end())
                        continue;
                    seats.push_back(seat.id);
                    CHECK(seat.player == (seat.id == "vehicle1" ? 1 : seat.id == "vehicle2" ? 2 : 0));
                }
                if (toy.category == Category::Trap)
                    CHECK(seats == std::vector<std::string>{ "trap" });
                else
                    CHECK((seats == std::vector<std::string>{ "vehicle1", "vehicle2" }));
                Figure figure;
                figure.type = toy.type;
                figure.toy = &toy;
                accessories.push_back(figure);
            }
            const auto shelf = Group(accessories, GroupBy::Smart, OrderBy::Name, id);
            size_t shown = 0;
            for (const Section& section : shelf)
            {
                CHECK(section.kind != Section::Kind::Foreign);
                shown += section.items.size();
            }
            CHECK(!accessories.empty() && shown == accessories.size());
            const auto foreign = Group(excluded, GroupBy::Smart, OrderBy::Name, id);
            CHECK(foreign.size() == 1 && foreign.front().kind == Section::Kind::Foreign &&
                  foreign.front().items.size() == excluded.size());
        }
        for (const Toy& toy : catalogue.Toys())
        {
            if (toy.category == Category::Trap)
            {
                CHECK(catalogue.Accepts("trapteam", toy.type));
                CHECK(!catalogue.Accepts("swapforce", toy.type));
            }
            if (toy.category == Category::Vehicle)
                CHECK(!catalogue.Accepts("trapteam", toy.type));
            if (toy.category == Category::Sensei || toy.category == Category::CreationCrystal)
                CHECK(!catalogue.Accepts("superchargers", toy.type));
        }
    }

    // The Toy Box's additions (docs/runtime/host/toybox_ux.md section 9): seats, ownership and the tidy, recents, trash, duplicate,
    // reset, backups kept, import, views, wheel, sections.
    void TestManagement()
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        const Game* ssa = catalogue.FindGame("ssa");
        CHECK(ssa != nullptr && ssa->seats.size() == 4 && ssa->seats[0].id == "p1" && ssa->seats[0].player == 1);
        CHECK(ssa != nullptr && ssa->seats[2].id == "item" && ssa->seats[2].accepts.front() == Category::MagicItem);
        CHECK(catalogue.FindGame("trapteam")->seats.size() == 5 &&
              catalogue.FindGame("superchargers")->seats[1].id == "vehicle1");
        // Trap Team's own tables (Init_Setup.bld, tools/trapteam_catalogue.py): 46 villains with their element; a trap's
        // shapes are variants 0x3000 + the shape number; the plain figure's portrait is the newest year's.
        const Game* trap = catalogue.FindGame("trapteam");
        CHECK(trap->villains.size() == 46 && trap->villains[0].id == 1001 && trap->villains[0].name == "Chompy Mage" &&
              trap->villains[0].element == Element::Life && trap->villains[8].name == "The Gulper" &&
              trap->villains[8].element == Element::Water && trap->villains[9].element == Element::None);
        CHECK(trap->portraits.at(450u << 16) == "450_12288_gusto" &&
              trap->portraits.at(474u << 16 | 0x3403) == "474_13315_bushwhack_legendary");
        const Toy* magicTrap = catalogue.Find(210);
        CHECK(magicTrap != nullptr && magicTrap->variants.size() == 6 && magicTrap->variants.back().id == 0x3015);

        // A clean folder for this test.
        for (const Figure& f : List())
            SDL_RemovePath(f.path.c_str());
        CHECK(CreateMissing({ 0, 1, 14 }) == 3);
        std::string mine = Create(16), mineToo = Create(14);
        CHECK(!mine.empty() && mineToo.find("014 Gill Grunt (2).sky") != std::string::npos);
        std::vector<std::string> starters = UntouchedStarters();
        CHECK(starters.size() == 3);
        Figure figure;
        CHECK(Read(mine, figure) && figure.origin == "created" && !UntouchedStarter(figure));
        // A starter the player marked as a favourite is theirs.
        SetFavourite(PathOf("001 Sonic Boom.sky"), true);
        CHECK(UntouchedStarters().size() == 2);
        CHECK(!TidyDone() && Tidy() == 2 && TidyDone() && List().size() == 3);
        std::vector<TrashEntry> trash = Trash();
        CHECK(trash.size() == 2 && trash[0].reason == "tidy");
        std::string back = Undelete(trash[0].id);
        CHECK(!back.empty() && List().size() == 4 && Trash().size() == 1);
        CHECK(PurgeTrash(30) == 0 && PurgeTrash(-1) == 1 && Trash().empty());

        // Delete keeps the metadata in the trash and puts it back.
        SetLabel(mine, "Léa's");
        CHECK(Delete(mine) && !Read(mine, figure) && Trash().size() == 1);
        std::string again = Undelete(Trash()[0].id);
        CHECK(again == mine && Read(mine, figure) && figure.label == "Léa's" && figure.origin == "created");

        // Recents per game.
        Touch(mine, "ssa");
        SDL_Delay(1100);
        Touch(mineToo, "ssa");
        Touch(mineToo, "ssa");
        Touch(PathOf("001 Sonic Boom.sky"), "giants");
        std::vector<std::string> recent = Recent("ssa", 8);
        CHECK(recent.size() == 2 && recent[0] == mineToo && recent[1] == mine);
        CHECK(Read(mineToo, figure) && figure.LastUsedIn("ssa") != "" && figure.uses.size() == 1 &&
              figure.uses[0].uses == 2);

        // Stats writes are backed up first; at most 10 backups are kept.
        figures::FigureStats stats;
        stats.experience = 9000;
        stats.gold = 1234;
        for (int i = 0; i < 12; i++)
            CHECK(WriteStats(mine, stats));
        CHECK(Backups(mine).size() == 10);
        CHECK(Read(mine, figure) && figure.level == 6 && figure.stats.gold == 1234);

        // WriteStats clamps to the game's limits.
        stats.experience = 99999999;
        stats.gold = 65535;
        CHECK(WriteStats(mine, stats) && Read(mine, figure) && figure.stats.experience == 33000 &&
              figure.stats.gold == 65000);
        stats.experience = 9000;
        stats.gold = 1234;
        CHECK(WriteStats(mine, stats));

        // Duplicate: same progress, new serial; reset: blank again, serial kept.
        std::string copy = Duplicate(mine);
        Figure duplicate;
        CHECK(!copy.empty() && Read(copy, duplicate) && duplicate.stats.gold == 1234 && duplicate.level == 6);
        CHECK(duplicate.label == "Léa's (copy)" && duplicate.origin == "created" && duplicate.type == 16);
        std::string a = ReadText(mine).substr(0, 4), b = ReadText(copy).substr(0, 4);
        CHECK(a != b);
        CHECK(ResetToNew(copy) && Read(copy, duplicate) && duplicate.state == figures::AreaState::Blank);
        CHECK(ReadText(copy).substr(0, 4) == b);

        // Import: a folder with a copy of a dump, a new dump, an unknown toy and a non-dump.
        std::string from = g_scratch + "/import";
        SDL_CreateDirectory(from.c_str());
        std::string bytes = ReadText(mine);
        SDL_SaveFile((from + "/same.sky").c_str(), bytes.data(), bytes.size());
        FigureData other = figures::CreateFigure(3);
        SDL_SaveFile((from + "/other.bin").c_str(), other.data(), other.size());
        FigureData unknown = figures::CreateFigure(9999);
        SDL_SaveFile((from + "/mystery.dmp").c_str(), unknown.data(), unknown.size());
        SDL_SaveFile((from + "/notes.sky").c_str(), "hello", 5);
        ImportReport report = Import({ from });
        CHECK(report.added == 2 && report.duplicates == 1 && report.invalid == 1);
        CHECK(report.unknown.size() == 1 && report.unknown[0] == 9999);
        CHECK(Read(PathOf("other.bin"), figure) && figure.origin == "imported");
        CHECK(Import({ from }).added == 0);
        CHECK(ImportTag(other) == PathOf("other.bin"));
        FigureData real = figures::CreateFigure(20);
        std::string kept = ImportTag(real);
        CHECK(kept.find("(portal).sky") != std::string::npos && Read(kept, figure) && figure.origin == "portal");
        CHECK(Export({ mine, copy }, g_scratch + "/export") == 2);

        // Views and wheel places.
        View view = GetView("ssa", "game");
        CHECK(view == View());
        view.group = "series";
        view.foldForeign = false;
        CHECK(SetView("ssa", "game", view) && GetView("ssa", "game") == view && GetView("ssa", "launcher") == View());
        std::vector<WheelPlace> places = GetWheel("ssa", "p1");
        CHECK(places.size() == 8 && places[0].file.empty());
        places[2] = { "016 Spyro.sky", true };
        places[5] = { "014 Gill Grunt (2).sky", false };
        CHECK(SetWheel("ssa", "p1", places));
        places = GetWheel("ssa", "p1");
        CHECK(places[2].pinned && places[2].file == "016 Spyro.sky" && places[5].file.size() > 0 && !places[5].pinned);
        CHECK(GetView("ssa", "game") == view);

        // Sections: Smart is portal, recent, favourites, then elements; unknown and foreign toys at the end.
        const Toy* giantToy = nullptr;
        for (const Toy& toy : catalogue.Toys())
        {
            if (giantToy == nullptr && toy.category == Category::Giant)
                giantToy = &toy;
        }
        std::string giant = Create(giantToy->type); // SSA does not read Giants
        std::vector<Figure> list = List();
        // Smart is the shelf: every figure once, favourites first, then what the game took (newest first).
        std::vector<Section> sections = Group(list, GroupBy::Smart, OrderBy::Recent, "ssa");
        CHECK(sections.size() >= 3 && sections[0].kind == Section::Kind::Shelf);
        CHECK(sections[sections.size() - 2].kind == Section::Kind::Unknown &&
              sections.back().kind == Section::Kind::Foreign);
        CHECK(sections.back().items.size() == 1 && list[sections.back().items[0]].path == giant);
        {
            std::set<size_t> seen;
            size_t total = 0;
            for (const Section& section : sections)
            {
                total += section.items.size();
                seen.insert(section.items.begin(), section.items.end());
            }
            CHECK(total == list.size() && seen.size() == list.size()); // no figure twice, none left out
            const std::vector<size_t>& shelf = sections[0].items;
            size_t favourites = 0;
            while (favourites < shelf.size() && list[shelf[favourites]].favourite)
                favourites++;
            bool sorted = true;
            for (size_t i = favourites; i < shelf.size(); i++)
            {
                sorted = sorted && !list[shelf[i]].favourite;
                if (i + 1 < shelf.size())
                    sorted = sorted && list[shelf[i]].LastUsedIn("ssa") >= list[shelf[i + 1]].LastUsedIn("ssa");
            }
            CHECK(favourites > 0 && sorted);
        }
        // The level a card shows: the game's cap first, the figure's own level in brackets above it.
        {
            std::string high = Create(9), item = Create(205);
            Figure eruptor, shield;
            CHECK(Read(high, eruptor) && LevelText(eruptor, "ssa") == "New" && HasProgress(eruptor));
            figures::SetTotalExperience(eruptor.stats, figures::LevelExperience[figures::MaxLevelGiants - 1]);
            CHECK(WriteStats(high, eruptor.stats) && Read(high, eruptor) && eruptor.level == 15);
            CHECK(LevelText(eruptor, "ssa") == "Level 10 (15)" && LevelText(eruptor, "giants") == "Level 15");
            CHECK(LevelText(eruptor, "ssa", true) == "Niveau 10 (15)");
            // Swap Force's cap is 20 (its own table: 197500 = 33000 + 63500 + 101000): the same rule, a level 20 figure.
            figures::SetTotalExperience(eruptor.stats, figures::LevelExperience[figures::MaxLevelSwapForce - 1]);
            CHECK(WriteStats(high, eruptor.stats) && Read(high, eruptor) && eruptor.level == 20 &&
                  eruptor.stats.swapForceExperience == 101000);
            CHECK(LevelText(eruptor, "ssa") == "Level 10 (20)" && LevelText(eruptor, "giants") == "Level 15 (20)" &&
                  LevelText(eruptor, "swapforce") == "Level 20");
            CHECK(LevelText(eruptor, "swapforce", true) == "Niveau 20" &&
                  LevelText(eruptor, "giants", true) == "Niveau 15 (20)");
            figures::SetTotalExperience(eruptor.stats, figures::LevelExperience[figures::MaxLevelGiants - 1]);
            CHECK(WriteStats(high, eruptor.stats) && Read(high, eruptor) && eruptor.level == 15 &&
                  LevelText(eruptor, "swapforce") == "Level 15");
            CHECK(Read(item, shield) && !HasProgress(shield) && LevelText(shield, "ssa").empty());
            CHECK(Delete(high) && Delete(item));
            for (const TrashEntry& entry : Trash()) // leave the trash as it was
                if (entry.file == std::filesystem::path(high).filename().string() ||
                    entry.file == std::filesystem::path(item).filename().string())
                    DeleteForGood(entry.id);
        }
        // The plain Spyro and its copy sit together, the plain one... ordered by toy, then file.
        std::vector<Section> byName = Group(list, GroupBy::Name, OrderBy::Recent, "ssa");
        CHECK(!byName.empty() && byName[0].kind == Section::Kind::Letter);
        std::vector<Section> all = Group(list, GroupBy::Element, OrderBy::Level, "");
        CHECK(all.back().kind == Section::Kind::Unknown); // no game: nothing is foreign
    }
}

namespace
{
    using namespace collection;

    // S-03: a collection.json that does not load is kept and never replaced by a near-empty index.
    // The portal at a glance: the occupied seats with their tags, in the seats' order.
    // Swappers: a top and a bottom, two dumps linked in collection.json, shown as one card.
    void TestSwappers()
    {
        using namespace collection;
        for (const Figure& f : List())
            SDL_RemovePath(f.path.c_str());
        CHECK(MatchingHalf(2003) == 1003 && MatchingHalf(1003) == 2003 && MatchingHalf(14) == 0 &&
              MatchingHalf(2016) == 0);
        CHECK(CreateSwapper(14, 1003).top.empty() && CreateSwapper(1003, 2003).top.empty() && List().empty());

        SwapperPaths a = CreateSwapper(2003, 1003); // Doom Stone
        CHECK(!a.top.empty() && !a.bottom.empty());
        Figure top, bottom;
        CHECK(Read(a.top, top) && Read(a.bottom, bottom) && top.IsSwapTop() && bottom.IsSwapBottom());
        CHECK(top.partner == bottom.file && bottom.partner == top.file && top.origin == "created");
        CHECK(top.variant == StandardVariant(*top.toy) && bottom.variant == StandardVariant(*bottom.toy) &&
              top.variant == 0x2000); // the standard swapper: each half under its sold id
        std::vector<Figure> list = List({ "swapforce" });
        std::vector<Card> cards = Cards(list);
        CHECK(list.size() == 2 && cards.size() == 1 && cards[0].Swapper() && cards[0].first->file == top.file);
        CHECK(cards[0].second->file == bottom.file && cards[0].Halves().size() == 2);
        CHECK(CardName(cards[0]) == "Doom Stone" && CardLevelText(cards[0], "swapforce") == "New");
        CHECK(CardLevelText(cards[0], "swapforce", true) == "Nouveau");
        // Either half finds the card, and the shelf shows it once, as its top.
        list = List({ "swapforce", -1, -1, -1, false, "(bottom)" });
        CHECK(list.size() == 2 && Cards(list).size() == 1);
        Card ofBottom = CardOf(list, list[0].IsSwapBottom() ? 0 : 1);
        CHECK(ofBottom.first->file == top.file && ofBottom.second->file == bottom.file);
        std::vector<Section> sections = Group(list, GroupBy::Smart, OrderBy::Recent, "swapforce");
        CHECK(sections.size() == 1 && sections[0].items.size() == 1 && list[sections[0].items[0]].file == top.file);
        sections = Group(list, GroupBy::Element, OrderBy::Recent, "swapforce");
        CHECK(sections.size() == 1 && sections[0].items.size() == 1);
        sections =
            Group(list, GroupBy::Smart, OrderBy::Recent, "ssa"); // Spyro's Adventure does not read them: still one card
        CHECK(sections.size() == 1 && sections[0].kind == Section::Kind::Foreign && sections[0].items.size() == 1);

        // Rename keeps the link; a half without the link (an unrelated dump) is a card of its own.
        std::string error;
        CHECK(Rename(a.top, "Mine top", &error) && Read(PathOf("Mine top.sky"), top) && top.partner == bottom.file);
        CHECK(Read(a.bottom, bottom) && bottom.partner == "Mine top.sky" && Cards(List({ "swapforce" })).size() == 1);
        a.top = PathOf("Mine top.sky");

        // Duplicate copies both halves and links the copies.
        std::string copyTop = Duplicate(a.top, &error);
        CHECK(!copyTop.empty() && List({ "swapforce" }).size() == 4 && Cards(List({ "swapforce" })).size() == 2);
        Figure copy, copyBottom;
        CHECK(Read(copyTop, copy) && !copy.partner.empty() && Read(PathOf(copy.partner), copyBottom) &&
              copyBottom.partner == copy.file);
        CHECK(Read(a.top, top) && top.partner == bottom.file); // the original is untouched
        for (const Figure* f : { &copy, &copyBottom })
            CHECK(Delete(f->path));
        for (const TrashEntry& entry : Trash())
            DeleteForGood(entry.id);

        // Delete: the other half is left a card of its own; Undelete links them again.
        CHECK(Delete(a.top) && Read(a.bottom, bottom) && bottom.partner.empty() &&
              Cards(List({ "swapforce" })).size() == 1);
        std::string back = Undelete(Trash()[0].id);
        CHECK(back == a.top && Read(a.bottom, bottom) && bottom.partner == "Mine top.sky" && Read(back, top) &&
              top.partner == bottom.file);

        // Unpair, Pair, and what Pair refuses.
        CHECK(Unpair(a.top) && Read(a.top, top) && top.partner.empty() && Read(a.bottom, bottom) &&
              bottom.partner.empty());
        CHECK(Cards(List({ "swapforce" })).size() == 2 && Unpair(a.top));
        CHECK(Pair(a.bottom, a.top) && Read(a.top, top) && top.partner == bottom.file);
        std::string other = Create(2005); // Fire Kraken top
        CHECK(!Pair(a.top, other, &error) && !error.empty() && !Pair(a.top, PathOf("none.sky")));
        std::string gill = Create(14);
        CHECK(!gill.empty() && !Pair(a.top, gill) && Delete(gill));

        // Change the bottom: the card keeps its top and takes another bottom. A bottom that was in another swapper
        // gives that swapper this card's old bottom, so no card disappears.
        SwapperPaths b = CreateSwapper(2005, 1005); // Fire Kraken
        CHECK(ChangeHalf(a.top, b.bottom, &error));
        Read(a.top, top);
        Read(a.bottom, bottom);
        Figure topB, bottomB;
        Read(b.top, topB);
        Read(b.bottom, bottomB);
        CHECK(top.partner == bottomB.file && bottomB.partner == top.file && topB.partner == bottom.file &&
              bottom.partner == topB.file);
        list = List({ "swapforce" });
        cards = Cards(list);
        CHECK(
            cards.size() == 3 &&
            CardName(cards[0]) == "Doom Kraken"); // Doom Stone top on Fire Kraken legs, plus the loose Fire Kraken top
        CHECK(CardName(CardOf(list, 0)) == "Doom Kraken");
        // SwapperName examples
        CHECK(SwapperName("Nitro Magna Charge", "Boom Jet") == "Nitro Magna Jet");
        CHECK(SwapperName("Wash Buckler", "Blast Zone") == "Wash Zone");
        CHECK(SwapperName("Doom Stone", "Fire Kraken") == "Doom Kraken");
        CHECK(SwapperName("Legendary Free Ranger", "Rattle Shake") == "Legendary Free Shake");
        CHECK(SwapperName("Zap", "Boom Jet") == "Zap Jet");
        // To a bottom that has no swapper: the old bottom is left alone, a card of its own.
        std::string loose = Create(1000); // Boom Jet bottom
        CHECK(ChangeHalf(a.top, loose, &error) && Read(a.top, top) && top.partner == "1000 Boom Jet (bottom).sky");
        CHECK(Read(b.bottom, bottomB) && bottomB.partner.empty());
        // Change the top, from the bottom's side; the wrong category is refused.
        CHECK(ChangeHalf(loose, b.top) && Read(b.top, topB) && topB.partner == "1000 Boom Jet (bottom).sky");
        CHECK(Read(a.top, top) && Read(a.bottom, bottom) && top.partner == bottom.file &&
              bottom.partner == top.file); // the old swapper is whole again
        CHECK(!ChangeHalf(loose, a.bottom));

        // A swapper is busy when either half is (a lock of another live process); nothing is changed meanwhile.
        std::string foreign = R"({"game": "ssa", "pid": )" + LivePid + R"(, "since": "2026-10-24T10:00:00Z"})";
        SDL_SaveFile((loose + ".lock").c_str(), foreign.data(), foreign.size());
        list = List({ "swapforce" });
        bool seen = false;
        for (const Card& card : Cards(list))
            seen = seen ||
                   (card.first->file == topB.file && card.Busy() && card.second->file == "1000 Boom Jet (bottom).sky");
        CHECK(seen);
        CHECK(!Unpair(b.top, &error) && error.find("in use") != std::string::npos && !ChangeHalf(b.top, a.bottom) &&
              !Pair(b.top, a.bottom));
        CHECK(Read(b.top, topB) && topB.partner == "1000 Boom Jet (bottom).sky");
        BreakLock(loose);

        // A version for the top alone (the Toy Box's Add): the bottom of the same version when the catalogue lists
        // one, else the standard bottom.
        SwapperPaths nitro = CreateSwapper(2014, 1014, 0x2402); // Nitro Freeze Blade
        CHECK(Read(nitro.top, top) && Read(nitro.bottom, bottom) && top.variant == 0x2402 && bottom.variant == 0x2402);
        SwapperPaths unlisted = CreateSwapper(2014, 1014, 0x2403); // no Legendary Freeze Blade bottom
        CHECK(Read(unlisted.top, top) && Read(unlisted.bottom, bottom) && top.variant == 0x2403 &&
              bottom.variant == 0x2000);
        for (const std::string& path : { nitro.top, nitro.bottom, unlisted.top, unlisted.bottom })
            CHECK(Delete(path));

        // Swap halves' Confirm (ApplySwap): the pair it opened on, then the two halves picked.
        {
            const auto partnerOf = [](const std::string& path) {
                Figure figure;
                return Read(path, figure) ? figure.partner : std::string("?");
            };
            const auto file = [](const std::string& path) { return std::filesystem::path(path).filename().string(); };
            SwapperPaths c = CreateSwapper(2005, 1005), d = CreateSwapper(2006, 1006);
            // Nothing changed: nothing written.
            CHECK(ApplySwap(c.top, c.bottom, { c.top }, { c.bottom }, &error) == c.top &&
                  partnerOf(c.top) == file(c.bottom));
            // One half new: the card keeps its top and takes a new bottom (the standard one); the old bottom is left on
            // its own.
            CHECK(
                ApplySwap(c.top, c.bottom, { c.top }, { "", 1007, 0 }, &error) == c.top && partnerOf(c.bottom).empty());
            const std::string made = PathOf(partnerOf(c.top));
            Figure madeBottom;
            CHECK(Read(made, madeBottom) && madeBottom.type == 1007 &&
                  madeBottom.variant == StandardVariant(*Catalogue::Get().Find(1007)));
            // One half taken from another swapper: that one gets the old half.
            CHECK(ApplySwap(c.top, made, { c.top }, { d.bottom }, &error) == c.top &&
                  partnerOf(c.top) == file(d.bottom) && partnerOf(d.top) == file(made));
            // Both changed: a new swapper; the old one stays whole, the donor keeps its other half on its own.
            CHECK(ApplySwap(c.top, d.bottom, { d.top }, { c.bottom }, &error) == d.top &&
                  partnerOf(d.top) == file(c.bottom) && partnerOf(c.top) == file(d.bottom) && partnerOf(made).empty());
            // Both new: a new swapper in the versions picked.
            const std::string fresh = ApplySwap(c.top, d.bottom, { "", 2010, 0x2402 }, { "", 1014, 0x2402 }, &error);
            Figure freshTop, freshBottom;
            CHECK(!fresh.empty() && Read(fresh, freshTop) && freshTop.type == 2010 && freshTop.variant == 0x2402 &&
                  Read(PathOf(freshTop.partner), freshBottom) && freshBottom.type == 1014 &&
                  freshBottom.variant == 0x2402 && partnerOf(c.top) == file(d.bottom));
            // Refused (two bottoms): the half made for it goes to the trash, nothing stray is left.
            const size_t trashed = Trash().size(), listed = List().size();
            error.clear();
            CHECK(ApplySwap("", "", { made }, { "", 1003, 0 }, &error).empty() && !error.empty() &&
                  Trash().size() == trashed + 1 && List().size() == listed);
            for (const std::string& path : { c.top, c.bottom, d.top, d.bottom, made, fresh, PathOf(freshTop.partner) })
                CHECK(Delete(path));
        }
        for (const TrashEntry& entry : Trash())
            DeleteForGood(entry.id);
    }

    void TestPortalOverview()
    {
        const Game* ssa = Catalogue::Get().FindGame("ssa");
        const Game* trap = Catalogue::Get().FindGame("trapteam");
        CHECK(ssa != nullptr && trap != nullptr);
        if (ssa == nullptr || trap == nullptr)
            return;
        CHECK(ssa->seats.size() == 4 && SeatTag(ssa->seats[0]) == "P1" && SeatTag(ssa->seats[1]) == "P2");
        CHECK(SeatTag(ssa->seats[2]) == "Item" && SeatTag(ssa->seats[3]) == "Adventure");
        CHECK(SeatName(ssa->seats[0]) == "Player 1" && SeatName(ssa->seats[2]) == "Magic item");
        CHECK(SeatTag(ssa->seats[0], true) == "J1" && SeatName(ssa->seats[1], true) == "Joueur 2" &&
              SeatName(ssa->seats[2], true) == "Objet magique");
        CHECK(SeatTag(trap->seats[2]) == "Trap");

        // Nothing on the portal.
        CHECK(PortalOverview(*ssa, { "", "", "", "" }, {}).empty());
        CHECK(PortalOverview(*ssa, {}, {}).empty());
        CHECK(PortalOverviewLine({}, "Empty") == "Empty");

        // P1 and the adventure pack: the items keep the seats' order, whatever the slots.
        std::vector<PortalEntry> entries = PortalOverview(*ssa, { "/c/014 Gill Grunt.sky", "", "", "/c/300 Pack.sky" },
            { "Gill Grunt", "", "", "" }, { 5, -1, -1, 2 });
        CHECK(entries.size() == 2);
        if (entries.size() == 2)
        {
            CHECK(entries[0].seat == 0 && entries[0].slot == 5 && entries[0].tag == "P1" &&
                  entries[0].name == "Gill Grunt");
            CHECK(entries[1].seat == 3 && entries[1].slot == 2 && entries[1].tag == "Adventure" &&
                  entries[1].seatName == "Adventure");
            CHECK(entries[1].name == "300 Pack.sky"); // no name given: the file's
        }
        CHECK(PortalOverviewLine(entries, "Empty") == "P1 Gill Grunt \xC2\xB7 Adventure 300 Pack.sky");
        // Short vectors and a missing slot list: free seats, slot -1.
        entries = PortalOverview(*ssa, { "", "x.sky" }, { "", "Spyro" });
        CHECK(entries.size() == 1 && entries[0].tag == "P2" && entries[0].slot == -1);
        CHECK(PortalOverview(*ssa, { "", "", "", "", "past-the-seats.sky" }, {}).empty());
    }

    // A swapper's picture: its two halves drawn in place on one frame and joined (icons.h), on synthetic images, then through
    // the catalogue's "halves" with the files in a scratch portraits folder.
    void TestSwapperPicture()
    {
        using namespace collection;
        // A picture of `w` x `h` with an opaque rectangle (colour `rgb`) at (x, y) of size rw x rh; the rest transparent.
        auto make = [](int w, int h, int x, int y, int rw, int rh, uint32_t rgb) {
            Image image{ w, h, std::vector<uint32_t>(size_t(w) * h, 0) };
            for (int j = y; j < y + rh; j++)
                for (int i = x; i < x + rw; i++)
                    image.rgba[size_t(j) * w + i] = 0xFF000000u | rgb;
            return image;
        };
        // The crop: the bounding box of the visible pixels; a faint haze (alpha 3) does not count; nothing visible: unchanged.
        Image padded = make(40, 30, 10, 12, 8, 6, 0x0000FF);
        padded.rgba[0] = 0x03FFFFFFu;
        Image cut = CropToVisible(padded);
        CHECK(cut.width == 8 && cut.height == 6 && cut.rgba.size() == 48 && cut.rgba[0] == 0xFF0000FFu &&
              cut.rgba[47] == 0xFF0000FFu);
        Image empty{ 5, 4, std::vector<uint32_t>(20, 0) };
        CHECK(CropToVisible(empty).width == 5 && CropToVisible(empty).height == 4);

        // The join: same-size frames, the top over the bottom where they overlap, the union box.
        Image top = make(64, 64, 10, 8, 20, 20, 0x0000FF),
              bottom = make(64, 64, 20, 20, 20, 20, 0x00FF00); // overlap (20..30, 20..28)
        Image joined = JoinHalves(top, bottom);
        CHECK(joined.width == 30 && joined.height == 32 && joined.rgba.size() == 960); // (10..40) x (8..40)
        CHECK(joined.rgba[0] == 0xFF0000FFu); // the top's corner (10, 8)
        CHECK(joined.rgba[size_t(12) * 30 + 10] == 0xFF0000FFu); // (20, 20): the top over the bottom
        CHECK(joined.rgba[size_t(31) * 30 + 29] == 0xFF00FF00u); // (39, 39): the bottom alone
        CHECK(joined.rgba[size_t(31) * 30 + 0] == 0u); // (10, 39): neither
        // A half with nothing visible: no picture (the caller falls back to the inset).
        CHECK(JoinHalves(top, empty).Empty() && JoinHalves(empty, bottom).Empty());
        // A narrow top over a wide bottom keeps its own width: no rescale of either half.
        Image narrow = JoinHalves(make(64, 64, 28, 0, 8, 30, 0xFF0000), make(64, 64, 8, 30, 48, 10, 0x00FF00));
        CHECK(narrow.width == 48 && narrow.height == 40 && narrow.rgba[size_t(0) * 48 + 20] == 0xFFFF0000u &&
              narrow.rgba[size_t(0) * 48 + 19] == 0u);
        // A bottom frame at half size lands where a full-size one would (+-1 px): 32 x 32 with a 10 x 8 block at (10, 15)
        // is 64 x 64 with 20 x 16 at (20, 30).
        Image half = JoinHalves(make(64, 64, 20, 0, 20, 30, 0xFF0000), make(32, 32, 10, 15, 10, 8, 0x00FF00));
        CHECK(half.width >= 20 && half.width <= 22 && half.height >= 46 &&
              half.height <= 47); // +-1 px: the bilinear edge of the grown frame
        CHECK(half.rgba[size_t(5) * half.width + 10] == 0xFFFF0000u); // the top, row 5
        CHECK(
            half.rgba[size_t(half.height - 3) * half.width + half.width / 2] == 0xFF00FF00u); // the bottom's last rows
        CHECK((half.rgba[size_t(29) * half.width + half.width / 2] >> 24) == 255); // no gap at the waist

        // Through the catalogue: Blast Zone's halves (2004 and 1004) in the scratch portraits folder.
        const Toy* blastTop = Catalogue::Get().Find(2004);
        const Toy* blastBottom = Catalogue::Get().Find(1004);
        CHECK(blastTop != nullptr && blastBottom != nullptr);
        if (blastTop == nullptr || blastBottom == nullptr)
            return;
        CHECK(HalfPicturePath(*blastTop, 0x2000).empty() &&
              SwapperPicture(*blastTop, 0, *blastBottom, 0).Empty()); // no file yet
        std::string folder = g_scratch + "/portraits/artworks";
        SDL_CreateDirectory((g_scratch + "/portraits").c_str());
        SDL_CreateDirectory(folder.c_str());
        CHECK(SavePng(make(64, 64, 8, 4, 48, 24, 0x2040FF), folder + "/fireknightbody_wii_material.png"));
        CHECK(SavePng(make(64, 64, 16, 30, 32, 20, 0x40FF20), folder + "/fireknightlegs_wii_material.png"));
        CHECK(HalfPicturePath(*blastTop, 0x2000) ==
              folder + "/fireknightbody_wii_material.png"); // the base version: the plain toy's
        CHECK(HalfPicturePath(*blastBottom, 0) == folder + "/fireknightlegs_wii_material.png");
        Image blast = SwapperPicture(*blastTop, 0x2000, *blastBottom, 0);
        CHECK(blast.width == 48 &&
              blast.height ==
                  46); // frames of 64: the top (8..56, 4..28) and the legs (16..48, 30..50): box 8..56 x 4..50
        // Dark Blast Zone has pictures of its own, not on the disc folder yet: its halves fall back to the plain toy's.
        CHECK(HalfPicturePath(*blastTop, 0x2402) == folder + "/fireknightbody_wii_material.png");
        CHECK(SavePng(make(64, 64, 0, 0, 10, 10, 0xFF0000), folder + "/darkblasttop_wii_material.png"));
        CHECK(HalfPicturePath(*blastTop, 0x2402) == folder + "/darkblasttop_wii_material.png");
        // A toy that is not a swapper half has none.
        CHECK(Catalogue::Get().Find(0) != nullptr && HalfPicturePath(*Catalogue::Get().Find(0), 0).empty());
    }

    // Synthetic, separate per-game caches: the figure's original game first, the newest with the "newest" choice; viewing
    // a game or changing icon size never picks another game's art.
    // The cards' corner icons: the viewed game's own, else the newest game's that has one; nothing without a disc.
    void TestCornerIcons()
    {
        const std::string data = g_scratch + "/corner-icons";
        const char* current = getenv("ARKEYAN_DATA"); // NOLINT(concurrency-mt-unsafe)
        const std::string oldData = current != nullptr ? current : "";
        const std::string oldPortraits = arkeyanenv::Get("ARKEYAN_PORTRAITS");
        SetVariable("ARKEYAN_DATA", data);
        UnsetVariable("ARKEYAN_PORTRAITS");
        ForgetPictureFolders();
        const Catalogue& catalogue = Catalogue::Get();
        const Toy* eruptor = catalogue.Find(9);
        const Toy* crusher = catalogue.Find(102);
        const Toy* bottom = catalogue.Find(1004);
        CHECK(eruptor != nullptr && crusher != nullptr && bottom != nullptr && !bottom->swapType.empty());
        if (eruptor == nullptr || crusher == nullptr || bottom == nullptr)
            return;
        auto write = [&](const char* game, const std::string& key) {
            std::filesystem::path file = datadir::Game(game) / "portraits" / "icons" / (key + ".png");
            std::filesystem::create_directories(file.parent_path());
            CHECK(SavePng({ 8, 8, std::vector<uint32_t>(64, 0xFF0000FFu) }, datadir::Text(file)));
            return file;
        };
        auto same = [](const std::string& a, const std::filesystem::path& b) {
            return std::filesystem::path(a).lexically_normal() == b.lexically_normal();
        };
        CHECK(ElementIconPath("giants", Element::Fire).empty() && TypeIconPath("giants", *crusher).empty());
        std::filesystem::path giantsFire = write("giants", "element_fire"),
                              trapFire = write("trapteam", "element_fire");
        CHECK(same(ElementIconPath("giants", Element::Fire), giantsFire) &&
              same(ElementIconPath("swapforce", Element::Fire), trapFire) &&
              same(ElementIconPath("", Element::Fire), trapFire) && ElementIconPath("giants", Element::Water).empty() &&
              ElementIconPath("giants", Element::None).empty());
        CHECK(TypeIconPath("giants", *crusher).empty() && TypeIconPath("giants", *eruptor).empty());
        std::filesystem::path giant = write("giants", "type_giant");
        CHECK(same(TypeIconPath("trapteam", *crusher), giant) && TypeIconPath("giants", *eruptor).empty());
        CHECK(TypeIconPath("swapforce", *bottom).empty());
        std::filesystem::path swap = write("swapforce", "swap_" + bottom->swapType);
        CHECK(same(TypeIconPath("ssa", *bottom), swap));
        // A battle class (a Sensei's, a made crystal's): Imaginators' icons, by class.
        CHECK(ClassIconPath("imaginators", 4).empty() && ClassIconPath("imaginators", 0).empty());
        std::filesystem::path ninja = write("imaginators", "class_ninja");
        CHECK(same(ClassIconPath("giants", 4), ninja) && ClassIconPath("giants", 11).empty());
        // A vehicle's ride: SuperChargers' icons.
        const Toy* car = catalogue.Find(3227);
        const Toy* fiesta = catalogue.Find(3400);
        const Toy* pen = catalogue.Find(601);
        CHECK(car != nullptr && car->ride == "land" && fiesta != nullptr && fiesta->ride == "land" && pen != nullptr &&
              pen->battleClass == 5);
        if (car == nullptr || fiesta == nullptr || pen == nullptr)
            return;
        CHECK(TypeIconPath("superchargers", *car).empty());
        std::filesystem::path land = write("superchargers", "ride_land");
        CHECK(same(TypeIconPath("trapteam", *car), land) && same(TypeIconPath("superchargers", *fiesta), land));
        // A Sensei: its class.
        CHECK(TypeIconPath("imaginators", *pen).empty());
        std::filesystem::path brawler = write("imaginators", "class_brawler");
        CHECK(same(TypeIconPath("imaginators", *pen), brawler));
        // The item families' marks and a trophy's own.
        const Toy* item = nullptr;
        for (const Toy& toy : catalogue.Toys())
            if (toy.category == Category::MagicItem && item == nullptr)
                item = &toy;
        const Toy* trophy = catalogue.Find(3500);
        CHECK(item != nullptr && trophy != nullptr && trophy->elementIcon == "trophy_sky");
        if (item != nullptr && trophy != nullptr)
        {
            CHECK(ElementIconPath("giants", *item).empty());
            std::filesystem::path mark = write("giants", "element_magicitem"),
                                  cup = write("superchargers", "element_trophy_sky");
            CHECK(same(ElementIconPath("ssa", *item), mark) && same(ElementIconPath("ssa", *trophy), cup));
        }
        // A Trap Master: the T.
        const Toy* master = catalogue.Find(450);
        CHECK(master != nullptr && master->category == Category::TrapMaster);
        if (master != nullptr)
        {
            CHECK(TypeIconPath("trapteam", *master).empty());
            std::filesystem::path t = write("trapteam", "type_trapmaster");
            CHECK(same(TypeIconPath("giants", *master), t));
        }
        // Kaos: his own element and class icons.
        const Toy* kaos = catalogue.Find(627);
        CHECK(kaos != nullptr);
        if (kaos != nullptr)
        {
            std::filesystem::path element = write("imaginators", "element_kaos"),
                                  kind = write("imaginators", "class_kaos");
            CHECK(same(ElementIconPath("ssa", *kaos), element) && same(TypeIconPath("ssa", *kaos), kind) &&
                  ElementIconPath("ssa", *pen).empty());
        }
        std::filesystem::remove_all(data);
        ForgetPictureFolders();
        SetVariable("ARKEYAN_PORTRAITS", oldPortraits);
        if (oldData.empty())
            UnsetVariable("ARKEYAN_DATA");
        else
            SetVariable("ARKEYAN_DATA", oldData);
    }

    void TestPictureRule()
    {
        const std::string data = g_scratch + "/picture-rule";
        const char* current = getenv("ARKEYAN_DATA"); // NOLINT(concurrency-mt-unsafe)
        const std::string oldData = current != nullptr ? current : "";
        const std::string oldPortraits = arkeyanenv::Get("ARKEYAN_PORTRAITS");
        SetVariable("ARKEYAN_DATA", data);
        UnsetVariable("ARKEYAN_PORTRAITS");
        UnsetVariable("SSA_PORTRAITS");
        const Catalogue& catalogue = Catalogue::Get();
        const Toy* eruptor = catalogue.Find(9);
        const Toy* top = catalogue.Find(2004);
        const Toy* bottom = catalogue.Find(1004);
        CHECK(eruptor != nullptr && top != nullptr && bottom != nullptr);
        if (eruptor == nullptr || top == nullptr || bottom == nullptr)
            return;
        const Game& giants = *catalogue.FindGame("giants");
        const Game& swap = *catalogue.FindGame("swapforce");
        const Game& trap = *catalogue.FindGame("trapteam");
        auto path = [&](const Game& game, const std::string& name) {
            // Preferred separators, as the library builds its paths ("artworks/x" is "artworks\\x" on Windows).
            return datadir::Text((datadir::Game(game.id) / "portraits" / (name + ".png")).make_preferred());
        };
        auto write = [&](const Game& game, const std::string& name, uint32_t color) {
            std::string file = path(game, name);
            std::filesystem::create_directories(std::filesystem::path(file).parent_path());
            CHECK(SavePng({ 8, 8, std::vector<uint32_t>(64, color) }, file));
            return file;
        };
        const uint32_t key = uint32_t(eruptor->type) << 16;
        std::string oldest = write(*catalogue.FindGame("ssa"), "toy_eruptor_hud", 0xFF0000FFu);
        std::string newer = write(giants, giants.portraits.at(key), 0xFF00FF00u);
        std::string oldArtwork = write(giants, "artworks/" + giants.artworks.at(key), 0xFF00FF00u);
        std::string newest = write(trap, trap.portraits.at(key), 0xFFFF0000u);
        // Compared as paths: on Windows the library joins with '\\' what the test joined with '/' ("artworks/...").
        auto same = [](const std::string& a, const std::string& b) {
            return std::filesystem::path(a).lexically_normal() == std::filesystem::path(b).lexically_normal();
        };
        auto allViews = [&](const Toy& toy, uint16_t variant, const std::string& portrait, const std::string& best) {
            for (const char* viewed : { "ssa", "giants", "swapforce", "trapteam", "", "unknown" })
            {
                CHECK(same(PortraitPath(viewed, toy, variant, false), portrait));
                CHECK(same(PortraitPath(viewed, toy, variant, true), portrait));
                CHECK(same(BestPicturePath(viewed, toy, variant), best));
            }
        };
        auto icons = [&](const std::string& expected, uint32_t color) {
            CHECK(same(DiscImagePath(*eruptor), expected));
            for (int size : { 32, 128, 256 })
            {
                bool fromDisc = false;
                Image icon = Icon(eruptor, VariantKind::Base, size, &fromDisc);
                CHECK(fromDisc && icon.width == size && icon.height == size && icon.rgba[size * size / 2] == color);
            }
        };
        allViews(*eruptor, 0, oldest, oldest); // Eruptor came with Spyro's Adventure
        icons(oldest, 0xFF0000FFu);
        CHECK(SetPicturesDefault(PicturesNewest));
        allViews(*eruptor, 0, newest, newest); // a newer portrait beats older large artwork
        icons(newest, 0xFFFF0000u);
        CHECK(SetPicturesDefault(PicturesOrigin));
        // A variant's own portrait from its original game (LightCore Eruptor: Giants) beats any plain portrait or
        // artwork, at every size and in every view; a later game's comes after it.
        std::string variant = write(giants, giants.portraits.at(key | 0x1206), 0xFF00FFFFu);
        allViews(*eruptor, 0x1206, variant, variant);
        CHECK(VariantFor(*eruptor, VariantKind::LightCore) == 0x1206);
        bool fromDisc = false;
        CHECK(!Icon(eruptor, VariantKind::LightCore, 64, &fromDisc).Empty() && fromDisc);
        std::string latestVariant = write(trap, trap.portraits.at(key | 0x1206), 0xFFFFFF00u);
        allViews(*eruptor, 0x1206, variant, variant);
        CHECK(SetPicturesDefault(PicturesNewest));
        allViews(*eruptor, 0x1206, latestVariant, latestVariant);
        CHECK(SetPicturesDefault(PicturesOrigin));
        std::filesystem::remove(variant);
        allViews(*eruptor, 0x1206, latestVariant, latestVariant); // the only variant art: a later game's
        std::filesystem::remove(latestVariant);
        std::string variantArtwork = write(giants, "artworks/" + giants.artworks.at(key | 0x1206), 0xFF00FFFFu);
        allViews(*eruptor, 0x1206, variantArtwork, variantArtwork); // artwork alone still identifies the variant
        std::filesystem::remove(variantArtwork);
        allViews(*eruptor, 0x1206, newer, oldArtwork); // no variant art anywhere: its original game's plain art
        std::filesystem::remove(newest);
        allViews(*eruptor, 0, oldest, oldest);
        CHECK(SetPicturesDefault("giants"));
        allViews(*eruptor, 0, newer, oldArtwork);
        CHECK(SetPicturesDefault(PicturesOrigin));
        std::filesystem::remove(newer);
        std::filesystem::remove(oldArtwork);
        allViews(*eruptor, 0, oldest, oldest);
        std::filesystem::remove(oldest);
        allViews(*eruptor, 0, "", "");
        Image generated = Portrait("ssa", eruptor, VariantKind::Base, 64, 0, &fromDisc);
        CHECK(!fromDisc && !generated.Empty() &&
              std::any_of(generated.rgba.begin(), generated.rgba.end(), [](uint32_t pixel) { return pixel >> 24; }));

        // Every incomplete swapper keeps two visible icons; only two genuine half files may be joined at the waist.
        const uint32_t topKey = uint32_t(top->type) << 16, bottomKey = uint32_t(bottom->type) << 16;
        std::string topHalf = write(swap, "artworks/" + swap.halves.at(topKey), 0xFF0000FFu);
        std::string bottomHalf = write(swap, "artworks/" + swap.halves.at(bottomKey), 0xFF00FF00u);
        CHECK(same(HalfPicturePath(*top), topHalf) && same(HalfPicturePath(*bottom), bottomHalf));
        CHECK(!SwapperPicture(*top, 0, *bottom, 0).Empty());
        allViews(*top, 0, topHalf, topHalf);
        allViews(*bottom, 0, bottomHalf, bottomHalf);
        std::string darkWhole = write(swap, swap.portraits.at(topKey | 0x2402), 0xFF00FFFFu);
        allViews(*top, 0x2402, darkWhole, darkWhole); // dedicated variant art before a plain half image
        CHECK(same(HalfPicturePath(*top, 0x2402), darkWhole));
        CHECK(SwapperPicture(*top, 0x2402, *bottom, 0x2402).Empty()); // show dedicated variant art instead
        std::filesystem::remove(darkWhole);
        std::string whole = write(trap, trap.portraits.at(topKey), 0xFFFF0000u);
        std::filesystem::remove(bottomHalf); // top only: bottom uses the matching whole figure, from Trap Team
        CHECK(same(HalfPicturePath(*top), topHalf) && same(HalfPicturePath(*bottom), whole));
        allViews(*bottom, 0, whole, whole);
        CHECK(SwapperPicture(*top, 0, *bottom, 0).Empty());
        bottomHalf = write(swap, "artworks/" + swap.halves.at(bottomKey), 0xFF00FF00u);
        std::filesystem::remove(topHalf); // bottom only
        CHECK(same(HalfPicturePath(*top), whole) && same(HalfPicturePath(*bottom), bottomHalf));
        CHECK(SwapperPicture(*top, 0, *bottom, 0).Empty());
        std::filesystem::remove(bottomHalf); // neither half, but whole-figure art remains
        CHECK(same(HalfPicturePath(*top), whole) && same(HalfPicturePath(*bottom), whole));
        CHECK(SwapperPicture(*top, 0, *bottom, 0).Empty());
        std::filesystem::remove(whole); // neither half nor whole: both generated icons have visible pixels
        for (const Toy* half : { top, bottom })
        {
            CHECK(HalfPicturePath(*half).empty());
            Image icon = Portrait("trapteam", half, VariantKind::Base, 64, 0, &fromDisc);
            CHECK(!fromDisc && !icon.Empty() &&
                  std::any_of(icon.rgba.begin(), icon.rgba.end(), [](uint32_t pixel) { return pixel >> 24; }));
        }
        // With only one half file and no whole figure, the other half still gets its generated icon.
        for (const Toy* present : { top, bottom })
        {
            const Toy* missing = present == top ? bottom : top;
            std::string own = write(swap, "artworks/" + swap.halves.at(uint32_t(present->type) << 16), 0xFF00FF00u);
            CHECK(same(HalfPicturePath(*present), own) && HalfPicturePath(*missing).empty());
            CHECK(!Portrait("ssa", missing, VariantKind::Base, 64, 0, &fromDisc).Empty() && !fromDisc);
            CHECK(SwapperPicture(*top, 0, *bottom, 0).Empty());
            std::filesystem::remove(own);
        }
        CHECK(HalfPicturePath(*eruptor).empty());
        // [SwapForce] Not a swapper: the large picture is the complete collection icon, never the half-length face-off
        // portrait an older version left in the cache.
        const Toy* zook = catalogue.Find(25);
        CHECK(zook != nullptr);
        for (const auto& [version, faceOff] :
            { std::pair(0, "zook_fullscreen_materials"), std::pair(0x1801, "zooks2_fullscreen_materials") })
        {
            std::string old = write(swap, std::string("artworks/") + faceOff, 0xFF0000FFu);
            allViews(*zook, uint16_t(version), "", "");
            std::string icon = write(swap, swap.portraits.at(uint32_t(zook->type) << 16 | version), 0xFF00FF00u);
            allViews(*zook, uint16_t(version), icon, icon);
            std::filesystem::remove(icon);
            std::filesystem::remove(old);
        }
        std::error_code removed;
        std::filesystem::remove_all(datadir::FromText(Folder()) / "pictures", removed); // the choices made here
        ForgetPictureFolders();
        SetVariable("ARKEYAN_PORTRAITS", oldPortraits);
        if (oldData.empty())
            UnsetVariable("ARKEYAN_DATA");
        else
            SetVariable("ARKEYAN_DATA", oldData);
    }

    // The smart search (search.h): names, elements, games, toy types, versions, levels, both languages, accents, typos.
    void TestSearch()
    {
        using namespace collection;
        for (const Figure& f : List())
            SDL_RemovePath(f.path.c_str());
        auto make = [](uint16_t type, uint16_t variant = 0) {
            Figure f;
            Read(Create(type, variant), f);
            return f.path;
        };
        std::string spyro = make(16), gill = make(14), flash = make(103, 0x1000), jet = make(100, 0x1206),
                    trigger = make(419, 0x0403);
        std::string peak = make(300), anvil = make(200), terra = make(505), scratch = make(3000),
                    trapMaster = make(450);
        SwapperPaths swapper = CreateSwapper(2003, 1003); // Doom Stone
        figures::FigureStats stats;
        stats.experience = 33000; // level 10
        CHECK(WriteStats(gill, stats));
        CHECK(SetLabel(spyro, "Étincelle") && SetLabel(swapper.top, "Mon Rocher"));
        std::vector<Figure> list = List();
        std::vector<Card> cards = Cards(list);
        CHECK(cards.size() == 11);
        auto found = [&](const std::string& query, const std::string& game = "ssa") {
            std::set<std::string> names;
            for (const Card& card : cards)
                if (SearchMatches(query, card, game))
                    names.insert(CardName(card));
            return names;
        };
        auto only = [&](const std::string& query, const std::string& name, const std::string& game = "ssa") {
            std::set<std::string> names = found(query, game);
            if (names != std::set<std::string>{ name })
            {
                fprintf(stderr, "search '%s' found %zu cards (first: %s)\n", query.c_str(), names.size(),
                    names.empty() ? "-" : names.begin()->c_str());
                return false;
            }
            return true;
        };
        auto has = [&](const std::string& query, const std::string& name, const std::string& game = "ssa") {
            return found(query, game).count(name) != 0;
        };

        // Empty and spaces: everything.
        CHECK(found("").size() == 11 && found("   ").size() == 11);
        // Names, any case, any part of a word, label and file name.
        CHECK(only("gill", "Gill Grunt") && only("GRUNT", "Gill Grunt") && only("ill gr", "Gill Grunt"));
        CHECK(only("etincelle", "Étincelle") && only("ÉTINCELLE", "Étincelle") && only("Etincelle", "Étincelle"));
        CHECK(only("rocher", "Mon Rocher") && has("doom", "Mon Rocher") &&
              has("stone", "Mon Rocher")); // the swapper: found by its toy's name too
        CHECK(has("bottom", "Mon Rocher") && has("top", "Mon Rocher"));
        // Elements, English and French; accents and case.
        CHECK(has("fire", "Gill Grunt") == false && has("water", "Gill Grunt") && has("eau", "Gill Grunt") &&
              has("EAU", "Gill Grunt"));
        CHECK(has("magic", "Étincelle") && has("magie", "Étincelle") && has("magique", "Étincelle") == false);
        CHECK(has("terre", "Flashwing") && has("earth", "Flashwing") && has("earth", "Mon Rocher") &&
              has("terre", "Mon Rocher"));
        CHECK(!has("undead", "Scratch") && has("air", "LightCore Jet-Vac") && has("air", "Scratch") &&
              has("tech", "Legendary Trigger Happy"));
        CHECK(has("technologie", "Legendary Trigger Happy"));
        CHECK(only("tech", "Legendary Trigger Happy") && found("feu").empty() && found("fire").empty());
        // Games.
        CHECK(has("giants", "Flashwing") && has("geants", "Flashwing") && has("giants", "LightCore Jet-Vac") &&
              !has("giants", "Gill Grunt"));
        CHECK(has("ssa", "Gill Grunt") && has("spyro", "Gill Grunt") && !has("ssa", "Flashwing"));
        CHECK(has("swap force", "Mon Rocher") && has("swapforce", "Scratch") && has("swap", "Scratch") &&
              !has("swap force", "Gill Grunt"));
        CHECK(has("trap team", "Gusto") && !has("trap team", "Scratch"));
        // Toy types and kinds, both languages.
        CHECK(only("adventure", "Dragon's Peak") && only("aventure", "Dragon's Peak") && only("pack", "Dragon's Peak"));
        CHECK(has("item", "Anvil Rain") && has("objet", "Anvil Rain") && has("magic item", "Anvil Rain") &&
              has("objet magique", "Anvil Rain"));
        CHECK(!has("magic item", "Étincelle") && !has("item", "Gill Grunt"));
        CHECK(has("mini", "Terrabite") && has("sidekick", "Terrabite") && has("acolyte", "Terrabite"));
        CHECK(has("trap master", "Gusto") && has("trapmaster", "Gusto"));
        CHECK(has("swapper", "Mon Rocher") && has("swappers", "Mon Rocher") && !has("swapper", "Scratch") &&
              !has("swapper", "Gill Grunt"));
        CHECK(has("legendary", "Legendary Trigger Happy") && has("légendaire", "Legendary Trigger Happy") &&
              has("legendaire", "Legendary Trigger Happy"));
        CHECK(has("lightcore", "LightCore Jet-Vac") && has("light core", "LightCore Jet-Vac") &&
              !has("lightcore", "Flashwing") && !has("lightcore", "Gill Grunt"));
        CHECK(has("giant", "LightCore Jet-Vac") == true); // the game and the toy type share the word
        // Several words: all of them.
        CHECK(found("giants earth") == std::set<std::string>({ "Flashwing" }) && has("earth ssa", "Terrabite") &&
              found("terre geants") == found("giants earth") && only("water ssa", "Gill Grunt"));
        CHECK(found("fire giants").empty() && found("giants zzzz").empty());
        CHECK(only("legendary tech", "Legendary Trigger Happy") && only("tech legendary", "Legendary Trigger Happy"));
        // Levels.
        CHECK(only("level 10", "Gill Grunt") && only("niveau 10", "Gill Grunt") && only("lvl 10", "Gill Grunt") &&
              only("lv10", "Gill Grunt"));
        CHECK(only("Level10", "Gill Grunt") && only("NIVEAU10", "Gill Grunt") && only("water level 10", "Gill Grunt") &&
              found("fire level 10").empty());
        CHECK(found("level 9").empty() && found("level 11").empty() && found("niveau 10 giants").empty());
        CHECK(found("level").size() == 9 &&
              found("niveau").size() == 9); // the characters, minis and swappers: no items or adventure packs
        CHECK(found("level 1").empty() && found("level 1 water").empty()); // a figure never played has no level to find
        stats.experience = 33000;
        CHECK(WriteStats(flash,
            stats)); // 15 cap in Giants: the card shows "Level 10 (15)" in Spyro's Adventure only for a higher one
        Figure flashFigure;
        CHECK(Read(flash, flashFigure));
        stats = flashFigure.stats;
        figures::SetTotalExperience(stats, 96500); // Giants' top level, 15
        CHECK(WriteStats(flash, stats));
        list = List();
        cards = Cards(list);
        CHECK(has("level 15", "Flashwing", "giants") && has("level 15", "Flashwing", "ssa")); // the figure's own level
        CHECK(has("level 10", "Flashwing", "ssa") &&
              !has("level 10", "Flashwing", "giants")); // what Spyro's Adventure shows: "Level 10 (15)"
        // Typos: one in a word of 5 letters or more, not in shorter ones.
        CHECK(has("giatns", "Flashwing") && has("gaints", "Flashwing") && has("gientz", "Flashwing") == false);
        CHECK(has("lightcroe", "LightCore Jet-Vac") && has("lihtcore", "LightCore Jet-Vac") &&
              has("legendray", "Legendary Trigger Happy") && has("legandary", "Legendary Trigger Happy"));
        CHECK(has("flashwng", "Flashwing") && has("flashwinng", "Flashwing") && has("flashwig", "Flashwing") &&
              has("flaxhwing", "Flashwing"));
        CHECK(has("sceratch", "Scratch") && has("scrach", "Scratch"));
        CHECK(has("etincele", "Étincelle") && has("etincelles", "Étincelle") && has("etincelel", "Étincelle"));
        CHECK(has("advnture", "Dragon's Peak") && has("aventrue", "Dragon's Peak"));
        CHECK(!has("scrtch", "Gill Grunt") && !has("flashxxng", "Flashwing"));
        CHECK(!has("gil", "Scratch") && !has("tehc", "Legendary Trigger Happy")); // four letters: no typo allowed
        // The old behaviour stays: a substring of the name.
        CHECK(has("rigger", "Legendary Trigger Happy") && has("hwing", "Flashwing"));
        // Folding and the sorts' words.
        CHECK(Fold("Électricité Ça Œuf À") == "electricite ca oeuf a" && Fold("MAJ") == "maj" &&
              Fold("d\xE2\x80\x99"
                   "Eon") == "d'eon");
        CHECK(std::string(SortId(Sort::Name)) == "name" && ParseSort("level") == Sort::Level &&
              ParseSort("nonsense") == Sort::Game && ParseSort("") == Sort::Game);
        CHECK(FigureCount(0) == "0 figures" && FigureCount(1) == "1 figure" && FigureCount(12) == "12 figures");
        CHECK(FigureCount(0, true) == "0 figurine" && FigureCount(1, true) == "1 figurine" &&
              FigureCount(12, true) == "12 figurines");
        CHECK(SortLabel(Sort::Recent) == "Recent" && SortLabel(Sort::Recent, true) == "Récents" &&
              SortLabel(Sort::Element, true) == "Élément");

        // Sort: Recent is the shelf of old; the others order the shelf section.
        auto order = [&](Sort sort) {
            std::vector<std::string> names;
            for (const Section& section : Shelf(list, sort, ""))
                if (section.kind != Section::Kind::Unknown && section.kind != Section::Kind::Foreign)
                    for (size_t i : section.items)
                        names.push_back(CardName(CardOf(list, i)));
            return names;
        };
        std::vector<Section> plain = Group(list, GroupBy::Smart, OrderBy::Recent, "");
        CHECK(Shelf(list, Sort::Recent, "").size() == plain.size() &&
              Shelf(list, Sort::Recent, "")[0].items == plain[0].items);
        auto pos = [](const std::vector<std::string>& names, const std::string& name) {
            return std::find(names.begin(), names.end(), name) - names.begin();
        };
        std::vector<std::string> byName = order(Sort::Name);
        CHECK(!byName.empty() && std::is_sorted(byName.begin(), byName.end(),
                                     [](const std::string& a, const std::string& b) { return Fold(a) < Fold(b); }));
        CHECK(byName.front() == "Anvil Rain" && byName.back() == "Terrabite" && pos(byName, "Étincelle") == 2);
        std::vector<std::string> byLevel = order(Sort::Level);
        CHECK(byLevel.size() == byName.size() && byLevel.front() == "Flashwing" && byLevel[1] == "Gill Grunt" &&
              byLevel.back() != "Gill Grunt"); // Giants level 15 first, items and adventure packs last
        std::vector<std::string> byElement = order(Sort::Element);
        CHECK(byElement.size() == byName.size() &&
              byElement.front() == "Étincelle"); // Magic comes first in the menus' order
        std::vector<std::string> byGame = order(Sort::Game);
        CHECK(byGame.size() == byName.size());
        CHECK(pos(byGame, "Gusto") < pos(byGame, "Scratch") && pos(byGame, "Scratch") < pos(byGame, "Flashwing") &&
              pos(byGame, "Flashwing") < pos(byGame, "Gill Grunt"));
        // A swapper stays one card in every order.
        for (Sort sort : { Sort::Recent, Sort::Name, Sort::Level, Sort::Element, Sort::Game })
        {
            std::vector<std::string> names = order(sort);
            CHECK(std::count(names.begin(), names.end(), "Mon Rocher") == 1 && names.size() == cards.size());
        }
        (void)spyro;
        (void)jet;
        (void)trigger;
        (void)peak;
        (void)anvil;
        (void)terra;
        (void)scratch;
        (void)trapMaster;
    }

    // The Custom sort: the player's own order, kept in collection.json and shared by both apps.
    void TestCustomOrder()
    {
        using namespace collection;
        for (const Figure& f : List())
            SDL_RemovePath(f.path.c_str());
        CHECK(ParseSort("custom") == Sort::Custom && std::string(SortId(Sort::Custom)) == "custom" &&
              SortLabel(Sort::Custom) == "Custom" && SortLabel(Sort::Custom, true) == "Perso");
        std::string gill = Create(14), spyro = Create(16), item = Create(202);
        SwapperPaths doom = CreateSwapper(2003, 1003);
        Touch(spyro, "ssa");
        auto order = [&](const std::string& game = {}) {
            std::vector<Figure> list = List();
            std::vector<std::string> files;
            for (const Section& section : Shelf(list, Sort::Custom, game))
                for (size_t i : section.items)
                    files.push_back(list[i].file);
            return files;
        };
        auto recent = [&]() {
            std::vector<Figure> list = List();
            std::vector<std::string> files;
            for (const Section& section : Shelf(list, Sort::Recent, ""))
                for (size_t i : section.items)
                    files.push_back(list[i].file);
            return files;
        };
        using Files = std::vector<std::string>;
        auto fileOf = [](const std::string& path) { return path.substr(path.rfind('/') + 1); };
        const std::string g = fileOf(gill), s = fileOf(spyro), i = fileOf(item), top = fileOf(doom.top),
                          bottom = fileOf(doom.bottom);
        // No place yet: the Recent order, so nothing jumps when it is first picked.
        const Files start = order();
        CHECK(start.size() == 4 && start == recent());
        // The first move numbers every card where it was shown, then moves one.
        CHECK(MoveBefore(i, start.front(), ""));
        Files moved = start;
        moved.erase(std::find(moved.begin(), moved.end(), i));
        moved.insert(moved.begin(), i);
        CHECK(order() == moved);
        // Last: an empty `before`; onto itself: nothing changes; an unknown file is refused.
        CHECK(MoveBefore(g, "", "") && order().back() == g);
        const Files now = order();
        CHECK(MoveBefore(s, s, "") && order() == now && !MoveBefore("none.sky", "", ""));
        // A swapper is one card, moved by either half; its place is its top's.
        CHECK(MoveBefore(bottom, now.front(), "") && order().front() == top);
        CHECK(MoveBefore(i, bottom, "") && order()[0] == i && order()[1] == top);
        // A new figure lands at the end, in the Recent order among the new ones.
        std::string fresh = Create(15);
        CHECK(order().back() == fileOf(fresh) && order().size() == 5);
        // Rename keeps the place; Delete leaves no gap.
        const Files before = order();
        CHECK(Rename(gill, "Mine.sky"));
        Files renamed = before;
        std::replace(renamed.begin(), renamed.end(), g, std::string("Mine.sky"));
        CHECK(order() == renamed);
        CHECK(Delete(spyro));
        renamed.erase(std::find(renamed.begin(), renamed.end(), s));
        CHECK(order() == renamed);
        // Another sort is unchanged by the places.
        CHECK(recent().size() == renamed.size());
        for (const Figure& f : List())
            SDL_RemovePath(f.path.c_str());
        for (const TrashEntry& entry : Trash())
            DeleteForGood(entry.id);
    }

    void TestShelfSections()
    {
        using namespace collection;
        const Catalogue& catalogue = Catalogue::Get();
        std::vector<Figure> list;
        auto add = [&](uint16_t type, uint16_t variant = 0) {
            Figure f;
            f.type = type;
            f.variant = variant;
            f.toy = catalogue.Find(type);
            f.file = std::to_string(list.size()) + ".sky";
            list.push_back(f);
            return list.size() - 1;
        };
        const size_t spyro = add(16), gill = add(14), reissue = add(14, 0x2000), swarm = add(101), mini = add(505);
        const size_t top = add(2003), bottom = add(1003), half = add(1000), trap = add(211), crystal = add(680);
        const size_t vehicle = add(3220), item = add(200), pack = add(300), trophy = add(3500), villain = add(3440);
        const size_t stranger = add(65000), whirlwind = add(0);
        const size_t gillRunt = add(514), triggerSnappy = add(519), whisperElf = add(526);
        const size_t barkley = add(540);
        list[top].partner = list[bottom].file;
        list[bottom].partner = list[top].file;
        list[whirlwind].favourite = true;
        list[gill].uses = { { "", "2026-11-20", 1 } };
        using Kind = Section::Kind;
        using Items = std::vector<size_t>;
        auto same = [](Items a, Items b) {
            std::sort(a.begin(), a.end());
            std::sort(b.begin(), b.end());
            return a == b;
        };
        auto games = [](const std::vector<Section>& sections) {
            std::vector<std::string> ids;
            for (const Section& section : sections)
                if (section.kind == Section::Kind::Game)
                    ids.push_back(section.game);
            return ids;
        };
        using Ids = std::vector<std::string>;

        // Game: newest first, a re-release with the game it came out with; favorites, then recent, in each.
        std::vector<Section> byGame = Shelf(list, Sort::Game, "");
        CHECK(games(byGame) == Ids({ "imaginators", "superchargers", "trapteam", "swapforce", "giants", "ssa" }));
        CHECK(byGame.size() == 7 && byGame[5].items.size() == 9 && byGame[5].items[0] == whirlwind &&
              byGame[5].items[1] == gill &&
              same(byGame[5].items, { whirlwind, gill, spyro, item, pack, mini, gillRunt, triggerSnappy, whisperElf }));
        CHECK(byGame.size() == 7 && same(byGame[4].items, { swarm, barkley }) &&
              same(byGame[3].items, { reissue, top, half }) && byGame[6].kind == Kind::Unknown &&
              byGame[6].items == Items({ stranger }));
        // The chosen game first, also when every figure keeps its section (the launcher).
        CHECK(games(Shelf(list, Sort::Game, "", "trapteam")) ==
              Ids({ "trapteam", "imaginators", "superchargers", "swapforce", "giants", "ssa" }));
        // The running game first; what it cannot read after the unknown toys.
        std::vector<Section> running = Shelf(list, Sort::Game, "swapforce");
        CHECK(games(running) == Ids({ "swapforce", "giants", "ssa" }) && running.size() == 5 &&
              running[3].kind == Kind::Unknown && running[4].kind == Kind::Foreign &&
              same(running[4].items, { trap, crystal, vehicle, trophy, villain }));
        // A later re-release the running game reads: right after it, in its own game's place.
        std::vector<Section> older = Shelf(list, Sort::Game, "giants");
        CHECK(games(older) == Ids({ "giants", "swapforce", "ssa" }) && same(older[1].items, { reissue }));

        // Category: the families in their order, villains last.
        const Sort category = ParseSort("category");
        CHECK(std::string(SortId(category)) == "category" && SortLabel(category) == "Category" &&
              SortLabel(category, true) == "Catégorie");
        std::vector<Section> byFamily = Shelf(list, category, "");
        const std::pair<Category, Items> families[] = { { Category::Core,
                                                            { whirlwind, gill, reissue, spyro, swarm, top, half } },
            { Category::Mini, { mini, gillRunt, triggerSnappy, whisperElf, barkley } },
            { Category::CreationCrystal, { crystal } }, { Category::Trap, { trap } },
            { Category::Vehicle, { vehicle } }, { Category::MagicItem, { item } }, { Category::Adventure, { pack } },
            { Category::Trophy, { trophy } }, { Category::Villain, { villain } } };
        CHECK(byFamily.size() == std::size(families) + 1 && byFamily.back().kind == Kind::Unknown);
        for (size_t i = 0; i < std::min(byFamily.size(), std::size(families)); i++)
            CHECK(byFamily[i].kind == Kind::Category && byFamily[i].value == int(families[i].first) &&
                  same(byFamily[i].items, families[i].second));

        // Element: the menus' order, then what has none, by family.
        std::vector<Section> byElement = Shelf(list, Sort::Element, "");
        std::vector<int> elements, rest;
        for (const Section& section : byElement)
        {
            if (section.kind == Kind::Element)
            {
                CHECK(rest.empty());
                elements.push_back(section.value);
                for (size_t i : section.items)
                    CHECK(int(list[i].toy->element) == section.value);
            }
            else if (section.kind == Kind::Category)
                rest.push_back(section.value);
        }
        CHECK(!elements.empty() && elements.front() == int(Element::Magic) &&
              rest == std::vector<int>({ int(Category::MagicItem), int(Category::Adventure), int(Category::Trophy) }));

        // The others stay one shelf; every card is there once in every sort.
        for (int s = 0; s < int(Sort::Count); s++)
        {
            const Sort sort = Sort(s);
            const bool titled = sort == Sort::Game || sort == Sort::Element || sort == category;
            Items all;
            for (const Section& section : Shelf(list, sort, ""))
            {
                CHECK(!section.items.empty());
                CHECK(section.kind == Kind::Unknown || (section.kind != Kind::Shelf) == titled);
                all.insert(all.end(), section.items.begin(), section.items.end());
            }
            CHECK(all.size() == list.size() - 1 && std::set<size_t>(all.begin(), all.end()).size() == all.size() &&
                  std::find(all.begin(), all.end(), bottom) == all.end());
        }
        CHECK(Shelf({}, Sort::Game, "ssa").empty());

        // Each app keeps its own sort, beside what collection.json already holds.
        CHECK(GetSort("game").empty() && SetSort("game", "element") && SetSort("launcher", "name"));
        CHECK(GetSort("game") == "element" && GetSort("launcher") == "name");
        View view;
        view.group = "element";
        CHECK(SetView("ssa", "game", view) && GetSort("game") == "element" && SetSort("game", "recent") &&
              GetView("ssa", "game") == view && GetSort("launcher") == "name" && GetSort("game") == "recent");
    }

    void TestBadIndex()
    {
        std::string index = PathOf("collection.json");
        SetFavourite(PathOf("none.sky"), true); // creates collection.json
        std::string doomed = Create(14);
        auto there = [](const std::string& path) {
            SDL_PathInfo info;
            return SDL_GetPathInfo(path.c_str(), &info);
        };
        size_t inTrash = Trash().size();
        CHECK(!doomed.empty());
        std::string garbage = "{\"format\": 1, \"figures\": {\"a.sky\": {\"label\": \"keep me\"";
        CHECK(SDL_SaveFile(index.c_str(), garbage.data(), garbage.size()));
        CHECK(!SetFavourite(PathOf("a.sky"), true));
        CHECK(!SetLabel(PathOf("a.sky"), "new"));
        std::string now;
        size_t size = 0;
        void* data = SDL_LoadFile(index.c_str(), &size);
        now.assign(data != nullptr ? static_cast<char*>(data) : "", size);
        SDL_free(data);
        CHECK(now == garbage);
        int copies = 0, count = 0;
        if (char** found = SDL_GlobDirectory(Folder().c_str(), "collection.json.bad-*", 0, &count))
        {
            copies = count;
            SDL_free(reinterpret_cast<void*>(found));
        }
        CHECK(copies == 1);

        // Delete is refused with a reason, and nothing moves: the dump stays, the trash gets no unrecorded file.
        std::string why;
        CHECK(!Delete(doomed, "deleted", &why) && !why.empty() && there(doomed) && Trash().size() == inTrash);

        // Repaired: writes resume.
        std::string fixed = "{\"format\": 1, \"figures\": {\"a.sky\": {\"label\": \"keep me\"}}}";
        CHECK(SDL_SaveFile(index.c_str(), fixed.data(), fixed.size()));
        CHECK(SetFavourite(PathOf("a.sky"), true));
        CHECK(Delete(doomed) && !there(doomed) && Trash().size() == inTrash + 1);
    }
}

namespace
{
    // Each game's starter pack: its own box, offered while the player has no character of that game.
    void TestStarterPacks()
    {
        const Catalogue& catalogue = Catalogue::Get();
        // Delete, not a removed file: the index forgets who made the figure, which the untouched starters turn on.
        auto clear = [] {
            for (const Figure& figure : List())
                Delete(figure.path);
        };
        CHECK(catalogue.Games().size() == 20);
        // Racing on its two consoles and the phone games play the other games' figures: the five with no pack of their own.
        CHECK(std::count_if(catalogue.Games().begin(), catalogue.Games().end(),
                  [](const Game& game) { return game.starter.empty(); }) == 5);
        for (const Game& game : catalogue.Games())
        {
            if (game.starter.empty())
                continue;
            for (const StarterFigure& starter : game.starter)
            {
                const Toy* toy = catalogue.Find(starter.type);
                CHECK(toy != nullptr && catalogue.Accepts(game.id, starter.type));
                const Game* origin = toy ? catalogue.Origin(*toy, StarterVariant(starter)) : nullptr;
                CHECK(origin != nullptr && origin->id == (game.editionOf.empty() ? game.id : game.editionOf));
            }
            clear();
            CHECK(OffersStarterPack(game.id, List(), false));
            CHECK(!OffersStarterPack(game.id, List(), true)); // a real portal
            StarterPackResult made = CreateStarterPack(game.id, List());
            CHECK(made.made == int(game.starter.size()) && made.failed == 0);
            CHECK(StarterPackNames(game.id).size() == game.starter.size());
            CHECK(HasCharacterOf(game.id, List()) && !OffersStarterPack(game.id, List(), false));
            const size_t count = List().size();
            made = CreateStarterPack(game.id, List());
            CHECK(made.made == 0 && made.failed == 0 && List().size() == count);
            // The box of one game hides no other game's pack; its editions share it.
            const auto first = [](const Game& g) { return g.editionOf.empty() ? g.id : g.editionOf; };
            for (const Game& other : catalogue.Games())
            {
                if (first(other) != first(game) && !other.starter.empty())
                    CHECK(OffersStarterPack(other.id, List(), false));
            }
        }

        clear();
        CHECK(CreateStarterPack("swapforce", List()).made == 3);
        std::vector<std::string> names = StarterPackNames("swapforce");
        CHECK((names == std::vector<std::string>{ "Wash Buckler", "Blast Zone", "Ninja Stealth Elf" }));
        int linked = 0;
        for (const Figure& figure : List())
            linked += (figure.type == 1015 || figure.type == 1004) && !figure.partner.empty();
        CHECK(linked == 2 && List().size() == 5);

        // What cannot be played alone does not count as a character of its game.
        clear();
        CHECK(!Create(505).empty()); // a sidekick: an item's place in Giants
        CHECK(!Create(211, 0x3001).empty()); // a trap
        CHECK(!Create(3224).empty()); // a vehicle
        CHECK(!Create(1007).empty()); // a swapper's bottom alone
        for (const char* game : { "giants", "trapteam", "superchargers", "swapforce" })
            CHECK(OffersStarterPack(game, List(), false));
        CHECK(CreateStarterPack("superchargers", List()).made == 1); // Hot Streak is there
        CHECK(!Create(502).empty()); // a mini plays in Trap Team
        CHECK(!OffersStarterPack("trapteam", List(), false));
        CHECK(!Create(680).empty()); // a creation crystal
        CHECK(!OffersStarterPack("imaginators", List(), false));
        // A figure counts for the game it came with: Series 2 Cynder for Giants, not for Spyro's Adventure.
        CHECK(!Create(32, 0x1801).empty());
        CHECK(!OffersStarterPack("giants", List(), false) && OffersStarterPack("ssa", List(), false));

        // The starters older builds made on their own are not the player's.
        clear();
        CHECK(CreateMissing({ 16, 14, 19 }) == 3);
        CHECK(OffersStarterPack("ssa", List(), false) && CreateStarterPack("ssa", List()).made == 3);
        CHECK(!OffersStarterPack("nosuchgame", List(), false));
        clear();
    }
}

namespace
{
    // A real toy's copy ([portal] keep_real_copies): linked by toy type and serial, synced one way when one side changed,
    // left for the player to choose when both did; the toy's first image kept for good, the last RealBackups kept.
    void TestRealCopies()
    {
        using namespace collection;
        auto mark = [](FigureData& tag, size_t block, uint8_t value) { tag[block * FigureBlockSize + 4] = value; };
        auto onDisk = [](const std::string& path, const FigureData& tag) {
            size_t size = 0;
            void* data = SDL_LoadFile(path.c_str(), &size);
            const bool same = data != nullptr && size >= tag.size() && memcmp(data, tag.data(), tag.size()) == 0;
            SDL_free(data);
            return same;
        };
        auto exists = [](const std::string& path) {
            SDL_PathInfo info;
            return !path.empty() && SDL_GetPathInfo(path.c_str(), &info);
        };

        // Placed the first time: a new copy, linked, the toy's image; the toy's original kept apart.
        FigureData toy = figures::CreateFigure(16);
        const FigureData firstToy = toy;
        CHECK(RealCopyUnchanged(toy));
        RealCopy first = SyncRealCopy(toy);
        const std::string path = first.path;
        CHECK(!path.empty() && first.side == RealSide::New && first.write == 0);
        CHECK(memcmp(first.image.data(), toy.data(), 3 * FigureBlockSize) == 0 && onDisk(path, first.image));
        Figure figure;
        CHECK(Read(path, figure) && figure.realCopy && figure.origin == "portal");
        const std::string original = RealOriginalPath(toy);
        CHECK(exists(original) && onDisk(original, toy));
        Figure plain;
        CHECK(Read(Create(14), plain) && !plain.realCopy);

        // Placed again unchanged: nothing to do.
        RealCopy same = SyncRealCopy(toy);
        CHECK(same.path == path && same.side == RealSide::Same && same.write == 0);
        FigureData head{};
        memcpy(head.data(), toy.data(), 2 * FigureBlockSize);
        CHECK(RealCopyUnchanged(head));

        // Played on a console: the copy takes the toy's progress, backed up first.
        mark(toy, 8, 1);
        CHECK(RealCopyUnchanged(toy)); // only the toy changed: it wins
        size_t backups = Backups(path).size();
        RealCopy toyAhead = SyncRealCopy(toy);
        CHECK(toyAhead.side == RealSide::ToyAhead && toyAhead.image == toy && onDisk(path, toy));
        CHECK(Backups(path).size() == backups + 1);

        // Played here: the toy lacks the block the game wrote to the copy.
        FigureData copy = toyAhead.image;
        mark(copy, 9, 2);
        CHECK(WriteRealCopy(path, copy));
        CHECK(!RealCopyUnchanged(toy));
        RealCopy copyAhead = SyncRealCopy(toy);
        CHECK(copyAhead.side == RealSide::CopyAhead && copyAhead.image == copy && copyAhead.write == uint64_t(1) << 9);
        // The toy read it back: in sync.
        CHECK(RealCopyWritten(path, copy, 9, true));
        CHECK(SyncRealCopy(copy).side == RealSide::Same);
        // A write the toy did not confirm: the toy may hold anything in that block, the copy still wins it.
        mark(copy, 10, 3);
        CHECK(WriteRealCopy(path, copy) && RealCopyWritten(path, copy, 10, false));
        CHECK(!RealCopyUnchanged(copy)); // a write the toy did not confirm
        FigureData halfWritten = copy;
        mark(halfWritten, 10, 0x77);
        RealCopy retry = SyncRealCopy(halfWritten);
        CHECK(retry.side == RealSide::CopyAhead && retry.write == uint64_t(1) << 10);
        CHECK(RealCopyWritten(path, copy, 10, true) && SyncRealCopy(copy).side == RealSide::Same);

        // Both changed: nothing moves until the player chooses.
        FigureData console = copy, here = copy;
        mark(console, 12, 4);
        mark(here, 13, 5);
        CHECK(WriteRealCopy(path, here));
        RealCopy both = SyncRealCopy(console);
        CHECK(both.side == RealSide::Both && both.image == here && both.write == 0 && onDisk(path, here));
        // The toy's progress kept: the copy backed up and replaced.
        backups = Backups(path).size();
        RealCopy keptToy = ChooseRealCopy(path, console, true);
        CHECK(keptToy.image == console && keptToy.write == 0 && onDisk(path, console));
        CHECK(Backups(path).size() == std::min(backups + 1, RealBackups));
        CHECK(SyncRealCopy(console).side == RealSide::Same);
        // The copy's progress kept: the toy's image backed up, the blocks it lacks to write.
        CHECK(WriteRealCopy(path, here));
        FigureData console2 = console;
        mark(console2, 14, 6);
        CHECK(SyncRealCopy(console2).side == RealSide::Both);
        RealCopy keptCopy = ChooseRealCopy(path, console2, false);
        CHECK(keptCopy.image == here && onDisk(path, here));
        CHECK(keptCopy.write == ((uint64_t(1) << 12) | (uint64_t(1) << 13) | (uint64_t(1) << 14)));
        bool tookToy = false;
        for (const std::string& backup : Backups(path))
            tookToy = tookToy || onDisk(backup, console2);
        CHECK(tookToy);

        // The last RealBackups only; the original stays.
        FigureData played = here;
        for (uint8_t i = 0; i < 8; i++)
        {
            mark(played, 16, uint8_t(0x20 + i));
            CHECK(SyncRealCopy(played).side == RealSide::ToyAhead);
        }
        CHECK(Backups(path).size() == RealBackups && onDisk(original, firstToy));

        // Edited or reset here, it is ahead of the toy: the next placement writes it there.
        figures::FigureStats stats;
        stats.gold = 321;
        CHECK(WriteStats(path, stats) && SetNickname(path, "Mine") && !onDisk(path, played));
        RealCopy edited = SyncRealCopy(played);
        CHECK(edited.side == RealSide::CopyAhead && edited.write != 0);
        CHECK(WriteRealCopy(path, played) && ResetToNew(path) && SyncRealCopy(played).side == RealSide::CopyAhead);
        CHECK(WriteRealCopy(path, played) && SyncRealCopy(played).side == RealSide::Same);
        CHECK(SetLabel(path, "Mine") && SetFavourite(path, true) && !Backup(path).empty());
        std::string older;
        for (const std::string& backup : Backups(path))
            older = onDisk(backup, played) ? older : backup;
        CHECK(!older.empty() && Restore(path, older) && !onDisk(path, played));
        // A restored backup is the copy's progress: the next placement writes it to the toy.
        RealCopy restored = SyncRealCopy(played);
        CHECK(restored.side == RealSide::CopyAhead && restored.write != 0);
        CHECK(WriteRealCopy(path, played) && SyncRealCopy(played).side == RealSide::Same);
        const std::string renamed = path.substr(0, path.find_last_of('/') + 1) + "Mine.sky";
        CHECK(Rename(path, "Mine.sky") && Read(renamed, figure) && figure.realCopy);
        CHECK(SyncRealCopy(played).path == renamed);
        CHECK(Rename(renamed, path.substr(path.find_last_of('/') + 1)));

        // The copy on one of this game's emulated slots: the toy gets no copy and the file is not touched.
        FigureData elsewhere = played;
        mark(elsewhere, 17, 9);
        std::string error;
        CHECK(Lock(path, "test"));
        CHECK(SyncRealCopy(elsewhere, &error).path.empty() && !error.empty());
        CHECK(ChooseRealCopy(path, elsewhere, true).path.empty() && onDisk(path, played));
        Unlock(path);
        CHECK(SyncRealCopy(played).side == RealSide::Same);

        // The toy as a card shows it, from its image alone.
        Figure shown = FigureOf(played);
        CHECK(shown.type == 16 && shown.state == figure.state && shown.level == figure.level && shown.path.empty());

        // A real swapper's two halves on the portal together: their copies become one card.
        const std::string top = SyncRealCopy(figures::CreateFigure(2004)).path;
        const std::string bottom = SyncRealCopy(figures::CreateFigure(1004)).path;
        const std::string otherTop = SyncRealCopy(figures::CreateFigure(2005)).path;
        const std::string otherBottom = SyncRealCopy(figures::CreateFigure(1005)).path;
        const std::string thirdTop = SyncRealCopy(figures::CreateFigure(2006)).path;
        CHECK(!top.empty() && !bottom.empty() && !otherTop.empty() && !otherBottom.empty() && !thirdTop.empty());
        auto partner = [](const std::string& halfPath) {
            Figure half;
            return Read(halfPath, half) && !half.partner.empty() ? PathOf(half.partner) : std::string();
        };
        CHECK(PairRealHalves(top, { path }).empty());
        CHECK(PairRealHalves(top, { path, top, bottom }) == bottom && partner(top) == bottom);
        CHECK(PairRealHalves(bottom, { top, bottom }) == top && partner(bottom) == top); // already one card
        CHECK(PairRealHalves(otherTop, { otherTop, otherBottom }) == otherBottom);
        // A pair on the portal keeps its halves: another top beside it is not given one.
        CHECK(PairRealHalves(thirdTop, { thirdTop, otherTop, otherBottom }).empty() && partner(thirdTop).empty());
        // One top with the other bottom (Wash Zone): they become the card, and the halves left (Blast top, Buckler
        // bottom) pair up again, so no real half is alone while one of the other kind is.
        CHECK(PairRealHalves(otherTop, { otherTop, bottom }) == bottom && partner(bottom) == otherTop);
        CHECK(partner(top) == otherBottom && partner(otherBottom) == top && partner(thirdTop).empty());
        // Back together as sold: the halves left go with their own (Wash top, Wash bottom) before a lone third top.
        CHECK(PairRealHalves(top, { top, bottom }) == bottom);
        CHECK(partner(otherTop) == otherBottom && partner(thirdTop).empty());
        CHECK(PairRealHalves(path, { path, bottom }).empty());
        for (const std::string& made : { top, bottom, otherTop, otherBottom, thirdTop })
            Delete(made);

        // Deleted: unlinked, the next placement makes a new copy; the original is never deleted.
        CHECK(Delete(path));
        RealCopy again = SyncRealCopy(played);
        CHECK(again.side == RealSide::New && !again.path.empty() && onDisk(original, firstToy));
        Delete(again.path);
    }
}

namespace
{
    const char* g_self; // this test's own path, to start it again as a writer to kill

    bool NoTemporary(const std::string& target)
    {
        const std::filesystem::path path = datadir::FromText(target);
        const std::string prefix = path.filename().string() + ".tmp.";
        std::error_code error;
        for (std::filesystem::directory_iterator it(path.parent_path(), error), end; !error && it != end;
            it.increment(error))
            if (it->path().filename().string().starts_with(prefix))
                return false;
        return true;
    }

    // A figure and the index written when the write cannot happen: the call says so, the old bytes stay whole and no
    // temporary is left.
    void TestFailedWrites()
    {
        using namespace collection;
        const std::string path = Create(15), index = PathOf("collection.json");
        CHECK(SetFavourite(path, true));
        const std::string before = ReadText(path), indexBefore = ReadText(index);
        FigureData changed{};
        CHECK(before.size() >= changed.size());
        memcpy(changed.data(), before.data(), changed.size());
        changed[changed.size() - 1] ^= 0xFF;
#ifdef _WIN32
        const std::string after =
            std::string(reinterpret_cast<const char*>(changed.data()), changed.size()) + before.substr(changed.size());
        if (!writefaults::HeldFileRefused(datadir::FromText(g_scratch)))
        {
            printf("failed writes: skipped, this system lets a held file be replaced\n");
            return;
        }
        // Held for a moment (an antivirus scanning it): the write waits for it, the change is not dropped.
        HANDLE held = writefaults::Hold(datadir::FromText(path));
        CHECK(held != INVALID_HANDLE_VALUE);
        std::thread release([held] {
            SDL_Delay(500);
            CloseHandle(held);
        });
        CHECK(WriteRealCopy(path, changed));
        release.join();
        CHECK(ReadText(path) == after && NoTemporary(path));

        // Held for good: refused, the file as it was.
        held = writefaults::Hold(datadir::FromText(path));
        CHECK(!WriteRealCopy(path, FigureData{}));
        CloseHandle(held);
        CHECK(ReadText(path) == after && NoTemporary(path));
        held = writefaults::Hold(datadir::FromText(index));
        CHECK(!SetFavourite(path, false));
        CloseHandle(held);
        CHECK(ReadText(index) == indexBefore && NoTemporary(index));
#else
        // A full disk.
        bool written = true, favourite = true;
        CHECK(writefaults::WithFullDisk([&] {
            written = WriteRealCopy(path, changed);
            favourite = SetFavourite(path, false);
        }));
        CHECK(!written && !favourite);
        CHECK(ReadText(path) == before && NoTemporary(path));
        CHECK(ReadText(index) == indexBefore && NoTemporary(index));

        // A folder it may not write in (root writes anywhere: nothing to test).
        if (geteuid() != 0)
        {
            const std::filesystem::path folder = datadir::FromText(Folder());
            std::filesystem::permissions(folder,
                std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
                std::filesystem::perm_options::replace);
            CHECK(!WriteRealCopy(path, changed));
            CHECK(!SetFavourite(path, false));
            std::filesystem::permissions(
                folder, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
            CHECK(ReadText(path) == before && NoTemporary(path));
            CHECK(ReadText(index) == indexBefore && NoTemporary(index));
        }
#endif
        printf("failed writes: refused or waited for, the old figure and index whole, no temporary left\n");
    }

    // The gold bank: gold moves between figures through collection.json, never made or lost.
    // The player's edits of a figure's progress leave the mark a running game looks at (LastProgressEdit); its name, its
    // hat, its label and what a game writes do not.
    void TestProgressEdits()
    {
        using namespace collection;
        auto edited = [] { // since the last call
            const bool marked = LastProgressEdit() != 0;
            SDL_RemovePath(PathOf("last_edit").c_str());
            return marked;
        };
        const std::string path = Create(16);
        Figure figure;
        CHECK(Read(path, figure));
        figures::FigureStats stats = figure.stats;
        edited();
        stats.giantsHat = 5;
        CHECK(WriteStats(path, stats) && SetNickname(path, "Ace") && SetLabel(path, "Mine") && !edited());
        CHECK(Read(path, figure));
        stats = figure.stats;
        const std::string backup = Backup(path);
        stats.gold = 500;
        CHECK(WriteStats(path, stats) && edited());
        CHECK(WriteStats(path, stats) && !edited());
        stats.experience = 33000;
        CHECK(WriteStats(path, stats) && edited());
        stats.upgrades = 0x0003;
        CHECK(WriteStats(path, stats) && edited());
        stats.heroPoints = 10;
        CHECK(WriteStats(path, stats) && edited());
        stats.heroicChallenges = 1;
        CHECK(WriteStats(path, stats) && edited());
        CHECK(DepositGold(path, 100) && edited() && WithdrawGold(path, 100) && edited());
        CHECK(Restore(path, backup) && edited());
        CHECK(WriteStats(path, stats) && edited() && ResetToNew(path) && edited());

        FigureData played = figures::CreateFigure(16);
        figures::WriteStats(played, stats);
        CHECK(WriteRealCopy(path, played) && !edited()); // a game's own write
        CHECK(ReplaceDump(path, figures::CreateFigure(16)) && edited());

        const std::string crystal = Create(682, 0x5202);
        figures::CrystalStats creation;
        creation.name = "ZAPPER";
        creation.battleClass = 7;
        CHECK(WriteCrystal(crystal, creation) && ReadCrystal(crystal, creation) == figures::AreaState::Valid);
        edited();
        creation.name = "ACE";
        CHECK(WriteCrystal(crystal, creation) && !edited());
        creation.gold = 4321;
        CHECK(WriteCrystal(crystal, creation) && edited());
        CHECK(Delete(path) && Delete(crystal));
    }

    void TestGoldBank()
    {
        using namespace collection;
        const std::string index = PathOf("collection.json");
        auto gold = [](const std::string& path) {
            Figure figure;
            return Read(path, figure) ? int(figure.stats.gold) : -1;
        };
        auto withGold = [](uint16_t type, uint16_t amount) {
            const std::string path = Create(type);
            figures::FigureStats stats;
            stats.gold = amount;
            CHECK(WriteStats(path, stats));
            return path;
        };
        const std::string rich = withGold(14, 1000), poor = withGold(15, 64900), item = Create(202);
        CHECK(SetLabel(rich, "Banker"));

        // No bank yet: 0. A deposit and a withdrawal keep the sum, and the other keys stay.
        CHECK(BankGold() == 0);
        std::string error;
        CHECK(!DepositGold(rich, 1001, &error) && error == "out of range" && !DepositGold(rich, 0));
        CHECK(DepositGold(rich, 600) && gold(rich) == 400 && BankGold() == 600);
        CHECK(!WithdrawGold(poor, 101, &error) && error == "out of range" && gold(poor) == 64900);
        CHECK(!WithdrawGold(rich, 601) && BankGold() == 600);
        CHECK(WithdrawGold(poor, 100) && gold(poor) == 65000 && BankGold() == 500);
        CHECK(WithdrawGold(rich, 500) && gold(rich) == 900 && BankGold() == 0);
        Figure figure;
        CHECK(
            Read(rich, figure) && figure.label == "Banker" && ReadText(index).find("\"figures\"") != std::string::npos);

        // A toy without progress, a figure a game uses.
        CHECK(DepositGold(rich, 300) && BankGold() == 300);
        CHECK(!DepositGold(item, 1, &error) && !WithdrawGold(item, 1) && BankGold() == 300);
        std::string other = R"({"game": "ssa", "pid": )" + LivePid + R"(, "since": "2026-10-24T10:00:00Z"})";
        SDL_SaveFile((rich + ".lock").c_str(), other.data(), other.size());
        CHECK(!DepositGold(rich, 1, &error) && error == "in use by ssa");
        CHECK(!WithdrawGold(rich, 1) && gold(rich) == 600 && BankGold() == 300);
        BreakLock(rich);

        // A collection.json that cannot be read: refused, the dump untouched; the bank reads 0 until it is repaired.
        const std::string good = ReadText(index), dump = ReadText(rich);
        const std::string garbage = "{\"format\": 1, \"bank\": {\"gold\": 300";
        CHECK(SDL_SaveFile(index.c_str(), garbage.data(), garbage.size()));
        CHECK(!DepositGold(rich, 1) && !WithdrawGold(rich, 1) && ReadText(rich) == dump && BankGold() == 0);
        CHECK(SDL_SaveFile(index.c_str(), good.data(), good.size()) && BankGold() == 300);
        const std::string text = "{\"format\": 1, \"bank\": {\"gold\": \"lots\"}}";
        CHECK(SDL_SaveFile(index.c_str(), text.data(), text.size()) && BankGold() == 0);
        CHECK(SDL_SaveFile(index.c_str(), good.data(), good.size()));
#ifdef _WIN32
        // The dump held for good: the deposit's credit is taken back, the withdrawal changes nothing.
        if (writefaults::HeldFileRefused(datadir::FromText(g_scratch)))
        {
            HANDLE held = writefaults::Hold(datadir::FromText(rich));
            CHECK(!DepositGold(rich, 100) && BankGold() == 300);
            CHECK(!WithdrawGold(rich, 100) && BankGold() == 300);
            CloseHandle(held);
            CHECK(ReadText(rich) == dump);
        }
        // collection.json held: the withdrawal's dump is put back.
        if (writefaults::HeldFileRefused(datadir::FromText(g_scratch)))
        {
            HANDLE held = writefaults::Hold(datadir::FromText(index));
            CHECK(!WithdrawGold(rich, 100) && !DepositGold(rich, 100));
            CloseHandle(held);
            CHECK(gold(rich) == 600 && BankGold() == 300);
        }
#endif
        printf("gold bank: deposits and withdrawals keep the sum, refusals change nothing\n");
    }

    // The killed writer's loop: a figure and a save rewritten with two contents in turn, until it is killed.
    int Writer(char** argv)
    {
        FigureData images[2];
        for (int i = 0; i < 2; i++)
        {
            const std::string bytes = ReadText(argv[3 + i]);
            if (bytes.size() != images[i].size())
                return 1;
            memcpy(images[i].data(), bytes.data(), bytes.size());
        }
        const std::string saves[2] = { std::string(256 * 1024, 'a'), std::string(128 * 1024, 'b') };
        for (int i = 1; SDL_GetTicks() < 30000; i++) // never for ever if nobody kills it
        {
            collection::WriteRealCopy(argv[2], images[i % 2]);
            savebackup::WriteFileAtomic(datadir::FromText(argv[5]), saves[i % 2].data(), saves[i % 2].size());
        }
        return 0;
    }

    // A process killed in the middle of its writes: the figure and the save are each the old or the new content,
    // whole, and the next write goes through.
    void TestKilledWriter()
    {
        using namespace collection;
        const std::string figure = Create(16), save = g_scratch + "/killed/SLOT.DAT";
        const std::string images[2] = { g_scratch + "/killed-a.bin", g_scratch + "/killed-b.bin" };
        const std::string saves[2] = { std::string(256 * 1024, 'a'), std::string(128 * 1024, 'b') };
        std::string bytes = ReadText(figure).substr(0, FigureData{}.size());
        CHECK(SDL_SaveFile(images[0].c_str(), bytes.data(), bytes.size()));
        bytes.back() ^= 0xFF;
        CHECK(SDL_SaveFile(images[1].c_str(), bytes.data(), bytes.size()));
        const std::string a = ReadText(images[0]), b = ReadText(images[1]);
        CHECK(savebackup::WriteFileAtomic(datadir::FromText(save), saves[0].data(), saves[0].size()));

        bool sawNew = false;
        for (int round = 0; round < 8; round++)
        {
            const char* args[] = { g_self, "--writer", figure.c_str(), images[0].c_str(), images[1].c_str(),
                save.c_str(), nullptr };
            SDL_Process* writer = SDL_CreateProcess(args, false);
            CHECK(writer != nullptr);
            if (writer == nullptr)
                return;
            // Uneven steps: an even one can match the time of two writes, and every kill then finds the same content.
            SDL_Delay(150 + round * (37 + 5 * round));
            CHECK(SDL_KillProcess(writer, true));
            SDL_WaitProcess(writer, true, nullptr);
            SDL_DestroyProcess(writer);
            const std::string now = ReadText(figure), saved = ReadText(save);
            CHECK(now.substr(0, a.size()) == a || now.substr(0, b.size()) == b);
            CHECK(saved == saves[0] || saved == saves[1]);
            sawNew = sawNew || now.substr(0, b.size()) == b;
        }
        CHECK(sawNew); // the writer did run

        FigureData image{};
        memcpy(image.data(), a.data(), image.size());
        CHECK(WriteRealCopy(figure, image) && ReadText(figure).substr(0, a.size()) == a);
        CHECK(savebackup::WriteFileAtomic(datadir::FromText(save), "done", 4) && ReadText(save) == "done");
        printf("killed writer: each file old or new and whole after 8 kills, the next write goes through\n");
    }
}

int main(int argc, char** argv)
{
    if (argc == 6 && strcmp(argv[1], "--writer") == 0)
        return Writer(argv);
    g_self = argv[0];
    const char* sheetFolder = argc > 2 && strcmp(argv[1], "--icons") == 0 ? argv[2] : nullptr;

    // A scratch collection, set before the library first reads its folder: in ARKEYAN_DATA (the harness sets a
    // scratch one), else the temporary folder. Never under the player's application data. Named per run: two
    // checkouts' runs at once must not share it.
    const char* data = getenv("ARKEYAN_DATA"); // NOLINT(concurrency-mt-unsafe)
    g_scratch = (data != nullptr && *data ? std::string(data) : std::filesystem::temp_directory_path().string()) +
                "/ArkeyanCollectionTest-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    RemoveTree(g_scratch);
    SDL_CreateDirectory(g_scratch.c_str());
    SetVariable("ARKEYAN_COLLECTION", g_scratch + "/Collection");
    SetVariable("ARKEYAN_PORTRAITS", g_scratch + "/portraits");
#ifdef _WIN32
    _putenv_s("ARKEYAN_MIGRATE_FROM", "");
    _putenv_s("ARKEYAN_FIGURES", "");
#else
    unsetenv("ARKEYAN_MIGRATE_FROM"); // NOLINT(concurrency-mt-unsafe)
    unsetenv("ARKEYAN_FIGURES");      // NOLINT(concurrency-mt-unsafe)
#endif

    TestJson();
    TestSsaCatalog();
    TestCatalogue();
    TestBaseColor();
    TestCollection();
    TestMigration();
    TestIcons(sheetFolder);
    TestManagement();
    TestAccessorySeats();
    TestSwappers();
    TestSwapperPicture();
    TestPictureRule();
    TestCornerIcons();
    TestSearch();
    TestShelfSections();
    TestCustomOrder();
    TestBadIndex();
    TestPortalOverview();
    TestGiants();
    TestTrapTeam();
    TestLaterGames();
    TestSeatSlots();
    TestUpgrades();
    TestWheel();
    TestStarterPacks();
    TestRealCopies();
    TestFailedWrites();
    TestProgressEdits();
    TestGoldBank();
    TestKilledWriter();

    if (arkeyanenv::Get("ARKEYAN_KEEP_COLLECTION") == nullptr)
        RemoveTree(g_scratch);
    else
        printf("kept in %s\n", g_scratch.c_str());
    printf("collection test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
