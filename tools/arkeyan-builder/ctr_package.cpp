#include "ctr_package.h"
#include "disc/ctr.h"
#include "host/collection/datadir.h"
#include "sha256.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace arkeyan_builder
{
    namespace fs = std::filesystem;
    namespace
    {
        void ReadProgram(
            const fs::path& input, disc::CtrTitle& title, std::vector<uint8_t>& code, std::vector<uint8_t>& header)
        {
            std::string error;
            if (title.Open(datadir::Text(input).c_str(), error) && title.Code(code, error))
            {
                if (title.ExtendedHeader(header))
                    return;
                error = "damaged program: no extended header";
            }
            if (error.starts_with("encrypted"))
                throw std::runtime_error("this 3DS file is encrypted: decrypt your copy of the game, then choose the "
                                         "decrypted file");
            throw std::runtime_error("cannot read the 3DS file: " + error);
        }
        bool WriteChanged(const fs::path& path, const std::vector<uint8_t>& bytes)
        {
            std::error_code error;
            if (fs::file_size(path, error) == bytes.size() &&
                Sha256File(path) == Sha256Bytes(bytes.data(), bytes.size()))
                return false;
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
            out.close();
            if (!out)
                throw std::runtime_error("cannot write the game's program");
            return true;
        }
        // "CTR-P-ASPP" and "CTR-P-ASPE": one game, another region (the last letter).
        bool SameTitle(const std::string& known, const std::string& product)
        {
            return known.size() == product.size() && !known.empty() &&
                   std::equal(known.begin(), known.end() - 1, product.begin());
        }
    }

    bool IsCtrPackage(const fs::path& file)
    {
        std::string extension = file.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return char(std::tolower(c)); });
        return extension == ".3ds" || extension == ".cci" || extension == ".cia" || extension == ".cxi";
    }

    std::string CtrRegion(const std::string& product)
    {
        switch (product.empty() ? 0 : product.back())
        {
        case 'E': return "North America";
        case 'P': return "Europe";
        case 'J': return "Japan";
        default: return "";
        }
    }

    CtrMatch IdentifyCtr(const std::vector<Game>& games, const fs::path& input)
    {
        disc::CtrTitle title;
        std::vector<uint8_t> code, header;
        ReadProgram(input, title, code, header);
        CtrMatch match{ .product = title.ProductCode(), .codeSha256 = Sha256Bytes(code.data(), code.size()) };
        for (const Game& game : games)
            if (game.platform == "3ds" &&
                std::any_of(game.ctrProducts.begin(), game.ctrProducts.end(),
                    [&](const std::string& product) { return SameTitle(product, match.product); }))
            {
                match.game = &game;
                match.tried = std::find(game.codeSha256.begin(), game.codeSha256.end(), match.codeSha256) !=
                              game.codeSha256.end();
                return match;
            }
        throw std::runtime_error("this 3DS game is not supported by this kit (product code " + match.product + ")");
    }

    bool PrepareCtrPackage(const fs::path& input, const fs::path& work)
    {
        disc::CtrTitle title;
        std::vector<uint8_t> code, header;
        ReadProgram(input, title, code, header);
        const fs::path disc = work / "disc";
        fs::create_directories(disc);
        const bool codeChanged = WriteChanged(disc / "code.bin", code);
        return WriteChanged(disc / "exheader.bin", header) || codeChanged;
    }
}
