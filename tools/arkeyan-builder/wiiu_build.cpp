#include "wiiu_build.h"
#include "sha256.h"
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>

namespace arkeyan_builder
{
    namespace fs = std::filesystem;

    namespace
    {
        std::vector<uint8_t> Read(const fs::path& path)
        {
            std::ifstream file(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        }

        void Write(const fs::path& path, const void* data, size_t size)
        {
            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            file.write(static_cast<const char*>(data), std::streamsize(size));
            file.close();
            if (!file)
                throw std::runtime_error("cannot write the work file " + path.filename().string());
        }

        std::string Inventory(const fs::path& linked)
        {
            std::map<std::string, std::string> files;
            std::error_code error;
            for (const auto& entry : fs::directory_iterator(linked, error))
                files[entry.path().filename().string()] = Sha256File(entry.path());
            std::string text;
            for (const auto& [name, sha] : files)
                text.append(name).append("=").append(sha).append("\n");
            return text;
        }
    }

    bool LinkWiiUExecutable(
        const std::vector<uint8_t>& bytes, const std::string& hooks, wiiu::loader::Translation& out, std::string& error)
    {
        wiiu::loader::Rpx rpx;
        wiiu::loader::Image image;
        return wiiu::loader::ReadRpx(bytes.data(), bytes.size(), rpx, error) && wiiu::loader::Link(rpx, image, error) &&
               wiiu::loader::Translate(rpx, image, hooks, out, error);
    }

    bool PrepareWiiUTitle(const fs::path& work, const std::string& title, const std::string& tools, const fs::path& rpx,
        const std::string& hooks, const WiiULinker& link, const std::function<void(const std::string&)>& log,
        bool tried)
    {
        const fs::path disc = work / "disc", stamp = disc / "stamp.txt", linked = disc / "linked";
        const std::string expected = title + "link=" + tools + "\nhooks=" + Sha256Text(hooks) + "\n";
        const std::vector<uint8_t> written = Read(stamp);
        if (fs::is_regular_file(linked / WiiUElf) &&
            std::string(written.begin(), written.end()) == expected + Inventory(linked))
            return false;
        fs::remove_all(disc); // nothing of the other version's link stays
        fs::create_directories(linked);
        const std::vector<uint8_t> bytes = Read(rpx);
        if (bytes.empty())
            throw std::runtime_error("cannot read the game's executable " + rpx.filename().string());
        wiiu::loader::Translation result;
        std::string error;
        if (!link(bytes, hooks, result, error))
            throw std::runtime_error("the game's executable cannot be linked: " + error);
        for (const std::string& message : result.messages)
            log(message);
        if (!tried && !result.missing.empty())
            throw std::runtime_error("this version of the game is not supported yet: it lacks " +
                                     std::to_string(result.missing.size()) + " of the functions the port needs (" +
                                     result.missing.front() + ")");
        Write(linked / WiiUElf, result.elf.data(), result.elf.size());
        for (const auto& [name, text] : result.files)
            Write(linked / name, text.data(), text.size());
        const std::string completed = expected + Inventory(linked);
        Write(stamp, completed.data(), completed.size());
        return true;
    }
}
