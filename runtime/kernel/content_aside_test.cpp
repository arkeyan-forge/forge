// Checks how a replaced save package is set aside, recovered and dropped, in a scratch folder. usage:
// ArkeyanContentAsideTest
#include "kernel/content_aside.h"
#include <cstdio>
#include <fstream>
#include <string>

namespace
{
    namespace fs = std::filesystem;
    int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    void Write(const fs::path& path, const std::string& text)
    {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), {});
    }
}

int main()
{
    const fs::path saves = fs::temp_directory_path() / "ArkeyanContentAsideTest";
    std::error_code error;
    fs::remove_all(saves, error);
    const fs::path slot = saves / "00000001" / "slot1";
    const fs::path aside = contentaside::AsideOf(saves, slot);
    CHECK(aside == saves / ".replacing" / "00000001" / "slot1");
    CHECK(contentaside::AsideOf(saves, saves.parent_path() / "other").empty());
    CHECK(contentaside::AsideOf(saves, saves).empty());

    // Replaced, then closed: the new package stands, nothing is left aside.
    Write(slot / "save.dat", "old");
    CHECK(contentaside::SetAside(saves, slot) && !fs::exists(slot) && Read(aside / "save.dat") == "old");
    Write(slot / "save.dat", "new");
    contentaside::Drop(saves, slot);
    CHECK(!fs::exists(aside) && Read(slot / "save.dat") == "new");

    // Replaced, and the game stopped before writing anything: the old package comes back at the next mount.
    CHECK(contentaside::SetAside(saves, slot));
    fs::create_directories(slot);
    contentaside::Recover(saves, slot);
    CHECK(!fs::exists(aside) && Read(slot / "save.dat") == "new");

    // Replaced, the new package written but never closed: it stands, the old one goes.
    CHECK(contentaside::SetAside(saves, slot));
    Write(slot / "save.dat", "newer");
    contentaside::Recover(saves, slot);
    CHECK(!fs::exists(aside) && Read(slot / "save.dat") == "newer");

    // Nothing aside: a mount changes nothing.
    contentaside::Recover(saves, slot);
    CHECK(Read(slot / "save.dat") == "newer");

    // A package that isn't there can't be set aside.
    CHECK(!contentaside::SetAside(saves, saves / "00000001" / "missing"));

    fs::remove_all(saves, error);
    printf("content aside test: %d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
