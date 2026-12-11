// A player's figure dump (host/portal_backend.h, host/figures/figure_tag.h): any file loaded as a figure, then read and
// edited as the portal, the Toy Box and the collection do.
#include "host/figures/figure_tag.h"
#include "host/portal_backend.h"
#include "scratch.h"
#include <fstream>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    static FuzzScratch scratch("figure");
    {
        std::ofstream file(scratch.path, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(data), std::streamsize(size));
    }
    FigureData tag{};
    if (!LoadFigure(scratch.path.string(), tag))
        return 0;

    using namespace figures;
    const FigureData plain = Decrypt(tag);
    (void)Encrypt(plain);
    (void)ToyType(tag);
    (void)Variant(tag);
    (void)ReadExtraState(tag);
    (void)HasFactorySignature(tag);
    FigureStats stats;
    if (ReadStats(tag, stats) == AreaState::Valid)
    {
        (void)NicknameUtf8(stats);
        FigureData edited = tag;
        WriteStats(edited, stats);
    }
    TrapStats trap;
    if (ReadTrapStats(tag, trap) == AreaState::Valid)
    {
        FigureData edited = tag;
        (void)WriteTrapStats(edited, trap);
    }
    CrystalStats crystal;
    if (ReadCrystalStats(tag, crystal) == AreaState::Valid)
    {
        FigureData edited = tag;
        (void)WriteCrystalStats(edited, crystal);
    }
    FigureData mended = tag;
    (void)MendVirtualToy(mended);
    return 0;
}
