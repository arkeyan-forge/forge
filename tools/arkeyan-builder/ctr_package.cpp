#include "ctr_package.h"
#include "disc/ctr.h"
#include "host/collection/datadir.h"
#include "sha256.h"
#include <cctype>
#include <iterator>
#include <stdexcept>

namespace arkeyan_builder
{
    namespace fs = std::filesystem;
    namespace
    {
        std::string Read(const fs::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(in), {} };
        }
        void Write(const fs::path& path, const void* data, size_t size)
        {
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(static_cast<const char*>(data), std::streamsize(size));
            out.close();
            if (!out)
                throw std::runtime_error("cannot write the game's files");
        }
        bool Contains(const std::vector<std::string>& values, const std::string& value)
        {
            return std::find(values.begin(), values.end(), value) != values.end();
        }
    }

    bool IsCtrPackage(const fs::path& file)
    {
        std::string extension = file.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return char(std::tolower(c)); });
        return extension == ".3ds" || extension == ".cci" || extension == ".cia" || extension == ".cxi";
    }

    const Game* IdentifyCtr(const std::vector<Game>& games, const fs::path& input)
    {
        disc::CtrTitle title;
        std::string error;
        std::vector<uint8_t> code;
        if (!title.Open(datadir::Text(input).c_str(), error) || !title.Code(code, error))
            throw std::runtime_error("cannot read the 3DS dump: " + error);
        const std::string hash = Sha256Bytes(code.data(), code.size());
        for (const Game& game : games)
            if (game.platform == "3ds" && Contains(game.ctrProducts, title.ProductCode()) &&
                Contains(game.codeSha256, hash))
                return &game;
        throw std::runtime_error("this 3DS edition is not supported by this kit (product " + title.ProductCode() +
                                 ", .code SHA-256 " + hash +
                                 "): use an original decrypted dump of a supported edition");
    }

    bool PrepareCtrPackage(
        const Game& game, const fs::path& input, const fs::path& work, const fs::path& files, const std::string& stamp)
    {
        IdentifyCtr({ game }, input);
        const fs::path disc = work / "disc", saved = disc / "stamp.txt", copy = files / "game.3ds";
        const std::string expected = stamp + "ctr_package=1\ninput=" + Sha256File(input) + "\n";
        auto inventory = [&]() -> std::string {
            for (const auto& file : { disc / "code.bin", disc / "exheader.bin", copy })
                if (!fs::is_regular_file(file))
                    return {};
            return "code=" + Sha256File(disc / "code.bin") + "\nheader=" + Sha256File(disc / "exheader.bin") +
                   "\ndump=" + Sha256File(copy) + "\n";
        };
        const auto current = inventory();
        if (!current.empty() && Read(saved) == expected + current)
            return false;
        fs::remove(saved);
        disc::CtrTitle title;
        std::string error;
        std::vector<uint8_t> code, header;
        if (!title.Open(datadir::Text(input).c_str(), error) || !title.Code(code, error) ||
            !title.ExtendedHeader(header))
            throw std::runtime_error("cannot read the 3DS program: " + error);
        fs::create_directories(disc);
        fs::create_directories(files);
        Write(disc / "code.bin", code.data(), code.size());
        Write(disc / "exheader.bin", header.data(), header.size());
        fs::copy_file(input, copy, fs::copy_options::overwrite_existing);
        const std::string complete = expected + inventory();
        Write(saved, complete.data(), complete.size());
        return true;
    }
}
