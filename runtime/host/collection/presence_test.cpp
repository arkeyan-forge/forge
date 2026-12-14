// Presence snapshots, using synthetic level ids and a scratch folder under the test's working directory.
#include "host/collection/presence.h"
#include "host/collection/save_backup.h"
#include "host/toybox_remote.h"
#include "game.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace
{
    int g_checks, g_failures, g_levelEvents;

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

    // The file's present inode, read after a write: a write that replaces the file leaves it as it was, one that
    // truncates in place does not. A hard link to it; on Android, which refuses hard links, the file kept open.
    class OldInode
    {
    public:
        OldInode(const fs::path& file, const fs::path& link) : m_link(link)
        {
#ifdef __ANDROID__
            m_open.open(file, std::ios::binary);
#else
            fs::create_hard_link(file, link);
#endif
        }

        std::string Read()
        {
#ifdef __ANDROID__
            m_open.seekg(0);
            return std::string(std::istreambuf_iterator<char>(m_open), {});
#else
            return savebackup::ReadFile(m_link);
#endif
        }

    private:
        [[maybe_unused]] fs::path m_link; // Android: none
        std::ifstream m_open;
    };

    bool NoTemp(const fs::path& folder)
    {
        return std::none_of(fs::directory_iterator(folder), fs::directory_iterator(),
            [](const fs::directory_entry& entry) { return entry.path().extension() == ".savetmp"; });
    }

    // A write into `folder` that fails: a file stands where the folder was; the folder is put back after.
    template <typename Write>
    void WithFolderGone(const fs::path& folder, Write write)
    {
        fs::path aside = folder;
        aside += "-aside";
        fs::rename(folder, aside);
        std::ofstream(folder) << "synthetic";
        write();
        fs::remove(folder);
        fs::rename(aside, folder);
    }

    void WriterChecks(const fs::path& folder)
    {
        presence::Writer writer(folder);
        presence::State state;
        const fs::path file = folder / "presence.txt";
        CHECK(writer.Write(state));
        const std::string initial = "level=\nmenu=1\nplayers=1\n";
        CHECK(savebackup::ReadFile(file) == initial);
        CHECK(NoTemp(folder));

        OldInode previous(file, folder / "previous.txt");
        state = { "test_zone\\test_stage", false, 2 };
        CHECK(writer.Write(state));
        CHECK(savebackup::ReadFile(file) == "level=test_zone\\test_stage\nmenu=0\nplayers=2\n");
        CHECK(previous.Read() == initial);
        CHECK(NoTemp(folder));

        // A no-op must neither rename the target nor write a temporary.
        const auto stamp = fs::file_time_type::clock::now() - std::chrono::hours(24);
        fs::last_write_time(file, stamp);
        const auto savedStamp = fs::last_write_time(file);
        CHECK(!writer.Write(state));
        CHECK(fs::last_write_time(file) == savedStamp);
        CHECK(NoTemp(folder));

        state.players = 1;
        CHECK(writer.Write(state));
        CHECK(savebackup::ReadFile(file) == "level=test_zone\\test_stage\nmenu=0\nplayers=1\n");
        state.menu = true;
        CHECK(writer.Write(state));
        CHECK(savebackup::ReadFile(file) == "level=test_zone\\test_stage\nmenu=1\nplayers=1\n");

        // A failed write preserves the current file and does not cache the failed state.
        const std::string beforeFailure = savebackup::ReadFile(file);
        state.level = "test_next";
        WithFolderGone(folder, [&] { CHECK(!writer.Write(state)); });
        CHECK(savebackup::ReadFile(file) == beforeFailure);
        CHECK(writer.Write(state));
        CHECK(savebackup::ReadFile(file) == "level=test_next\nmenu=1\nplayers=1\n");
        CHECK(NoTemp(folder));

        CHECK(!writer.Write({ "test\nmenu=0", false, 1 }));
        CHECK(!writer.Write({ "test\rplayers=2", false, 1 }));
        CHECK(!writer.Write({ "test", false, 3 }));
        CHECK(!presence::Writer({}).Write({}));
    }

    void RuntimeChecks(const fs::path& folder)
    {
        const fs::path file = folder / "presence.txt";
        presence::Begin(folder);
        CHECK(savebackup::ReadFile(file) == "level=\nmenu=1\nplayers=1\n");
        CHECK(game::InMenuLevel());
        game::LevelStarted("test_level");
        CHECK(!game::InMenuLevel());
        CHECK(g_levelEvents == 1);
        CHECK(savebackup::ReadFile(file) == "level=test_level\nmenu=0\nplayers=1\n");
        const auto levelStamp = fs::last_write_time(file);
        game::LevelStarted("test_level");
        CHECK(g_levelEvents == 1 && fs::last_write_time(file) == levelStamp);
        presence::SetSecondPlayer(true);
        CHECK(savebackup::ReadFile(file) == "level=test_level\nmenu=0\nplayers=1\n");
        presence::Flush();
        CHECK(savebackup::ReadFile(file) == "level=test_level\nmenu=0\nplayers=2\n");
        game::LevelStarted("test_menu");
        CHECK(game::InMenuLevel());
        CHECK(savebackup::ReadFile(file) == "level=test_menu\nmenu=1\nplayers=2\n");
        presence::SetSecondPlayer(false);
        presence::Flush();
        CHECK(savebackup::ReadFile(file) == "level=test_menu\nmenu=1\nplayers=1\n");
        const auto stamp = fs::last_write_time(file);
        presence::SetSecondPlayer(false);
        presence::Flush();
        game::LevelStarted("test_menu");
        CHECK(fs::last_write_time(file) == stamp);

        // Real and virtual seats publish the same tag identity, including type and variant zero.
        const presence::Toy real{ 0, 65535, 7 };
        presence::SetPlayerOne(real);
        CHECK(savebackup::ReadFile(file) == "level=test_menu\nmenu=1\nplayers=1\n");
        presence::Flush();
        CHECK(savebackup::ReadFile(file) == "level=test_menu\nmenu=1\nplayers=1\ntoy=0\nvariant=65535\ntoylevel=7\n");
        const auto toyStamp = fs::last_write_time(file);
        presence::SetPlayerOne(real);
        presence::Flush();
        CHECK(fs::last_write_time(file) == toyStamp);

        // Level and player-count changes retain P1's toy; another seat must not replace it.
        presence::SetSecondPlayer(true);
        presence::LevelStarted("test_next", false);
        CHECK(savebackup::ReadFile(file) == "level=test_next\nmenu=0\nplayers=2\ntoy=0\nvariant=65535\ntoylevel=7\n");
        presence::Flush();
        CHECK(savebackup::ReadFile(file) == "level=test_next\nmenu=0\nplayers=2\ntoy=0\nvariant=65535\ntoylevel=7\n");

        // Incomplete, blank or damaged progress keeps the identity but cannot keep the previous toy's level.
        const presence::Toy virtualToy{ 65535, 0, 0 };
        presence::SetPlayerOne(virtualToy);
        presence::Flush();
        CHECK(savebackup::ReadFile(file) == "level=test_next\nmenu=0\nplayers=2\ntoy=65535\nvariant=0\n");
        presence::SetPlayerOne({ { 65535, 0, 9 } });
        presence::Flush();
        CHECK(savebackup::ReadFile(file) == "level=test_next\nmenu=0\nplayers=2\ntoy=65535\nvariant=0\ntoylevel=9\n");

        // Several observations between worker ticks write only the latest one.
        const auto beforeBurst = fs::last_write_time(file);
        presence::SetPlayerOne(real);
        presence::SetPlayerOne(std::nullopt);
        CHECK(fs::last_write_time(file) == beforeBurst);
        presence::Flush();
        CHECK(savebackup::ReadFile(file) == "level=test_next\nmenu=0\nplayers=2\n");
        presence::SetPlayerOne(virtualToy);
        presence::Flush();

        // A new session replaces a stale level, player count and toy before its first level arrives.
        presence::Begin(folder);
        CHECK(savebackup::ReadFile(file) == "level=\nmenu=1\nplayers=1\n");
#if defined(_WIN32)
        _putenv_s("ARKEYAN_TOYBOX_LINK", "0");
#else
        setenv("ARKEYAN_TOYBOX_LINK", "0", 1); // NOLINT(concurrency-mt-unsafe): before the link thread starts
#endif
        toyboxremote::Start(folder.string(), "test");
        presence::SetSecondPlayer(true);
        presence::SetPlayerOne(real);
        const std::string workerSnapshot = "level=\nmenu=1\nplayers=2\ntoy=0\nvariant=65535\ntoylevel=7\n";
        // A hang never writes it; a busy machine only writes it late.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (savebackup::ReadFile(file) != workerSnapshot && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(savebackup::ReadFile(file) == workerSnapshot);
        CHECK(!fs::exists(folder / toyboxlink::FileName));
        presence::SetSecondPlayer(false);
        presence::SetPlayerOne(std::nullopt);
        toyboxremote::Stop();
        CHECK(savebackup::ReadFile(file) == "level=\nmenu=1\nplayers=1\n");
    }

    void ToyWriterChecks(const fs::path& folder)
    {
        presence::Writer writer(folder);
        presence::State state{ "test", false, 1, presence::Toy{ 42, 0, 0 } };
        const fs::path file = folder / "presence.txt";
        CHECK(writer.Write(state));
        CHECK(savebackup::ReadFile(file) == "level=test\nmenu=0\nplayers=1\ntoy=42\nvariant=0\n");
        OldInode previous(file, folder / "previous.txt");
        state.toy->level = 1;
        CHECK(writer.Write(state));
        CHECK(previous.Read() == "level=test\nmenu=0\nplayers=1\ntoy=42\nvariant=0\n");
        CHECK(savebackup::ReadFile(file) == "level=test\nmenu=0\nplayers=1\ntoy=42\nvariant=0\ntoylevel=1\n");
        const auto stamp = fs::last_write_time(file);
        CHECK(!writer.Write(state));
        CHECK(fs::last_write_time(file) == stamp);

        state.toy->variant = 65535;
        WithFolderGone(folder, [&] { CHECK(!writer.Write(state)); });
        CHECK(savebackup::ReadFile(file) == "level=test\nmenu=0\nplayers=1\ntoy=42\nvariant=0\ntoylevel=1\n");
        CHECK(writer.Write(state));
        CHECK(savebackup::ReadFile(file) == "level=test\nmenu=0\nplayers=1\ntoy=42\nvariant=65535\ntoylevel=1\n");
        state.toy->level = -1;
        CHECK(!writer.Write(state));
        state.toy.reset();
        CHECK(writer.Write(state));
        CHECK(savebackup::ReadFile(file) == "level=test\nmenu=0\nplayers=1\n");
    }
}

// A synthetic adapter exercises the runtime's real level-start hook without any title code.
const game::Adapter& game::Current()
{
    static const GameInfo info{ "test", "Test", {}, "Test" };
    static constexpr std::string_view menus[] = { "test_menu" };
    static const Adapter adapter = [] {
        Adapter value{ info, nullptr, false, nullptr, {}, {} };
        value.menuLevels = menus;
        return value;
    }();
    return adapter;
}

void ToyboxLevelStarted() { g_levelEvents++; }

int main()
{
    const fs::path scratch = fs::current_path() / ("presence-test-" + toyboxlink::NewToken());
    WriterChecks(scratch / "writer");
    ToyWriterChecks(scratch / "toy-writer");
    RuntimeChecks(scratch / "runtime");
    fs::remove_all(scratch);
    printf("Presence: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
