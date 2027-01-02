// Imported saves (host/collection/save_backup.h, ImportSaves): a folder the player picks, built here from the input
// (files, folders and links with names the import cares about). Checked: nothing outside the player's folders is read
// or changed through a link, and a successful import holds every save of the source.
#include "host/collection/save_backup.h"
#include "scratch.h"
#include <array>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace
{
    namespace fs = std::filesystem;

    // Longer than any content the input can write (15 bytes), so finding it means it was read through a link.
    constexpr char Secret[] = "outside the player's folders";

    std::string Read(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    }

    void Write(const fs::path& path, const std::string& text)
    {
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        std::ofstream(path, std::ios::binary) << text;
    }

    bool Plain(const fs::directory_entry& entry)
    {
        std::error_code error;
        return entry.symlink_status(error).type() == fs::file_type::regular;
    }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    static FuzzScratch scratch("saves");
    const fs::path& root = scratch.path;
    std::error_code error;
    fs::remove_all(root, error);
    const fs::path player = root / "player", saves = player / "saves", source = root / "source",
                   secret = root / "secret";
    Write(saves / "00000002" / "Slot 1" / "SLOT.DAT", "old save");
    Write(player / "achievements.txt", "old unlocks");
    Write(secret / "SLOT.DAT", Secret);
    fs::create_directories(source, error);

    // Each entry: a byte (kind in bits 0-1, depth 1-3 above), the names, then a file's length and bytes.
    static const std::array<const char*, 10> names{ "saves", "00000002", "Slot 1", "SLOT.DAT", "slot.dat",
        "achievements.txt", "playtime.txt", ".progress", "SLOT.DAT.savetmp", "x" };
    size_t at = 0;
    const auto next = [&] { return at < size ? data[at++] : uint8_t(0); };
    while (at < size)
    {
        const uint8_t op = next();
        fs::path path = source;
        bool through = false; // an entry under a link would be written outside the source: not made
        for (int depth = 1 + (op >> 2) % 3; depth > 0; --depth)
        {
            path /= names[next() % names.size()];
            through = through || fs::is_symlink(fs::symlink_status(path, error));
        }
        if (through)
            continue;
        fs::create_directories(path.parent_path(), error);
        switch (op & 3)
        {
        case 0:
        {
            std::string text(next() % 16, '\0');
            for (char& c : text)
                c = char(next());
            std::ofstream(path, std::ios::binary) << text;
            break;
        }
        case 1: fs::create_directories(path, error); break;
        // Links fail without the right on Windows: those inputs then test nothing more there.
        case 2: fs::create_directory_symlink(secret, path, error); break;
        default: fs::create_symlink(secret / "SLOT.DAT", path, error); break;
        }
    }

    const savebackup::Restore import = savebackup::ImportSaves(saves, player, source);

    if (Read(secret / "SLOT.DAT") != Secret)
        abort();
    for (fs::recursive_directory_iterator it(player, error), end; !error && it != end; it.increment(error))
        if (Plain(*it) && Read(it->path()) == Secret)
            abort();
    if (import.ok)
        for (fs::recursive_directory_iterator it(source / "saves", error), end; !error && it != end;
            it.increment(error))
            if (Plain(*it) && it->path().extension() != ".savetmp" &&
                Read(saves / fs::relative(it->path(), source / "saves")) != Read(it->path()))
                abort();
    return 0;
}
