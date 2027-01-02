// Which crystal a made creation's portrait is saved for: an emulated seat's dump, or a real portal's toy known only by
// the blocks the game read from it. A fake portal and a scratch collection.
#include "creation_portrait.h"
#include "host/collection/collection.h"
#include "host/portal.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace
{
    int g_checks, g_failures;
    std::string g_paths[PortalSlotCount];
    PortalSlotSeen g_seen[PortalSlotCount];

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
}

std::string PortalSlotFigure(int slot) { return g_paths[slot]; }
PortalSlotSeen PortalSeen(int slot) { return g_seen[slot]; }

int main()
{
    const std::string scratch = (std::filesystem::temp_directory_path() / "img-creation-portrait-save").string();
    std::filesystem::remove_all(scratch);
    setenv("ARKEYAN_COLLECTION", scratch.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
    const collection::Image portrait{ 2, 2, { 0xFF0000FF, 0xFF00FF00, 0xFFFF0000, 0xFFFFFFFF } };

    CHECK(!imaginators::SaveCreationPortrait(portrait)); // nothing on the portal

    // A made Air Angel Crystal on a real portal: no dump of the seat, only its blocks as the game read them.
    const std::string made = collection::Create(682, 0x5202);
    figures::CrystalStats creation;
    creation.name = "ZAPPER";
    creation.battleClass = 7;
    CHECK(collection::WriteCrystal(made, creation));
    std::ifstream file(made, std::ios::binary);
    const std::vector<char> bytes{ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    CHECK(bytes.size() == sizeof(FigureData));
    PortalSlotSeen& real = g_seen[2];
    real.present = true;
    real.arrived = 5;
    std::copy_n(bytes.begin(), std::min(bytes.size(), real.data.size()), real.data.begin());
    real.blocks = 1; // block 1 not read yet: the type and serial are not known
    CHECK(!imaginators::SaveCreationPortrait(portrait));
    real.blocks = 3;
    CHECK(imaginators::SaveCreationPortrait(portrait));
    const collection::Figure toy = collection::FigureOf(real.data);
    CHECK(!collection::CreationPicturePath(toy).empty());
    collection::Figure dumped;
    CHECK(collection::Read(made, dumped) &&
          collection::CreationPicturePath(dumped) == collection::CreationPicturePath(toy));

    std::filesystem::remove_all(scratch);
    printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
