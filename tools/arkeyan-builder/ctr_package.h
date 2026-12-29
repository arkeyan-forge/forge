#pragma once
#include "game_config.h"

namespace arkeyan_builder
{
    // The player's 3DS dump, read in place: the installed game opens the same file, nothing of it is copied.
    struct CtrMatch
    {
        const Game* game = nullptr;
        std::string product; // "CTR-P-ASPP"
        std::string codeSha256; // of the uncompressed .code
        bool tried = true; // game.txt lists this program
    };

    bool IsCtrPackage(const std::filesystem::path& file);
    // "Europe" for "CTR-P-ASPP"; empty when the letter is not one of the known regions'.
    std::string CtrRegion(const std::string& product);
    // The game of a dump: its product code but the region's letter. Another program than game.txt's is accepted, not tried.
    CtrMatch IdentifyCtr(const std::vector<Game>& games, const std::filesystem::path& input);
    // Writes the program (code.bin, exheader.bin) that ArkeyanArmRecomp reads to work/disc; false when it is already there.
    bool PrepareCtrPackage(const std::filesystem::path& input, const std::filesystem::path& work);
}
