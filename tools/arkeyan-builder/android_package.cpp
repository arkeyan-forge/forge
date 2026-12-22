#include "android_package.h"
#include "sha256.h"
#include "toolchain_fetch.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace arkeyan_builder
{
    namespace
    {
        namespace fs = std::filesystem;

        std::string Extension(const std::string& name)
        {
            const size_t dot = name.rfind('.');
            std::string extension = dot == std::string::npos ? std::string() : name.substr(dot);
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char c) { return char(std::tolower(c)); });
            return extension;
        }
        std::string Extension(const fs::path& file) { return Extension(file.extension().string()); }

        std::string BaseName(const std::string& entry) { return entry.substr(entry.find_last_of("/\\") + 1); }

        void Extract(const fs::path& archive, const fs::path& folder,
            const std::function<void(uint64_t, uint64_t)>& progress,
            const std::function<bool(const std::string&)>& wanted)
        {
            std::string error;
            auto report = [&](uint64_t done, uint64_t total) {
                if (progress)
                    progress(done, total);
                return true;
            };
            if (!ExtractZip(archive, folder, report, error, wanted))
                throw std::runtime_error("cannot read the game's package: " + error);
        }

        std::vector<fs::path> FilesIn(const fs::path& folder, const std::string& extension)
        {
            std::vector<fs::path> files;
            if (fs::is_directory(folder))
                for (const auto& entry : fs::recursive_directory_iterator(folder))
                    if (entry.is_regular_file() && Extension(entry.path()) == extension)
                        files.push_back(entry.path());
            return files;
        }

        bool Supported(const Game& game, const std::string& hash)
        {
            const auto& hashes = game.android.apkSha256;
            return std::find(hashes.begin(), hashes.end(), hash) != hashes.end();
        }

        std::string Read(const fs::path& path)
        {
            std::ifstream file(path, std::ios::binary);
            return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
        }

        // What an interrupted or damaged install must not leave taken for complete. The OBB by its size: hashing
        // hundreds of megabytes at each run costs more than it is worth.
        std::string Inventory(const Game& game, const fs::path& disc, const fs::path& files)
        {
            const fs::path obb = files / game.android.obb;
            if (!fs::is_regular_file(disc / "game.so") || !fs::is_regular_file(obb))
                return {};
            std::string code = "code=" + Sha256File(disc / "game.so") + "\n";
            for (const std::string& library : game.android.libraries)
            {
                if (!fs::is_regular_file(disc / BaseName(library)))
                    return {};
                code += "code=" + Sha256File(disc / BaseName(library)) + "\n";
            }
            if (!game.android.monoAssemblies.empty())
            {
                if (!fs::is_regular_file(files / "game.apk"))
                    return {};
                code += "package=" + std::to_string(fs::file_size(files / "game.apk")) + "\n";
            }
            return code + "obb=" + std::to_string(fs::file_size(obb)) + "\nassets=" +
                   std::to_string(fs::is_directory(files / "assets")
                                      ? std::distance(fs::recursive_directory_iterator(files / "assets"),
                                            fs::recursive_directory_iterator())
                                      : 0) +
                   "\n";
        }
    }

    bool IsAndroidPackage(const fs::path& file)
    {
        const std::string extension = Extension(file);
        return extension == ".xapk" || extension == ".apk";
    }

    std::vector<std::string> ApkHashes(const fs::path& file, const fs::path& scratch)
    {
        if (Extension(file) == ".apk")
            return { Sha256File(file) };
        std::vector<std::string> hashes;
        fs::remove_all(scratch);
        Extract(file, scratch, {}, [](const std::string& name) { return Extension(name) == ".apk"; });
        for (const fs::path& apk : FilesIn(scratch, ".apk"))
            hashes.push_back(Sha256File(apk));
        fs::remove_all(scratch);
        return hashes;
    }

    fs::path AndroidData(const Game& game, const fs::path& input, const fs::path& scratch)
    {
        fs::path obb = input.parent_path() / game.android.obb;
        if (Extension(input) == ".xapk")
        {
            // shortcut: the whole file (hundreds of megabytes) for one sound; read it in place if that gets too slow.
            Extract(input, scratch, {}, [&](const std::string& name) { return BaseName(name) == game.android.obb; });
            const auto found = FilesIn(scratch, Extension(game.android.obb));
            obb = found.empty() ? fs::path() : found.front();
        }
        if (!fs::is_regular_file(obb))
            throw std::runtime_error("the game's data is missing: " + game.android.obb);
        return obb;
    }

    bool PrepareAndroidPackage(const Game& game, const fs::path& input, const fs::path& work, const fs::path& files,
        const std::string& stamp, const std::function<void(uint64_t, uint64_t)>& progress)
    {
        const AndroidRecipe& recipe = game.android;
        if (recipe.apkSha256.empty() || recipe.obb.empty() || recipe.obbSha256.empty() || recipe.library.empty())
            throw std::runtime_error("the Android game has no complete recipe in game.txt");
        const fs::path disc = work / "disc", stampFile = disc / "stamp.txt";
        std::string expected = stamp + "android_package=1\nobb=" + recipe.obbSha256 + "\nlibrary=" + recipe.library +
                               "\nicon=" + recipe.icon + "\n";
        for (const std::string& library : recipe.libraries)
            expected += "library=" + library + "\n";
        for (const std::string& hash : recipe.apkSha256)
            expected += "apk=" + hash + "\n";
        const std::string inventory = Inventory(game, disc, files);
        if (!inventory.empty() && Read(stampFile) == expected + inventory)
            return false;
        fs::remove_all(disc);
        fs::create_directories(disc);
        fs::create_directories(files);

        const bool bundle = Extension(input) == ".xapk";
        const fs::path package = disc / "package";
        std::vector<fs::path> apks{ input };
        fs::path obb = input.parent_path() / recipe.obb;
        if (bundle)
        {
            Extract(input, package, progress,
                [&](const std::string& name) { return Extension(name) == ".apk" || BaseName(name) == recipe.obb; });
            apks = FilesIn(package, ".apk");
            const auto found = FilesIn(package, Extension(recipe.obb));
            obb = found.empty() ? fs::path() : found.front();
        }
        const auto apk = std::find_if(
            apks.begin(), apks.end(), [&](const fs::path& file) { return Supported(game, Sha256File(file)); });
        if (apk == apks.end())
            throw std::runtime_error("this is not the original " + game.name + " package");
        if (!fs::is_regular_file(obb))
            throw std::runtime_error(bundle ? "this .xapk has no " + recipe.obb
                                            : "the game's data is missing: put " + recipe.obb + " beside the .apk");
        if (Sha256File(obb) != recipe.obbSha256)
            throw std::runtime_error(recipe.obb + " is damaged or not the original: copy or download it again");

        const fs::path unpacked = disc / "apk";
        Extract(*apk, unpacked, {}, [&](const std::string& name) {
            return name == recipe.library || name == recipe.icon || name.starts_with("assets/") ||
                   std::find(recipe.libraries.begin(), recipe.libraries.end(), name) != recipe.libraries.end();
        });
        if (!fs::is_regular_file(unpacked / recipe.library))
            throw std::runtime_error("the package has no " + recipe.library);
        fs::rename(unpacked / recipe.library, disc / "game.so");
        for (const std::string& library : recipe.libraries)
        {
            if (!fs::is_regular_file(unpacked / library))
                throw std::runtime_error("the package has no " + library);
            fs::rename(unpacked / library, disc / BaseName(library));
        }
        if (!recipe.icon.empty() && fs::is_regular_file(unpacked / recipe.icon))
            fs::rename(unpacked / recipe.icon, disc / "icon.png");
        fs::remove_all(files / "assets");
        if (fs::is_directory(unpacked / "assets"))
            fs::rename(unpacked / "assets", files / "assets");
        // A Unity game reads its data in the package itself, beside the assets (runtime/android_guest/main.cpp).
        fs::remove(files / "game.apk");
        if (!recipe.monoAssemblies.empty())
            fs::copy_file(*apk, files / "game.apk");
        fs::remove(files / recipe.obb);
        if (bundle)
            fs::rename(obb, files / recipe.obb);
        else
            fs::copy_file(obb, files / recipe.obb);
        fs::remove_all(unpacked);
        fs::remove_all(package);

        std::ofstream out(stampFile, std::ios::binary | std::ios::trunc);
        out << expected << Inventory(game, disc, files);
        out.close();
        if (!out)
            throw std::runtime_error("cannot write in the game's folder");
        return true;
    }
}
